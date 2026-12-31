# Proposal: cutting the cost of a full 4x4 break about 4×

December 2026. The evidence comes from experiments on the `split-first-build` branch (this PR, #195), from #196, which is stacked on it, and from scratch prototypes. All timings use the ENABLE2K word list and the 3500 cutoff, on an 8-core Apple laptop running 3 workers at a time.

## Summary

Of everything tested, three changes are clear wins. A fourth, small change is required by the index.

| # | Change | Speedup, points | Speedup, words | Memory per worker | Status |
|---|---|---|---|---|---|
| 1 | One 26-letter bucket per corner (instead of two) | **1.56×** (90% CI 1.42–1.74) | 2.24× (2.01–2.54) | Peak up to ~2× higher, all classes < 5 GB | Measured end to end |
| 3 | Faster `OrderlyBound`, merges and tree building (#196) | **2.17×** (2.03–2.32) on top of #1 | 1.43× (1.35–1.52) | Sample peaks under 4 GB | Measured end to end |
| 2 | Index-based dedup when forcing the first two cells, for classes with ≥ 20M paths | **1.19×** (1.13–1.25) on top of #1 and #3 | 1.52× (1.23–1.89) | Index up to 0.58 GB; highest peak 3.85 → 4.68 GB | Implemented in this PR; measured end to end |
| 0 | Widen `WordPath.points` from `uint8` to `uint16` | — | — | +4 B per path during builds | Done on `split-first-build` |

Together they take an estimated **2,650 CPU-hours** for a full points run today to about **660 CPU-hours (CI 560–770)**, about **4.0×**. A full word-count run goes from 1,765 to about 366 CPU-hours, about 4.8×. The CIs cover sampling error only.

Change 3 is numbered last because it came last, but it is applied before change 2 here. The index was measured with #196 in place, so its gain is the gain on top of faster bounding.

## How the estimates were made

The class-time distribution is extremely skewed: in the old full run, the top 1% of corner groups hold 12–23% of the time. So the estimates use a stratified, weighted sample rather than class averages.

- **Unit of sampling:** a *corner group*. That is the 16 two-bucket classes sharing their 12 non-corner buckets, which become one class under change 1. There are 531,441 groups.
- **Sample:** 28 groups.
  - 20 *light* groups, drawn with probability ∝ √(old-run time). These hold about 82% of current-code time.
  - 8 *heavy* groups (more than 6,010s in the old run), drawn with probability ∝ old-run time. These hold about 18%.
- **Estimator:** Hansen–Hurwitz totals per stratum, giving a ratio of totals. The 90% CIs bootstrap over groups within each stratum.
- **Old timings were used only to choose and weight groups.** Every time quoted here was measured fresh. Group rankings are very stable across the three historical full runs (rank correlation 0.987–0.996), which is why weighting by old timings works.
- **Full-run total:** the sample estimates the time over all 8.5M classes, including non-canonical ones. Dividing by the old run's ratio of all classes to canonical classes (7.95) gives canonical CPU-hours.

## Change 0: widen `WordPath.points` to `uint16`

`UniqueWordList` sums the points of paths that collide. Any change that makes more paths collide, such as stripping fixed cells or building a subtraction tree, can overflow the 8-bit field. This is the most likely cause of the rare (~0.05%) crash reported in #189.

- **Cost:** `WordPath` grows from 36 to 40 bytes. That adds about 11% to the temporary path list during a build, or about 4% at peak. All the benchmarks below already include it.
- **Status:** done and tested in 69115a9 on `split-first-build`. It can be cherry-picked on its own.

## Change 1: one bucket for each corner

Replace the two corner buckets (`corner:aeiosuy bcdfghjklmnpqrtvwxz`) with a single 26-letter bucket (`corner:abcdefghijklmnopqrstuvwxyz`). The center and edge buckets are unchanged (`aeijou bcdfgmpqvwxz hklnrsty`). Each group of 16 classes becomes one class, about 66k canonical tasks in total.

### Why it is faster

Much of a class's cost is fixed: building its tree, and forcing it at the root. That cost is now paid once per group instead of 16 times. In the light pilot groups, tree building was 29% of the time with split corners but only 8% with merged corners. Merging makes the corner bounds looser, so hard groups get forced deeper. That offsets part of the gain, but not all of it.

| Stratum | Groups | Speedup | Range across groups | Share of today's time |
|---|---|---|---|---|
| Light | 20 | 1.61× | 0.88–2.97× | 82% |
| Heavy | 8 | 1.37× | 1.17–2.10× | 18% |
| **Overall** | 28 | **1.56×** (CI 1.42–1.74) | | |

- **Only 1 of 28 groups got slower** (0.88×). Choosing the bucketing per group would gain almost nothing, so merge everywhere.
- **The largest group** in the old run took 49,582s there. With current code it takes 1,978s as 16 classes and 1,655s as one merged class. The longest task stays under 30 minutes, which matters only at around 1,000 or more workers.
- **Results:** no group had a board ≥ 3500 under either scheme. The breaker is unchanged, and a merged class covers exactly the boards of its 16 siblings, so soundness follows from the existing breaker's.

### Memory

Peak RAM comes at the end of the tree build, when the path list (about 35% of peak, freed after the build) and the finished tree (about 60%, kept for the whole class) are both in memory. Merging the corners grows both by 1.8–2.3×.

- A merged class peaks at 1.1–1.5× its worst sibling in most groups, and 2.07× at worst (4.58 GB vs 2.21 GB).
- Every merged class in the sample peaked **under 5 GB**. Forcing never went past the build peak. Plan for 5 GB per worker.
- **If 5 GB per worker doesn't fit:** split-first builds (`--max_paths`) built one tree per letter of the first cell. They cut the peak 2.4–2.6× (for example 4.14 → 1.82 GB), at a cost of 2–6% more time on the classes they applied to (measured before change 2). This PR no longer includes them. A split class can't use change 2's index, because its child boards have a single-letter cell, and the largest classes are the ones that need both. The code is in de37321 if memory forces the issue.

### Implementation

Nothing changes in the breaker. Board IDs already support per-cell-type buckets (the `corner:` syntax). The work is generating the canonical task list for the new class string.

## Change 3: faster `OrderlyBound`, merges and tree building (#196)

Profiling a medium class showed `OrderlyBound` taking 62% of the time, mostly stalled on cache misses, with force and merge taking 30%. #196 makes targeted changes to all three phases:
- `OrderlyBound` keeps a running total of pending bounds instead of reading every pushed child, and skips letters that can't reach the cutoff with one comparison.
- Merges compute the merged bound from both sides' bounds and never read pass-through children.
- Tree building writes children straight into nodes instead of allocating on the heap.

Results are unchanged: per class, `n_force`, `n_bound`, `boards_to_test` and failures match exactly, and hashes of every forced bound and `orderly_bound` result are identical.

| Stratum | Merged corners | + #196 | Speedup |
|---|---|---|---|
| Points, light | 1,359 CPU-h | 619 | 2.20× |
| Points, heavy | 340 | 165 | 2.06× |
| **Points, overall** | 1,699 | **784** | **2.17×** (CI 2.03–2.32) |
| Words, overall | 788 | 556 | 1.43× (CI 1.35–1.52) |

Word mode gains less because its heavy classes spend most of their time testing boards, which #196 doesn't change.

**The switchover was re-tuned** after #196, on the same sample. Raising it is clearly worse: points at 8,000 is 0.71× (CI 0.65–0.77) of the speed at 6,000, and words at 2,000 is 0.82× (0.74–0.89) of the speed at 1,500. Choosing the switchover per class would gain only 1–3%. Keep 6,000 for points and 1,500 for words.

## Change 2: index-based dedup when forcing

### The idea

For a given word, if path A uses a strict subset of path B's (cell, letter) pairs once the forced cells are stripped, B can never add points that A doesn't already earn. A word scores only once, so B can be dropped (the #187 rule). Doing this after forcing the first two split cells makes bounds much tighter. #189 applies the same rule by keeping the class's full path list, scanning it for each hard child, and subtracting a tree of the dropped paths.

This proposal finds the same drops without the list. The set of pairs that A has and B lacks (B's *guard*) must all be forced to A's letters before B can be dropped. Forcing follows split order, so the guard becomes true at a known depth.

1. **Build an index once per class.** Use the path list the builder already holds, before it is freed. Group paths by word with a counting sort on word ID. For each word, record every (guard → B) entry whose guard lies in the first two split cells. Entries are stored in arrays keyed by the guard's letters on those two cells.
2. **Subtract drops when forcing.** Once the breaker has forced both split cells, it looks up the entries whose guards are now true and subtracts their B paths from the forced tree. The subtraction copies the nodes it changes, because forced trees share subtrees with their parent.

The result has the same bounds as building the child from scratch with `dedup=True`, without the rebuild. That rebuild was the problem with the earlier approach: getting deduped children by rebuilding all 144 of them was a net loss (0.69×).

### Implementation

It's on this branch. `--dedup_min_paths N` builds the index for classes with at least N word paths. The default was 20,000,000, and was later raised to 40,000,000 based on timings on AWS. 0 turns it off.
- `cpp/dedup_index.h` holds the index and the subtraction.
- `OrderlyTreeBuilder::BuildDedupIndex` builds it from the builder's path list.
- `HybridTreeBreaker.force_and_filter` calls `subtract` after forcing the second guard cell.

The first version also dropped paths at depth 1, when only the first cell was forced. That needed extra cases and saved nothing measurable, so it was removed (see below). Two details remain:
- the same path can appear twice in the list, and those copies must not be dropped;
- equal-core paths need a consistent tie-break.

The index is built only when every cell has at least two letters, so all of a word's paths have the same length. A single-letter cell would break that, and the builder throws if it ever happens.

### Evidence that it is correct

The invariant: after forcing both guard cells, the subtracted tree is identical to a tree built from scratch with those two cells fixed and `dedup=True`. It is identical node for node, not just in bound.
- **Unit test:** `test_dedup_index` checks every depth-2 child against that rebuild on random 3x3, 3x4 and 4x4 classes, in both scoring modes. That is 1,109 children, 905 with drops and 177 with the same letter on both guard cells.
- **Mutation testing:** each of five deliberate bugs in the index rules made the test fail. The bugs were: no unique pass, entries in both directions, no equal-core entries, no guard-compatibility check, no agreement on shared guard cells.
- **4x4 classes:** the same structural check found no differences on all 420 depth-2 children of three merged-corner classes, two in both modes.
- **Failures:** in all 56 sampled runs (28 classes, two modes), the index reported exactly the same failures as the run without it.
- **Integration class:** it flags the same boards and tests 1,038 candidate boards instead of 2,084.
- **Tripwires:** subtraction throws if a path is missing from the tree or a node's points would go negative. Neither happened in any run.

### Evidence that it is faster

Measured on the same 28-group weighted sample, with #196 in place, at switchovers 6,000 (points) and 1,500 (words):

| Index used for | Points CPU-h | Speedup over #1 + #3 | Words CPU-h | Speedup over #1 + #3 |
|---|---|---|---|---|
| No classes | 784 | 1.00× | 556 | 1.00× |
| All classes | 703 | 1.12× (CI 1.04–1.19) | 441 | 1.26× (1.01–1.56) |
| Classes ≥ 10M paths | 679 | 1.15× (1.09–1.22) | 411 | 1.35× (1.09–1.68) |
| Classes ≥ 15M paths | 658 | 1.19× (1.14–1.26) | 376 | 1.48× (1.20–1.84) |
| **Classes ≥ 20M paths** | **659** | **1.19×** (1.13–1.25) | **366** | **1.52×** (1.23–1.89) |
| Best choice per class (oracle) | 656 | 1.20× | 358 | 1.55× |

- **Why a threshold:** building the index takes 0.37 µs per path, about 1.3× a root tree build. Small classes don't break long enough to earn that back.
  - In points mode, the per-class speedup is 0.64–0.94× below 17M paths, 1.0–1.1× at 19–24M, and 1.3–1.7× above 40M (4.0× on the largest class).
  - In word mode it is 0.42–0.74× below 17M and 1.5–15× above 36M.
  - At 20M, both modes are within 1% of the oracle. The threshold was chosen on the same sample it is scored on, so the gain is slightly optimistic. 15M and 20M differ by under 3%.
- **Where it helps:** candidate boards fall from 37.7M to 0.72M in points mode and from 152M to 3.2M in word mode. In points mode, the heavy stratum falls from 165 to 99 CPU-hours (1.67×) and the light stratum from 619 to 560 (1.11×). After #196, bounding is only about a fifth of a light class's time, so there is less for the index to save there.
- **Subtraction is cheap:** 0.21–0.22 µs per dropped path, including the lookup. The proposal had assumed 0.34 µs. There are about 0.75 drops per path in the class.
- **Switchover with the index:** 6,000 and 1,500 are still best. With the index on every class:
  - points: 0.67× at 4,500 and 0.80× at 8,000;
  - words: 0.84× at 1,250 and 1.12× at 2,000, against 1.26× at 1,500.
  - A few runs at 4,500, 8,000 and 1,250 hit the time cap, so those figures are upper bounds.

The pre-implementation projection was 1.28× for points and 1.39× for words, on top of change 1 alone. The points gain came in lower because #196 already made bounding, which the index speeds up, much cheaper. The word-mode gain came in higher because it comes mostly from testing fewer boards, which #196 doesn't touch.

**Dropping at depth 1 too** doesn't help. Against the depth-2-only index, on the 8 heavy sampled classes and the 2 slowest classes, in both modes:
- Total time differs by under 1% (points 4,579 vs 4,615 s; words 2,268 vs 2,283 s).
- Every class tests exactly the same boards.
- Depth-2-only repeats some drops in each child (1.2–1.5× as many), which costs a few seconds per class.

### The slowest classes

The heaviest classes dominate the wall-clock time of a run, and a spot instance can be reclaimed mid-class. The index helps them most. These are the slowest and 13th-slowest union classes in the original run, with #196:

| Class | Mode | Without index | With index | Speedup | Candidate boards |
|---|---|---|---|---|---|
| 162398 | points | 13,265 s | 1,907 s | 7.0× | 468M → 51M |
| 58346 | points | 9,701 s | 1,053 s | 9.2× | 369M → 23M |
| 58346 | words | > 18,000 s (stopped) | 1,317 s | > 13.7× | |
| 162398 | words | > 18,000 s (stopped) | 3,757 s | > 4.8× | → 133M |

- **Memory:** the index for 162398 is 1.0 GB. Peak memory on macOS varies a lot between runs of the same class, so these figures are rough.
  - With the index, 162398 peaked at 8.9 GB RSS (7.2 GB footprint) in one run and 4.9 GB in another.
  - Without the index, it peaked at 7.7 GB RSS (5.2 GB footprint).
  - On EC2, budget about 9 GB for a worker that runs one of these classes.
- **Results:** the failures are the same with and without the index.

### Memory

- **Index:** 63–578 MB on the sampled classes, kept for the life of the class. It holds each droppable path's remaining (cell, letter) pairs, its points and its letters on the two guard cells, plus 4 bytes per entry.
- **Peak RSS:** the highest in the sample rose from 3.85 to 4.68 GB in points mode, and from 3.97 to 4.37 GB in word mode. The index is built while the builder's path list is still in memory, so it adds to the build peak.
- **Budget:** change 1's 5 GB per worker plus the largest index gives about 5.5 GB per worker. The sample's measured peaks stayed under 4.7 GB.

For comparison, #189 keeps the whole path list: 0.4–1.2 GB on these classes and about 1.8 GB on the largest merged class, on top of the tree.

### Deduping deeper, or more selectively

These are measurements, not proposals. To see what dedup at depth 3 or 4 would do, the breaker replaced each child at that depth with a tree rebuilt with those cells fixed and `dedup=True`. By the invariant above, that is exactly what an index at that depth would produce. Rebuild time is reported separately, so "free" means the gain from an index that cost nothing to use. Children are independent, so each threshold policy below was replayed from per-child timings.

**Depth 3 helps the heaviest classes, in a few children.**

| Class | Depth-2 index | + depth 3, free | + depth 3, rebuild where bound > T (best T) | Rebuild every child (depth-3 children only) |
|---|---|---|---|---|
| 162398 points | 1,963 s | 2.53× on depth-3 children (boards 51M → 15M) | ~1,010 s overall (1.94×), T ≈ 23,500, 64 of 384 children | 1.5× |
| 58346 words | 1,302 s | 4.05× on depth-3 children (boards 39M → 6.8M) | ~476 s overall (2.7×), T ≈ 3,700, 46 of 280 children | 2.1× |
| 104066 points | 228 s | 1.38× on depth-3 children | no gain (no T pays) | 0.52× |

- In the two heavy classes, the top 20% of depth-3 children by bound held 96–98% of the savings and about a third of the rebuild cost. Their bounds also fell the most: 9–10%, against 4% overall.
- A bound threshold came within 4% of an oracle that rebuilds exactly the children where it pays.
- Failures matched in every run.

**Depth 4 helps less, and needs a lower threshold.** Under the depth-3 children above T:
- every depth-4 child's bound was below the depth-3 threshold, so the same T would rebuild nothing;
- with a free index, depth 4 gave another 2.5× on those subtrees;
- rebuilding above a lower threshold gave 1.75× (points, T ≈ 17,900) and 1.61× (words, T ≈ 3,060).

That projects 162398 to about 755 s (2.6× over the depth-2 index alone) and 58346 to about 382 s (3.4×). The best threshold falls with depth: about 3.9× → 3.0× the switchover in points mode and 2.5× → 2.0× in word mode. These thresholds come from two classes.

**At depth 2, a per-child threshold doesn't help.** On 8 medium classes (23.7–44.2M paths), subtracting only where a child's bound exceeds k × switchover gained at most 0–3% over subtracting everywhere, even with an oracle choosing children. Subtraction costs 2–11 s per class, and children where it lost time lost 0.2–1.7 s in total. The overhead that makes medium classes marginal is building the index (7–17 s, 10–17% of their time). That is a cost per class, which `--dedup_min_paths` already handles.

## Overall estimate for a full 4x4 run

| Configuration | CPU-hours (this machine) | 90% CI | Speedup vs today |
|---|---|---|---|
| Today (two corner buckets) | ~2,650 | 2,370–2,960 | 1.00× |
| + Change 1 (merged corners) | ~1,700 | 1,380–2,050 | 1.56× |
| + Change 3 (#196) | ~784 | 650–930 | 3.4× |
| + Change 2 (index dedup, ≥20M paths) | **~660** | 560–770 | **4.0×** |

- **The per-step ratios are paired** on the same 28 groups (see the summary for their CIs). The cumulative ratios against today chain those steps, so treat them as approximate.
- **The hours are this machine's core-hours**, at 3 concurrent workers on Apple performance cores. Cloud vCPUs are usually slower per core, so scale by your own ratio. The ratios should carry over better than the absolute hours. #196's gains come from fewer cache misses and less allocation, which should help on x86 and Graviton as well, though by how much is unmeasured.
- **For reference,** the historical full runs took 22,800 CPU-hours (ENABLE, older code), 9,049 (NASPA) and 7,716 (OSPD5). Those runs differ in code version and word list, so they aren't comparable to the numbers above. They do show that current code is about 8–9× faster than the old ENABLE run.
- **Wall-clock time:** on 64 workers at this machine's per-core speed, ~660 CPU-hours is about 10 hours. With 5.5 GB per worker, that needs about 350 GB of RAM in total.

## Cost on EC2 spot instances

Spot prices are from instances.vantage.sh on 2026-12-20. The region isn't stated on the pages, but is probably us-east-1.

| Instance (64 vCPU) | Memory | Spot $/hr | Spot $/vCPU-hr | Fits the memory budget? |
|---|---|---|---|---|
| m8g.16xlarge (Graviton4) | 256 GiB | $1.20 | $0.0188 | Tight: 4 GiB per vCPU. Run fewer workers than vCPUs, or bring back split-first builds and give up the index on the largest classes |
| r8g.16xlarge (Graviton4) | 512 GiB | $1.42 | $0.0223 | Yes, as is |
| c8g.16xlarge (Graviton4) | 128 GiB | $1.06 | $0.0166 | No: 2 GiB per vCPU is too tight |
| m7a.16xlarge (AMD) | 256 GiB | $1.51 | $0.0236 | Tight, as above |
| m7i.16xlarge (Intel) | 256 GiB | $1.40 | $0.0219 | Yes, but each vCPU is a hyperthread |

**Converting laptop hours to cloud vCPU-hours.** In August 2025, GCP C4 (Intel) ran 1.75–2.0× slower per thread than the M2 on board samples, and 2.6–3.4× slower on two hard classes. Graviton hasn't been measured. Its vCPUs are full cores, so 1.5–2.5× is a plausible guess. The table uses 2×, with a range for 1.5–3×.

| Configuration | Hours on this laptop | Cloud vCPU-hours (2×) | m8g spot | On-demand (2×) |
|---|---|---|---|---|
| Today's code | 2,650 | 5,300 | $99 ($75–150) | $238 |
| + merged corners | 1,700 | 3,400 | $64 ($48–96) | $153 |
| + #196 | 784 | 1,570 | $29 ($22–44) | $70 |
| + index dedup | 660 | 1,320 | $25 ($19–37) | $59 |

- **Overhead:** add about 10% for spot interruptions and the idle tail. Tasks are single classes, at most about an hour in the cloud, so an interruption loses at most one partial class.
- **Wall-clock time:** about 5 hours on four m8g.16xlarge, or 21 hours on one.
- **For comparison,** the ENABLE run cost about $1,200 for about 23,000 GCP vCPU-hours.
- **Before a full run,** spend $1–2 benchmarking a few pilot classes on one m8g spot instance. That pins down the per-core penalty and checks the arm64 build.
- **What this means for the proposal:** at these prices, the whole stack saves about $75 per points run, and the index alone about $5. The index's case in points mode rests on wall-clock time and on repeated runs (other word lists or cutoffs), not on cost. In word mode it cuts a third of the run.

## The same changes when maximizing word count

To find the 4x4 board with the most words, score every word 1 point (lengths 3 and up). This uses the same breaker and the same class schemes. I measured it on the same 28-group weighted sample as the points estimates, with the same Hansen–Hurwitz estimator. That came to 506 runs: 448 two-bucket siblings, 28 merged-corner classes at baseline, 28 with split-two-deep dedup, and 2 validation classes.

**Settings.**

- **Word list:** ENABLE2K.
- **Cutoff 1,120 words.** The best known board, gesorntreaieslps, has 1,158 words. 1,120 is rank 32 in the hill-climbing list, the same rank 3,500 points holds in the points run. Both are about 96.7% of the best.
- **Switchover 1,500.** I tried 1,150–2,500 on six classes. 1,500 was fastest in total: 1,150 was 2.1× slower and 1,750 1.8× slower. Values of 2,500 and up ran for over 30 minutes on a class that takes 6 minutes at 1,500.
- **Timing:** CPU time (user + sys) per class, so overlap with other load and a period of sleep doesn't count. On the six classes also timed on a quiet machine, the two agreed to within 9%.

**Validation.** The merged-corner classes containing gesorntreaieslps and gesorntreaiespls (canonical ids 144155 and 142715) were broken in full. Each reported its best board as unbreakable, as gresenalstipores (1,158) and oresstilenapgres (1,156) in canonical orientation. None of the 504 sampled runs reported a board at or above the cutoff.

**Full-run estimate.** CPU-hours on this M2, full canonical run:

| Configuration | CPU-hours | 90% CI | Speedup |
|---|---|---|---|
| Today's code (two-bucket corners) | 1,765 | 1,600–1,945 | — |
| + merged corners | 788 | 640–955 | 2.24× (2.01–2.54) |
| + #196 | 556 | 430–705 | 3.2× |
| + index dedup (≥20M paths) | **366** | 310–430 | **4.8×** |

- **Compared with points mode,** word mode costs 0.67× as much under today's scheme (CI 0.62–0.72). Corner merging gives 2.24× vs 1.56×, and the index 1.52× (1.23–1.89) vs 1.19×. #196 helps less: 1.43× vs 2.17×.
- **Why the heavy classes gain so much from dedup:** in word mode the heaviest classes spend most of their time testing individual boards. Class 104066 tests 103M boards in merged mode and 1.3M with dedup, and its projected time falls from 2,943 s to 255 s. The two validation classes spent 89–93% of their four hours testing over 530M boards each. In the heavy stratum, dedup cuts the estimate from 273 to 84 CPU-hours. In the light stratum it barely matters: 515 to 481.
- **Memory:** at most 4.8 GB per worker for merged classes in the sample before #196, 2.7 GB for two-bucket siblings and 0.95 GB with split-first dedup. With #196 and the index, the highest peak in the sample was 4.37 GB.
- **With the index,** heavy classes test 1.3M boards instead of 103M (class 104066), and the heavy stratum falls from 229 to 60 CPU-hours. The light stratum barely changes: 328 to 307.

**Cost on EC2,** m8g spot at $0.0188/vCPU-hour. The per-core penalty is 2×, and the dollar ranges are for penalties of 1.5–3×.

| Configuration | Cloud vCPU-hours (2×) | m8g spot | On-demand (2×) | Wall-clock, 4× m8g.16xlarge |
|---|---|---|---|---|
| Today's code | 3,530 | $66 ($50–100) | $158 | 14 h |
| + merged corners | 1,580 | $30 ($22–44) | $71 | 6 h |
| + #196 | 1,110 | $21 ($16–31) | $50 | 4.3 h |
| + index dedup | 730 | $14 ($10–21) | $33 | 2.9 h |

Add about 10% for interruptions and the idle tail, as for the points run.

**Where word-mode time goes.** Shares of weighted CPU time:

| Configuration | Tree build | Force | Bound | Test boards |
|---|---|---|---|---|
| Today's code | 48% | 31% | 12% | 9% |
| Merged corners | 21% | 42% | 19% | 18% |

Board testing is about 1% of the light stratum's time, but 38–50% of the heavy stratum's. With dedup it drops below 1% overall. A faster board evaluator, such as the compact trie in #142 (3–4% faster scoring), would save under 1% of a full run. Cutting the number of boards tested matters far more.

**The switchover in heavy classes.** Board testing dominated the heaviest word-mode classes before the index. With the index in place, a lower switchover is slower overall (0.84× at 1,250), so 1,500 stays.

## Considered and not proposed

| Idea | Result | Why not |
|---|---|---|
| Split-first builds only (`--max_paths`) | Peak RAM 2.4–2.6× lower; 2–6% slower on big classes | Memory-only trade, and split classes lose change 2's index. Removed from this PR; the code is in de37321. |
| Split-first + dedup by rebuilding children | Best policy 1.11× (CI 1.06–1.16); 0.69× two cells deep everywhere | Rebuilds cost too much. Change 2 gets the same bounds without them. |
| #189 as written (full kept list + scan) | Same bounds as change 2 | Keeps 0.4–1.8 GB more per worker, on top of change 1's larger trees. |
| Deriving child path lists from the parent's | Identical lists, 20–30× faster than searching the board again | Helps only split-first rebuilds. Tree construction (60% of a build) remains. |
| Partial dedup (only 5+ letter words) | 97–100% of the bound reduction | Those words are already 97–99% of the index, so it saves little. |
| Relaxed decision diagrams | 2–2.5× slower than the tuned baseline at 4x4; up to ~10 GB | Each state is a whole tree; needs structure sharing first. |
| Eliminating rare letters by swap arguments | Dropping q, z, x, j: 1.32×, minus about 20% for the lower cutoff | Net gain small. The larger JPA14 alphabet (6.9×) isn't provable cheaply. |
| Raising the cutoff | Cutoff 5500 still costs 68% of the 3500 run | Most cost is per class, not near-optimal boards. |
| Raising the switchover after #196 | Points 8,000: 0.71×; words 2,000: 0.82× | Forcing shrinks trees by merging subtrees, while `OrderlyBound`'s cost grows quickly with tree size. Per-class switchovers gain only 1–3%. |
| Merging one edge or center cell's 3 buckets (on top of change 1) | Light classes: edge 1.07× (CI 1.05–1.09), center 1.03× (1.02–1.04). Gain falls to 1.02–1.03× for the heaviest light classes | RAM up about 1.55× per merged cell (max 1.9×). Tree building is only 11–12% of a merged-corner class, so little fixed cost is left to amortize. |

## Data and scripts

The scratchpad can be wiped, so copy anything you want to keep.

- **Change 1:** /private/tmp/claude-501/s/898220333544/scratchpad/corner/
  - `pilot20_times.ndjson` and `heavy8_times.ndjson` hold the timings.
  - `combine.py` computes the estimate.
  - `ram_profile.ndjson` holds the memory profile.
- **Change 2:** /private/tmp/claude-501/s/898220333544/scratchpad/dedup/
  - `dedup_proto.cc` is the index prototype, with output in `proto_*.txt`.
  - `per_child.ndjson` holds the per-child timings and `bench_typical.ndjson` the sample timings.
  - `index_estimate.py` produces the projection.
- **Change 3 and the switchover sweep:** /private/tmp/claude-501/s/898220333544/scratchpad/sweep/
  - `runs.ndjson` holds the timings and `analyze_sweep.py` the estimate.
- **Change 2 as implemented:** /private/tmp/claude-501/s/898220333544/scratchpad/idxsweep/
  - `runs.ndjson` holds the timings (index on every class), and `analyze.py` the estimates and thresholds.
  - The correctness checks are in /private/tmp/claude-501/s/898220333544/scratchpad/idx/.
- **Combined totals:** /private/tmp/claude-501/s/898220333544/scratchpad/proposal_numbers.py (before #196) and /private/tmp/claude-501/s/898220333544/scratchpad/stack_numbers.py (per-step ratios with #196 and the index)
- **Word mode:** /private/tmp/claude-501/s/898220333544/scratchpad/wordy/
  - `src/` is commit 69115a9 with `kWordScores` and Python `SCORES` set to 1 for lengths 3 and up.
  - `run_words.py` is the runner, and `runs/main.ndjson` holds the results. `runs/cal.ndjson` holds the switchover calibration.
  - Run `analyze_words.py` from the `corner/` directory to compute the estimates.
