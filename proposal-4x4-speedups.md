# Proposal: halving the cost of a full 4x4 break

December 2026. The evidence comes from experiments on the `split-first-build` branch (commit 69115a9) and from scratch prototypes. All timings use current code, the ENABLE2K word list and the 3500 cutoff, on an 8-core Apple laptop running 3 workers at a time.

## Summary

Of everything tested, two changes are clear wins. A third, small change is required by the second.

| # | Change | Speedup | Memory per worker | Status |
|---|---|---|---|---|
| 1 | One 26-letter bucket per corner (instead of two) | **1.56×** (90% CI 1.42–1.74) | Peak up to ~2× higher, all classes < 5 GB | Measured end to end |
| 2 | Index-based dedup when forcing the first two cells | **1.28×** (90% CI 1.21–1.35) on top of #1 | +0.1–0.35 GB | Partly measured; the subtraction step is modeled |
| 0 | Widen `WordPath.points` from `uint8` to `uint16` | — | +4 B per path during builds | Done on `split-first-build` |

Together they project to about **2.0× (90% CI 1.9–2.2)**. That takes an estimated **2,650 CPU-hours** for a full run today to about **1,300 CPU-hours**. The CI covers sampling error only. If the unmeasured costs in change 2 come in well above what I assumed, the combined speedup falls to about 1.8×.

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
- **If 5 GB per worker doesn't fit:** split-first builds (`--max_paths 20000000`, already on `split-first-build`) build one tree per letter of the first cell. They cut the peak 2.4–2.6× (for example 4.14 → 1.82 GB) at a cost of 2–6% more time on the classes they apply to.

### Implementation

Nothing changes in the breaker. Board IDs already support per-cell-type buckets (the `corner:` syntax). The work is generating the canonical task list for the new class string.

## Change 2: index-based dedup when forcing

### The idea

