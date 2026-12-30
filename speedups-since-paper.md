# Speedups since the paper

[The paper][paper] (July 2025) reported about 9,000 CPU hours to find the best 4x4 Boggle board for NASPA2023, and 7,500 for OSPD5. In December 2026, full runs took about 750 CPU hours for TWL06 ([#202]) and 918 for YAWL ([#206]), a much larger word list.

Part of that drop comes from different machines and word lists. On the same machine, word list and board classes, **today's code is about 8.3x faster than the paper's**.

## Summary

These are estimates for a full 4x4 points run with TWL06 and a cutoff of 3,500, in M2 CPU hours. Each row adds one change to the row above.

| Change | Speedup (90% CI) | CPU hours after | Kind of win |
|---|---|---|---|
| Paper's code | | 4,660 | |
| [Build trees from a sorted list](#build-trees-from-a-sorted-list) | 1.24x (1.18–1.32) | 3,750 | Fixed factor |
| [One bucket per corner](#one-bucket-per-corner) | 1.55x (1.41–1.76) | 2,420 | Fixed factor |
| [Faster bounding and merging](#faster-bounding-and-merging) | 2.30x (2.12–2.51) | 1,050 | Fixed factor |
| [Deduplicate when forcing](#deduplicate-when-forcing) | 1.28x (1.13–1.44) | 820 | **Scaling** |
| [4-byte links](#4-byte-links) | 0.98x (0.98–0.99) | 840 | Memory |
| [Split order per class](#split-order-per-class) | 1.49x (1.31–1.69) | 560 | Fixed factor, as far as we know |
| **Total** | **8.3x (7.3–9.5)** | | |

As a check, 560 M2 hours is about 750 hours on AWS's Graviton processors, going by an earlier benchmark that found them 1.31x slower ([#199]). The real TWL06 run took 746.

## Scaling wins and fixed-factor wins

A *fixed-factor win* saves about the same proportion however hard the problem is. A *scaling win* saves more as board classes get harder, so it should matter more on 4x5 and 5x5.

**Deduplicating when forcing is the only change here that looks like a scaling win.** This is the speedup from each change on the 10 classes in the sample, grouped by how long they take today:

| Change | 3 easiest | 4 middle | 3 hardest |
|---|---|---|---|
| **Deduplicate when forcing** | 1.00x | 1.20x | **1.67x** |
| Faster bounding and merging | 2.70x | 2.15x | 2.32x |
| Split order per class | 1.20x | 1.66x | 1.41x |
| One bucket per corner | 1.88x | 1.43x | 1.42x |
| Build trees from a sorted list | 1.24x | 1.35x | 1.13x |

The trend continues beyond this sample: deduplicating sped up two of the slowest 4x4 classes by 7.0x and 9.2x ([#195]).

It's also the only change that makes the bound itself tighter. The others save work without improving the bound, and one bucket per corner even loosens it.

Two things are still unknown:

- **How it scales to larger boards.** The gain grows across 4x4 classes, but it hasn't been measured on 4x5 or 5x5.
- **Whether it levels off.** The version measured here only deduplicates after forcing the first two cells, which is a smaller share of a larger board. [#208] replaces it with one that drops paths after each of the first four forces, and combines duplicates at every level.

For total 4x4 time, though, the fixed-factor wins did most of the work. Without deduplication, today's code would take only 1.20x as long, because easy and medium classes make up most of the run.

## The changes

### Deduplicate when forcing

**1.28x overall, up to 9x on the slowest classes.** [#187] (idea), [#189] (first version), [#195] (final version)

A word only scores once, but a board class can contain many paths for it. Suppose FEE can be spelled two ways, and forcing a cell to F makes one path need only a subset of the letters that the other still needs. Whenever the second path is there, so is the first, so the second can never add points. Dropping it tightens the bound.

[#189] found these paths by searching the full word list again for each hard subtree. [#195] builds an index once per class that lists which paths each pair of forced letters makes redundant, then subtracts them from the tree. Building the index only pays off on harder classes, so it's used for those with 20 million or more paths.

**Update:** [#208] replaced the index with a cheaper method that also works after later forces, not just the first two. It's about 1.07x faster over a full run (90% CI 1.04–1.11), and 4–6x faster on the slowest classes. The numbers on this page are from before that.

The tighter bound also leaves fewer boards to score one by one. On the slowest class, that number fell from 468 million to 51 million.

### Faster bounding and merging

**2.30x.** [#196]

Profiling showed that most of the time went to `OrderlyBound` waiting on memory. This is a pure implementation win: it does the same steps and allocates the same nodes.

- **Bounding (5.9x faster):** keeps a running total of the bounds instead of reading every child node, and skips letters that can't reach the cutoff before recursing.
- **Building trees from the path list (4.6x):** writes children straight into their node, with no temporary allocations.
- **Merging (1.2x):** calculates the merged bound from the two inputs, without reading children that only one of them has.

### One bucket per corner

**1.55x.** Proposed and measured in [#195]. It needed no code changes, just a different `break_all` argument.

The paper split the letters for each corner into two buckets, which makes 16 classes for every choice of the other 12 cells. Using all 26 letters in one bucket turns those into a single class. There are about 67,000 classes to break instead of a million.

The bound is looser, but building the tree and forcing the first cells happen once instead of 16 times. That repeated work is a bigger share of the easy classes, so they gain the most. The gain can't grow much past 16x.

### Split order per class

**1.49x.** [#167] (idea), [#198]

The paper always forced the middle cells first, then the edges, then the corners. Forcing a cell multiplies the work below it by roughly its number of letters. So it's better to leave the 12-letter rare consonant bucket (`bcdfgmpqvwxz`) until later, even in the middle of the board.

This changes how much work the search does, with about 1.6x fewer nodes allocated. There's no clear trend with difficulty on 4x4. A larger board has more cells to reorder, so it could gain more there, but the rule only covers 4x4 so far.

### Build trees from a sorted list

**1.24x.** [#171], [#173]

The paper's code added words to the tree one at a time. [#171] lists every word path first, sorts the list, and builds the tree from it. Each node's size is then known in advance, so the trees are smaller and faster to read. [#173] reuses shared copies of common leaf nodes when merging, which was worth about 4% on the class it was tested on.

### 4-byte links

**No real change in CPU time, but about half the cost on AWS.** [#78], [#186] (ideas), [#203]

Most of a tree's memory is links between nodes. Storing them in 4 bytes instead of 8 cuts peak memory by 22–25%. It's 2% slower in this benchmark on an M2, and 3–6% faster on Graviton.

The saving comes from fitting more jobs on a machine. The AWS machines have 4 GB per CPU, and jobs used to need up to 7.5 GB, so half of the CPUs sat idle. Now about 97% of classes fit in 3.75 GB.

## Other memory changes

These don't make a run noticeably faster, but they made it possible to use cheap machines.

- **Free the path list while building the tree** ([#197], [#200]): cuts the peak while building the tree by about 3 GB on the largest classes.
- **Force one letter at a time** ([#190], [#193]): uses about 4x less memory after the first tree is built.

## Full runs

| Run | CPU hours | Machine | Cost |
|---|---|---|---|
| ENABLE2K, points (paper, older code) | 23,000 | Intel Xeon | |
| OSPD5, points (paper) | 7,500 | Intel Xeon | |
| NASPA2023, points (paper) | 9,000 | Intel Xeon | ~$400 |
| ENABLE2K, words ([#201]) | 418 | Graviton | ~$15 |
| TWL06, points ([#202]) | ~750 | Graviton | ~$30 |
| YAWL, points ([#206]) | 918 | Graviton | ~$20 |

The paper's ENABLE2K run came before an optimization that the paper describes and that its other two runs used. ENABLE2K hasn't been rerun for points. I'd expect it to take about 600 CPU hours now.

The paper's cost assumed $0.05 per CPU hour. The others are estimated from spot prices. YAWL cost less than TWL06 despite taking longer because it ran with 4-byte links.

## How this was measured

- **Sample:** 10 of the 67,257 classes, chosen with probability proportional to their time in the TWL06 run. The average slowdown on them estimates the slowdown for a full run.
- **Versions:** the paper's code is `aea8996`, from June 2025. Every version ran on an M2 with three jobs at a time and a switchover score of 6,000.
- **Two-bucket corners:** I ran 8 of the 16 corner combinations for each class and doubled the time.
- **Uncertainty:** the intervals only cover which classes were sampled, and 10 is a small sample. It has none of the very slowest classes, so it could understate deduplication. Earlier samples of 28 classes with ENABLE2K gave similar results: 1.56x for corners, 2.17x for bounding and merging, 1.19x for deduplication and 1.39x for split order.
- **Order matters:** each speedup is measured on top of the changes above it. Deduplication is worth 1.28x before the split order change and 1.20x after it.

[paper]: https://arxiv.org/abs/2507.02117
[#78]: https://github.com/danvk/hybrid-boggle/issues/78
[#167]: https://github.com/danvk/hybrid-boggle/issues/167
[#171]: https://github.com/danvk/hybrid-boggle/pull/171
[#173]: https://github.com/danvk/hybrid-boggle/pull/173
[#186]: https://github.com/danvk/hybrid-boggle/issues/186
[#187]: https://github.com/danvk/hybrid-boggle/issues/187
[#189]: https://github.com/danvk/hybrid-boggle/pull/189
[#190]: https://github.com/danvk/hybrid-boggle/issues/190
[#193]: https://github.com/danvk/hybrid-boggle/pull/193
[#195]: https://github.com/danvk/hybrid-boggle/pull/195
[#196]: https://github.com/danvk/hybrid-boggle/pull/196
[#197]: https://github.com/danvk/hybrid-boggle/pull/197
[#198]: https://github.com/danvk/hybrid-boggle/pull/198
[#199]: https://github.com/danvk/hybrid-boggle/pull/199
[#200]: https://github.com/danvk/hybrid-boggle/pull/200
[#201]: https://github.com/danvk/hybrid-boggle/pull/201
[#202]: https://github.com/danvk/hybrid-boggle/pull/202
[#203]: https://github.com/danvk/hybrid-boggle/pull/203
[#206]: https://github.com/danvk/hybrid-boggle/pull/206
[#208]: https://github.com/danvk/hybrid-boggle/issues/208