For a given word, if path A uses a strict subset of path B's (cell, letter) pairs once the forced cells are stripped, B can never add points that A doesn't already earn. A word scores only once, so B can be dropped (the #187 rule). Doing this after forcing the first two split cells makes bounds much tighter. #189 applies the same rule by keeping the class's full path list, scanning it for each hard child, and subtracting a tree of the dropped paths.

This proposal finds the same drops without the list. The set of pairs that A has and B lacks (B's *guard*) must all be forced to A's letters before B can be dropped. Forcing follows split order, so the guard becomes true at a known depth.

1. **Build an index once per class.** Use the path list the builder already holds, before it is freed. Group paths by word with a counting sort on word ID. Record every guard → B entry whose guard lies in the first two split cells. Store the entries in a small trie keyed by split order.
2. **Look up drops when forcing.** When `orderly_force_cell` fixes cell 5 or 6 to a letter, look up the entries whose guards just became true. Build a subtraction tree from their B paths and subtract it from the forced tree, as #189 does.

### Evidence that it is faster

**The breaking gain is measured.** Building each child two cells deep with `dedup=True` gives the same bounds this index produces. Across the weighted 28-group sample of merged-corner classes:
- forcing plus bounding is **1.69× faster**;
- the heaviest class went from 1,664s to 620s of breaking;
- candidate boards fell from 37.7M to 0.7M.

On the integration class, it flags the same 12 boards as the baseline. Exhaustive checks on small classes found every board's real score ≤ its dedup bound ≤ its plain bound.

On its own, getting those children by rebuilding them was a net loss across typical classes (0.69×), because 144 rebuilds per class cost more than the gain. The index removes the rebuilds.

**The index is exact, small and fast.** I prototyped it in C++ on four merged-corner classes with 9.6M–29.3M paths:

| | Measured |
|---|---|
| Correctness | Reproduced the dedup builder's drops exactly in all 288 depth-2 children checked |
| Size | 3.4M–14.9M entries, 20–90 MB |
| Lookup, all depth-2 children of a class | 0.7–1.4s, vs 20–41s to dedup the full lists (25–60× faster) |
| Build | 7–18s per class (≈0.6 µs per path, about 1.2× a root tree build) |
| Grouping by word | Counting sort 0.08–0.25s, vs 0.68–2.31s for a comparison sort |

**Deciding which children to dedup isn't needed.** Per-child timings on six classes show that a child's forced bound predicts its dedup saving very well (rank correlation 0.96–0.99). But once dedup costs index lookups rather than rebuilds, deduping every depth-2 child is close to optimal.

### Projected speedup

The model: per class, today's build time, plus the measured depth-2 dedup breaking time, plus the index build (0.6 µs per path), plus 0.34 µs per dropped path. Of that last figure, 0.04 µs (the lookup) is measured; the 0.3 µs subtraction is assumed, at tree-build speed. The index applies only to classes with at least 15M paths.

| Applied to | Speedup over change 1 alone | Light | Heavy |
|---|---|---|---|
| Classes ≥ 15M paths | **1.28×** (CI 1.21–1.35) | 1.20× | 1.72× |
| All classes | 1.22× (CI 1.13–1.30) | 1.13× | 1.72× |
| Ceiling: dedup at zero cost | 1.59× | | |

The 15M threshold was chosen on the same sample it is scored on, so 1.28× is slightly optimistic. Thresholds from 10M to 20M all give 1.26–1.28×.

### What is not yet measured

- **The subtraction cost.** If it is 3× my assumption (1.0 µs per drop), change 2 gives 1.18× instead of 1.28×.
- **Breaking speed on forced-then-subtracted trees.** These have the same bounds as freshly built dedup children, but their shape may differ. If breaking is 10% slower on them, the result is 1.22×.
- **Going deeper than two cells.** #187's bounds keep improving at three cells (for example 20,057 → 12,905). That is possible upside beyond the 1.59× ceiling, but it is not in the estimate.

### Memory

- **Index:** 6 bytes per entry, 20–90 MB.
- **Dropped paths:** compact 16-byte records (word ID, cell mask, letters) of the paths the index references, 70–260 MB.
- **Total:** about 0.1–0.35 GB per worker, kept for the life of the class. The index is built from the list the builder already holds, so there's no second copy, though the peak grows by about that much. That is roughly +7% on the 5 GB budget from change 1.

For comparison, #189 keeps the whole path list: 0.4–1.2 GB on these classes and about 1.8 GB on the largest merged class, on top of the tree.

### Implementation

1. In the C++ builder, build the index from the path list before freeing it.
2. Write a guard trie keyed by split order (cells 5 and 6 for 4x4).
3. Add a subtraction step in `orderly_force_cell` for depths 1–2. #189's subtraction code can be reused.
4. Add a `--dedup_min_paths` threshold to `break_all`.

This is less code than #189: no kept list, no re-sort and no scan.

### Validation before a full run

1. On sample classes, check that each child's bound and score equal the dedup builder's (`build_tree(dedup=True)` with both cells fixed). The 288-child prototype check can be reused.
2. Run the integration test and check that it flags the same 12 boards.
3. Re-run the 28-group sample. That replaces the modeled subtraction cost with a measurement and confirms the combined estimate before committing ~1,300 CPU-hours.

## Overall estimate for a full 4x4 run

| Configuration | CPU-hours (this machine) | Speedup vs today | 90% CI |
|---|---|---|---|
| Today (two corner buckets) | ~2,650 (CI 2,370–2,960) | 1.00× | |
| + Change 1 (merged corners) | ~1,700 | 1.56× | 1.42–1.74× |
| + Change 2 (index dedup, ≥15M paths) | **~1,300** | **2.04×** | 1.91–2.20× |

- **Sensitivity of the combined figure:**
  - 1.94× if breaking on subtracted trees is 10% slower;
  - 1.87× if subtraction costs 3× my assumption;
  - 1.78× if both happen.
- **The hours are this machine's core-hours**, at 3 concurrent workers on Apple performance cores. Cloud vCPUs are usually slower per core, so scale by your own ratio. The 2.0× ratio should carry over better than the absolute hours.
- **For reference,** the historical full runs took 22,800 CPU-hours (ENABLE, older code), 9,049 (NASPA) and 7,716 (OSPD5). Those runs differ in code version and word list, so they aren't comparable to the numbers above. They do show that current code is about 8–9× faster than the old ENABLE run.
- **Wall-clock time:** on 64 workers at this machine's per-core speed, ~1,300 CPU-hours is about 20 hours. With 5.4 GB per worker (5 GB plus the index), that needs about 350 GB of RAM in total, or about 160 GB with split-first builds turned on for the largest classes.

## Cost on EC2 spot instances

Spot prices are from instances.vantage.sh on 2026-12-20. The region isn't stated on the pages, but is probably us-east-1.

| Instance (64 vCPU) | Memory | Spot $/hr | Spot $/vCPU-hr | Fits the memory budget? |
|---|---|---|---|---|
| m8g.16xlarge (Graviton4) | 256 GiB | $1.20 | $0.0188 | Yes, with split-first builds (`--max_paths`) for the largest classes |
| r8g.16xlarge (Graviton4) | 512 GiB | $1.42 | $0.0223 | Yes, as is |
| c8g.16xlarge (Graviton4) | 128 GiB | $1.06 | $0.0166 | No: 2 GiB per vCPU is too tight |
| m7a.16xlarge (AMD) | 256 GiB | $1.51 | $0.0236 | Yes, with split-first builds |
| m7i.16xlarge (Intel) | 256 GiB | $1.40 | $0.0219 | Yes, but each vCPU is a hyperthread |

**Converting laptop hours to cloud vCPU-hours.** In August 2025, GCP C4 (Intel) ran 1.75–2.0× slower per thread than the M2 on board samples, and 2.6–3.4× slower on two hard classes. Graviton hasn't been measured. Its vCPUs are full cores, so 1.5–2.5× is a plausible guess. The table uses 2×, with a range for 1.5–3×.

| Configuration | Hours on this laptop | Cloud vCPU-hours (2×) | m8g spot | On-demand (2×) |
|---|---|---|---|---|
| Today's code | 2,650 | 5,300 | $99 ($75–150) | $238 |
| + merged corners | 1,700 | 3,400 | $64 ($48–96) | $153 |
| + index dedup | 1,300 | 2,600 | $49 ($37–73) | $117 |

- **Overhead:** add about 10% for spot interruptions and the idle tail. Tasks are single classes, at most about an hour in the cloud, so an interruption loses at most one partial class.
- **Wall-clock time:** about 10 hours on four m8g.16xlarge, or 41 hours on one.
- **For comparison,** the ENABLE run cost about $1,200 for about 23,000 GCP vCPU-hours.
- **Before a full run,** spend $1–2 benchmarking a few pilot classes on one m8g spot instance. That pins down the per-core penalty and checks the arm64 build.
- **What this means for the proposal:** at these prices, change 2 saves about $15 per run. Its case rests on wall-clock time and on repeated runs (other word lists or cutoffs), not on cost.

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
| + index dedup | 566 | 490–645 | 3.12× (2.83–3.48) |

- **Compared with points mode,** word mode costs 0.67× as much under today's scheme (CI 0.62–0.72). Both changes help more here. Corner merging gives 2.24× vs 1.56×, and index dedup 1.39× (1.18–1.65) vs 1.28×.
- **Why the heavy classes gain so much from dedup:** in word mode the heaviest classes spend most of their time testing individual boards. Class 104066 tests 103M boards in merged mode and 1.3M with dedup, and its projected time falls from 2,943 s to 255 s. The two validation classes spent 89–93% of their four hours testing over 530M boards each. In the heavy stratum, dedup cuts the estimate from 273 to 84 CPU-hours. In the light stratum it barely matters: 515 to 481.
- **Memory:** at most 4.8 GB per worker for merged classes in the sample, 2.7 GB for two-bucket siblings and 0.95 GB with split-first dedup. This is about the same as points mode.
- **The index projection** reuses the points-mode cost model: 0.6 µs per path and 0.34 µs per dropped path. Its costs depend on tree shape, not scores, so it should carry over. Two base runs had their tree-build wall time inflated by system sleep. For those I used the 0.48 µs/path rate measured on the 26 clean runs.

**Cost on EC2,** m8g spot at $0.0188/vCPU-hour. The per-core penalty is 2×, and the dollar ranges are for penalties of 1.5–3×.

| Configuration | Cloud vCPU-hours (2×) | m8g spot | On-demand (2×) | Wall-clock, 4× m8g.16xlarge |
|---|---|---|---|---|
| Today's code | 3,530 | $66 ($50–100) | $158 | 14 h |
| + merged corners | 1,580 | $30 ($22–44) | $71 | 6 h |
| + index dedup | 1,130 | $21 ($16–32) | $51 | 4.5 h |

Add about 10% for interruptions and the idle tail, as for the points run.

**Where word-mode time goes.** Shares of weighted CPU time:

| Configuration | Tree build | Force | Bound | Test boards |
|---|---|---|---|---|
| Today's code | 48% | 31% | 12% | 9% |
| Merged corners | 21% | 42% | 19% | 18% |

Board testing is about 1% of the light stratum's time, but 38–50% of the heavy stratum's. With dedup it drops below 1% overall. A faster board evaluator, such as the compact trie in #142 (3–4% faster scoring), would save under 1% of a full run. Cutting the number of boards tested matters far more.

**Open item: the switchover in heavy classes.** Without dedup, the heaviest word-mode classes are dominated by board testing. A lower switchover (more forcing) for classes with large path counts might recover some of what dedup gains. I haven't tested this. With dedup in place, it matters much less.

## Considered and not proposed

| Idea | Result | Why not |
|---|---|---|
| Split-first builds only (`--max_paths`) | Peak RAM 2.4–2.6× lower; 2–6% slower on big classes | Memory-only trade. Keep in reserve if 5 GB per worker doesn't fit. |
| Split-first + dedup by rebuilding children | Best policy 1.11× (CI 1.06–1.16); 0.69× two cells deep everywhere | Rebuilds cost too much. Change 2 gets the same bounds without them. |
| #189 as written (full kept list + scan) | Same bounds as change 2 | Keeps 0.4–1.8 GB more per worker, on top of change 1's larger trees. |
| Deriving child path lists from the parent's | Identical lists, 20–30× faster than searching the board again | Helps only split-first rebuilds. Tree construction (60% of a build) remains. |
| Partial dedup (only 5+ letter words) | 97–100% of the bound reduction | Those words are already 97–99% of the index, so it saves little. |
| Relaxed decision diagrams | 2–2.5× slower than the tuned baseline at 4x4; up to ~10 GB | Each state is a whole tree; needs structure sharing first. |
| Eliminating rare letters by swap arguments | Dropping q, z, x, j: 1.32×, minus about 20% for the lower cutoff | Net gain small. The larger JPA14 alphabet (6.9×) isn't provable cheaply. |
| Raising the cutoff | Cutoff 5500 still costs 68% of the 3500 run | Most cost is per class, not near-optimal boards. |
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
- **Combined totals:** /private/tmp/claude-501/s/898220333544/scratchpad/proposal_numbers.py
- **Word mode:** /private/tmp/claude-501/s/898220333544/scratchpad/wordy/
  - `src/` is commit 69115a9 with `kWordScores` and Python `SCORES` set to 1 for lengths 3 and up.
  - `run_words.py` is the runner, and `runs/main.ndjson` holds the results. `runs/cal.ndjson` holds the switchover calibration.
  - Run `analyze_words.py` from the `corner/` directory to compute the estimates.
