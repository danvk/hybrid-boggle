# Hybrid Boggle

The code in this repo has been used to complete the first-ever exhaustive search for the highest-scoring 4x4 [Boggle] board. See press coverage in the [Financial Times] ([archive]), [Ars Technica] and discussion on [Hacker News].

## Results

These are the best (and best known) boards with the [ENABLE2K word list].

- ✅ 3x3: `streaedlp` [545 points], [proven optimal][33] in 2009.
- ✅ 3x4: `perslatesind` [1651 points], [proven optimal][34] in 2025.
- ✅ 4x4: `perslatgsineters` [3625 points], [proven optimal][35] in 2025.
- ❓ 5x5: `ligdrmanesietildsracsepes`, [10406 points], found via hill climbing, optimality unknown.

Exhaustive searches have also been completed for a few other wordlists, [see below](#results-for-other-wordlists).

To get a feel for Boggle, try the [online Boggle Solver][3625 points], which is an interactive WASM build of part of this repo.

## Methodology

For the full details, check out the work-in-progress paper, which I intend to eventually publish:

📝 [A Computational Proof of the Highest-Scoring Boggle Board][paper] (arxiv.org, PDF, 2025)

The code has gotten about 8x faster since then. See [Speedups since the paper](speedups-since-paper.md) for what changed.

The general approach is [branch and bound][bnb]:

- Find a very high-scoring board using [simulated annealing] or [hill climbing]. Call its score `S`.
- Carve up the enormous space of all possible MxN Boggle boards into a smaller number of [board classes], where each class contains millions, billions or trillions of individual boards.
- For each board class `C`:
  - Calculate an [upper bound], `B`, on the highest-scoring board in the board class.
  - If `B < S` then we can throw out the whole class. It does not contain the best board.
  - If not, split `C` into smaller classes `C1`, `C2`, …, `Cn` and repeat.
  - If `C` contains a single board, then it is a candidate for the best board.

Calculating a precise upper bound on a class of boards is [believed to be NP-Hard][np-hard], so the most productive path to performing this search quickly is to optimize each of these operations. The main innovation of this project is a tailor-made data structure and algorithms for doing just this. (See the paper for details.)

Here are the blog posts I've written about this project in 2025:

- [Finding the Globally-Optimal 3x4 Boggle Board][post1]: Explanation of the project and the work I did back in 2009.
- [New Ideas in 2025][post2]: Explains Multi-Boggle, the EvalTree structure and the basic operations on it.
- [A Thrilling Insight and the Power of Algorithms][post3]: Explains Orderly Trees, the idea that really broke this problem open.
- [Following up on an insight][post4]: Explains incremental improvements that brought 4x4 Boggle in range.
- [After 20 Years, the Globally Optimal Boggle Board][35]: Announcement of the big 4x4 Boggle result.
- [Boggle Roundup: My Fifteen Minutes of Fame][post5]: News reporting on the breakthrough and what's happened in the months since then.
- [Working on Hard Problems][post6]: Reflections on the experience of working on and solving a hard problem.

For earlier posts, check out this [2014 compendium].

[paper]: https://arxiv.org/abs/2507.02117
[post1]: https://www.danvk.org/2025/02/10/boggle34.html
[post2]: https://www.danvk.org/2025/02/13/boggle2025.html
[post3]: https://www.danvk.org/2025/02/21/orderly-boggle.html
[post4]: https://www.danvk.org/2025/04/10/following-insight.html
[post5]: https://www.danvk.org/2025/08/25/boggle-roundup.html
[post6]: https://www.danvk.org/2025/10/09/hard-problem.html
[2014 compendium]: https://www.danvk.org/wp/category/boggle/

## Development and usage

This repo is a mix of Python and C++, with the bridge provided by [pybind11]. The C++ was originally adapted from the [performance-boggle] repo. Python is used for testing, prototyping, and wrapping the C++ code. All of the C++ code has a matching Python equivalent.

Setup:

```
poetry install
./build.sh
poetry run pytest
```

To find all the high-scoring 3x3 boards, run:

```
$ poetry run python -m boggle.break_all 'aeiosuy bcdfghjklmnpqrtvwxz' 500 --size 33
...
Unable to break board: legsartes 527
Unable to break board: lepsartes 536
Unable to break board: pecsartes 500
...
Broke 512 classes in 48.69s.
Found 57 breaking failure(s):
...
```

This takes ~50 seconds on a single thread on my M2 MacBook. It prints out 57 boards with >=500 points and records more detailed information about the breaking process in `tasks-01.ndjson`. If you want it to run even faster, set `--num_threads=4` or higher.

To find all the high-scoring 3x4 boards, run:

```
$ time poetry run python -m boggle.break_all 'aeijou bcdfgmpqvwxz hklnrsty, corner:aeiosuy bcdfghjklmnpqrtvwxz' 1500 --size 34 --num_threads 3
...
Broke 104976 classes in 5013.56s.
Found 36 breaking failure(s):
...
884293632  maximum resident set size
/usr/bin/time -l poetry run python -m boggle.break_all  1500 --size 34  3  14545.01s user 327.87s system 296% cpu 1:23:34.29 total
```

This takes ~80 minutes on three cores on my laptop.

To find high-scoring 4x4 boards via hillclimbing, run:

```
$ poetry run python -m boggle.hillclimb 20 --size 44 --pool_size 250
num_iter=1: max(scores)=(561, 'irrynsaesesthkyw') min(scores)=(245, 'eiobnsttiamfmwam')
num_iter=2: max(scores)=(790, 'irryntaesesthkyw') min(scores)=(539, 'irrfnseesesthkyw')
num_iter=3: max(scores)=(1172, 'ecolsaizlrtnbese') min(scores)=(821, 'irryntaesesthwyk')
num_iter=4: max(scores)=(1639, 'ecolsnislatnbere') min(scores)=(1191, 'sragetemincrcasf')
...
num_iter=28: max(scores)=(3625, 'tslpeiaerntrsegs') min(scores)=(3420, 'oresstipenaldger')
num_iter=29: max(scores)=(3625, 'tslpeiaerntrsegs') min(scores)=(3420, 'oresstipenaldger')
run=0 3625 tslpeiaerntrsegs (29 iterations)
---
Top ten boards:
tslpeiaerntrsegs 3625
terssinelatgpers 3625
sgesrtnreaieplst 3625
sretenisgtalsrep 3625
```

These are all equivalent to each other, which you can see by piping them through `boggle.canonicalize`:

```
$ echo 'tslpeiaerntrsegs\nterssinelatgpers\nsgesrtnreaieplst\nsretenisgtalsrep' | poetry run python -m boggle.canonicalize
perslatgsineters
perslatgsineters
perslatgsineters
perslatgsineters
```

To calculate the scores of individual boards, use `boggle.score`:

```
$ echo 'dnisetalsrep\ngresenalstip' | poetry run python -m boggle.score --size 34
dnisetalsrep: 1651
gresenalstip: 1563
2 boards in 0.00s = 4704.77 boards/s
```

Pass `--print_words` to print the actual words on each board.

To calculate the upper bound on a board class using the c.2009 [max/no-mark and sum/union bounds][upper bound], use `ibucket_solver`:

```
$ poetry run python -m boggle.ibucket_solver "lnrsy aeiou chkmpt chkmpt aeiou lnrsy lnrsy aeiou bdfgjvwxz"
0.02s 9359 (max=9359, sum=106383) lnrsy aeiou chkmpt chkmpt aeiou lnrsy lnrsy aeiou bdfgjvwxz
```

This also takes a `--print_words` flag that will print all the words that can be found on any board in the board class.

To calculate the upper bound on a board class using 2025's [orderly trees], use `orderly_tree_builder`:

```
$ poetry run python -m boggle.orderly_tree_builder "lnrsy aeiou chkmpt chkmpt aeiou lnrsy lnrsy aeiou bdfgjvwxz"
0.05s OrderlyTreeBuilder: t.bound=1231, 332438 nodes
```

Note that this bound is considerably lower, but computing it requires more time and memory.

The command line tools all take some standard flags like `--dictionary` and `--python`. Run with `--help` to see them.

## Performance Optimization

Finding the globally optimal Boggle board with Sum/Choice trees is extremely CPU- and memory-intensive. If you'd like to try and speed it up, follow the [setup instructions](#development-and-usage) and then run:

```
/usr/bin/time -l poetry run python -m boggle.break_all 'aeijou bcdfgmpqvwxz hklnrsty, corner:aeiosuy bcdfghjklmnpqrtvwxz' 3500 --size 44 --board_id 705707 --switchover_score 6000 --log_per_board_stats
```

(This is for macOS, on Unix systems use `time -v`.)

On my M2 Macbook, this takes about 740s to run and uses ~3GB of memory (Max RSS). It reports one "breaking failure," namely the [best board][3625 points]. The bottlenecks are all the calls to `OrderlyBound`, `merge_orderly_choice_children` and `merge_orderly_tree_children` in `eval_node.cc`.

Here's a slightly faster command:

```
poetry run python -m boggle.break_all 'aeijou bcdfgmpqvwxz hklnrsty, corner:aeiosuy bcdfghjklmnpqrtvwxz' 3500 --size 44 --board_id 156513 --switchover_score 6000 --log_per_board_stats
```

This takes ~90s to break and uses ~1.6GB of memory. Of this time, about 6s is spent building the tree, 35s is spent in `OrderlyForceCell`, 45s is spent in `OrderlyBound`, and 7.5s is spent scoring individual boards.

For some optimization ideas and information on why they haven't panned out, check out the [issue tracker](https://github.com/danvk/hybrid-boggle/issues?q=is%3Aissue%20state%3Aopen%20label%3Aperformance).

## Docker image

To build the Docker image for AMD64 on a Mac, run:

    docker buildx build --build-arg GIT_SHA=$(git rev-parse --short HEAD) --platform linux/amd64 .

You can find builds of this image on dockerhub under [danvk/boggle].

The C++ code is built for the CPU of the machine that builds the image. To run the image on other machines, set a target that they all support, e.g. `--build-arg BUILD_FLAGS=-march=x86-64-v3`.

The image that was used to exhaustively search for the best 4x4 board was [danvk/boggle:2025-03-13]. The command used for that search was:

    poetry run python -m boggle.break_all 'aeijou bcdfgmpqvwxz hklnrsty, corner:aeiosuy bcdfghjklmnpqrtvwxz' 3500 --size 44 --switchover_score 8000 --num_threads 189

Full per-task output available upon request (it's a ~600MB ndjson file).

## Running on AWS Batch

The scripts in [scripts/batch](scripts/batch) run `break_all` as a Batch array job on Graviton (ARM) machines. They need an existing Batch job queue.

    # Once, with admin credentials: create the bucket, image repository and permissions.
    scripts/batch/admin-setup.sh my-bucket my-iam-user

    # Build and push an image of the current commit, which must be on GitHub.
    scripts/batch/push-image.sh

    # Split a run into 100 shards. Arguments after -- are for break_all.
    poetry run scripts/batch/submit.py --run my-run --shards 100 --queue my-queue \
        --image $(git rev-parse --short HEAD) --results s3://my-bucket/runs -- \
        'aeijou bcdfgmpqvwxz hklnrsty, corner:abcdefghijklmnopqrstuvwxyz' 3500 \
        --size 44 --switchover_score 6000

Results go to `s3://my-bucket/runs/my-run/<shard>/`. Each shard uploads every ten minutes and when it finishes. A shard that loses its spot instance is retried and skips the classes it had already uploaded, and so does submitting the same command again.

## Guide to the Code

If you're trying to follow the code, here are a few pointers that will help:

- The word lists are processed to exclude invalid Boggle words and change "qu" to "q". So "quart" will be inserted in the Trie as "qart". See [wordlists/README.md](wordlists/README.md) for more.
- There is a convention that the "mark" on the root Trie node tracks the largest mark that's been placed on any node in the Trie. This avoids the need for synchronization across all the different classes that make use of Tries and their marks.
- Boggle boards are represented as 1-dimensional arrays. So a 4x4 Boggle board is a 16 character string. For 3x4 boards, which are 12 character strings, you need to read down the columns to get the right board.
- Generally the Python and C++ code match 1-1. I developed code in Python, wrote tests for it, and then translated it to C++ (sometimes with help from GitHub Copilot). The APIs are identical and they pass the same tests. Most CLI tools let you toggle between the C++ and Python implementations with the `--python` flag.
- Most CLI tools require you to set the size of the Boggle board. 3x3 is the default. If you want 4x4, set `--size 44`.

## Results for other wordlists

Here are the results for different wordlists. See [wordlists/README.md](wordlists/README.md) for background. Note that only ENABLE2K and YAWL contain 16+ letter words.

Wordlist       | 4x4 | 5x5
-----------:   | -- | --
**ENABLE2K**   | ✅ `perslatgsineters` ([3625](https://www.danvk.org/boggle/?board=perslatgsineters))                  | ❓ `ligdrmanesietildsracsepes` ([10406](https://www.danvk.org/boggle/?board=ligdrmanesietildsracsepes))
**NASPA23**    | ✅ `perslatgsineters` ([3923](https://www.danvk.org/boggle/?board=perslatgsineters&wordlist=naspa23)) | ❓ `ligdrmanesietildsracsepes` ([11371](https://www.danvk.org/boggle/?board=ligdrmanesietildsracsepes&wordlist=naspa23))
**OSPD5**      | ✅ `segsrntreiaeslps` ([3827](https://www.danvk.org/boggle/?board=segsrntreiaeslps&wordlist=ospd5))   | ❓ `dlpmeseasicrtndoaiegsplsr` ([10473](https://www.danvk.org/boggle/?board=dlpmeseasicrtndoaiegsplsr&wordlist=ospd5))
**TWL06**      | ✅ `aresstapenildres` ([3701](https://www.danvk.org/boggle/?board=aresstapenildres&wordlist=twl06))   | ❓ `rdgassentmliteicarsdseper` ([10769](https://www.danvk.org/boggle/?board=rdgassentmliteicarsdseper&wordlist=twl06))
**YAWL**       | ✅ `bestlatepirsseng` ([4540](https://www.danvk.org/boggle/?board=bestlatepirsseng&wordlist=yawl))    | ❓ `degosrsniceitalstrepuopsd` ([13625](https://www.danvk.org/boggle/?board=degosrsniceitalstrepuopsd&wordlist=yawl))
**SOWPODS**    | ✅ `bestlatepirsseng` ([4808](https://www.danvk.org/boggle/?board=bestlatepirsseng&wordlist=sowpods)) | ❓ `degosrsniceitalstrepuopsd` ([14488](https://www.danvk.org/boggle/?board=degosrsniceitalstrepuopsd&wordlist=sowpods))

- ✅ means this is proven to be the globally optimal board via exhaustive search (`break_all.py`).
- ❓ means that this is the best board found to date using [hill climbing] (`hillclimb.py`), but there may still be a better board out there. (Please send a pull request if you find a better one!)

See [#154] for details on the OSPD5 run, [#159] for NASPA2023, [#202] for TWL06, [#206] for YAWL and [#210] for SOWPODS.

The 3x3 and 3x4 results have all been proven:

Wordlist       | 3x3 | 3x4
-----------:   | -- | --
**ENABLE2K**   | ✅ `streaedlp` ([545](https://www.danvk.org/boggle/?board=streaedlp))                  | ✅ `perslatesind` ([1651](https://www.danvk.org/boggle/?board=perslatesind&dims=34))
**NASPA23**    | ✅ `lepsartes` ([581](https://www.danvk.org/boggle/?board=lepsartes&wordlist=naspa23)) | ✅ `perslatesind` ([1718](https://www.danvk.org/boggle/?board=perslatesind&wordlist=naspa23&dims=34))
**OSPD5**      | ✅ `lepsartes` ([573](https://www.danvk.org/boggle/?board=lepsartes&wordlist=ospd5))   | ✅ `perslatesind` ([1701](https://www.danvk.org/boggle/?board=perslatesind&wordlist=ospd5&dims=34))
**TWL06**      | ✅ `lepsartes` ([555](https://www.danvk.org/boggle/?board=lepsartes&wordlist=twl06))   | ✅ `perslatesind` ([1668](https://www.danvk.org/boggle/?board=perslatesind&wordlist=twl06&dims=34))
**YAWL**       | ✅ `stleaeprd` ([659](https://www.danvk.org/boggle/?board=lepsartes&wordlist=yawl))    | ✅ `bindlatesers` ([1959](https://www.danvk.org/boggle/?board=bindlatesers&wordlist=yawl&dims=34))
**SOWPODS**    | ✅ `streaedlb` ([676](https://www.danvk.org/boggle/?board=lepsartes&wordlist=sowpods)) | ✅ `drpseiaestng` ([2073](https://www.danvk.org/boggle/?board=drpseiaestng&wordlist=sowpods&dims=34))

If you have a few hundred dollars of compute burning a hole in your pocket and you'd like to confirm some of the other 4x4 results, please let me know!

You can find lists of the highest-scoring boards found via exhaustive search, as well as the best found via hillclimbing, in the [`results`](/results) directory. The unconfirmed 4x4 boards are found quite consistently by the hillclimbing algorithm, which means it's quite likely they're global optima. The 5x5 boards are found [less consistently](/results/hillclimb-5x5.yawl.txt), which means that a deeper search might uncover new, higher-scoring boards.

[powers-100]: /results/best-boards-4x4.enable2k-powers.txt
[#154]: https://github.com/danvk/hybrid-boggle/pull/154
[#159]: https://github.com/danvk/hybrid-boggle/pull/159
[#202]: https://github.com/danvk/hybrid-boggle/pull/202
[#206]: https://github.com/danvk/hybrid-boggle/pull/206
[#210]: https://github.com/danvk/hybrid-boggle/pull/210
[#212]: https://github.com/danvk/hybrid-boggle/pull/212

## Side Quests

While the primary goal of this project was to find and prove the highest-scoring Boggle board, the same code can be used to answer other burning Boggle questions.

### Most word-dense boards

Instead of the highest-scoring board, what if we want to find the board with the most words on it? All this requires is scoring every word as one point. Pass `--scoring words` to any of the tools:

```sh
poetry run python -m boggle.hillclimb 20 --size 44 --pool_size 250 --scoring words
poetry run python -m boggle.break_all 'aeijou bcdfgmpqvwxz hklnrsty, corner:aeiosuy bcdfghjklmnpqrtvwxz' 1120 --size 44 --scoring words
```

Here are the best word-dense boards (number of words in parentheses). As above, ✅ means proven via exhaustive search and ❓ means the best found by hill climbing:

Wordlist | 4x4 | 5x5
--: | -- | --
**ENABLE2K** | ✅ `gesorntreaieslps` ([1158](https://www.danvk.org/boggle/?board=gesorntreaieslps))                  | ❓ `dlpmeseasicrtndoaiegsplsr` ([2552](https://www.danvk.org/boggle/?board=dlpmeseasicrtndoaiegsplsr))
**NASPA23**  | ❓ `gesorntreaiespls` ([1229](https://www.danvk.org/boggle/?board=gesorntreaiespls&wordlist=naspa23)) | ❓ `dlpmeseasicrtndoaiegsplsr` ([2748](https://www.danvk.org/boggle/?board=dlpmeseasicrtndoaiegsplsr&wordlist=naspa23))
**OSPD5**    | ❓ `gesorntreaiespls` ([1211](https://www.danvk.org/boggle/?board=gesorntreaiespls&wordlist=ospd5))   | ❓ `aocespsrapmetildaneslsgdr` ([2638](https://www.danvk.org/boggle/?board=aocespsrapmetildaneslsgdr&wordlist=ospd5))
**TWL06**    | ❓ `gesorntreaieslps` ([1182](https://www.danvk.org/boggle/?board=gesorntreaieslps&wordlist=twl06))   | ❓ `lmidnsaesogntrcdeiaerslps` ([2584](https://www.danvk.org/boggle/?board=rdgassentmliteicarsdseper&wordlist=twl06))
**YAWL**     | ❓ `sdestrnteiaespls` ([1458](https://www.danvk.org/boggle/?board=sdestrnteiaespls&wordlist=yawl))    | ❓ `dlpmeseasicrtndoaiegsplsr` ([3278](https://www.danvk.org/boggle/?board=dlpmeseasicrtndoaiegsplsr&wordlist=yawl))
**SOWPODS**  | ❓ `sdestrnteiaespls` ([1514](https://www.danvk.org/boggle/?board=sdestrnteiaespls&wordlist=sowpods)) | ❓ `lmidnsaesogntrcdeiaerslps` ([3390](https://www.danvk.org/boggle/?board=lmidnsaesogntrcdeiaerslps&wordlist=sowpods))

An exhaustive search has proven that `gesorntreaieslps` has the most words of any 4x4 board for ENABLE2K. It found [32 boards] with 1,120 or more words, exactly the same ones as hill climbing, which suggests that the other 4x4 boards are likely to be global optima as well. (These are based on 10 hillclimbing runs; the 5x5 boards may shift with a deeper search.) I've also [confirmed] that the 3x4 hill-climbing winner for ENABLE2K is the global optimum. `gesorntreaieslps` is also in the [top ten] for ENABLE2K for points. Full results are in the [`results`](/results) directory.

### Powers of two Boggle

In regular Boggle, words with more than eight letters aren't worth any extra points. What if each extra letter doubled a word's score? Three letter words would be worth 1 point, four letter words 2 points, and so on up to 16,384 points for a 17-letter word. The code for this is in [#212], which adds a `--scoring powers` flag.

The best 4x4 board for ENABLE2K is ✅ `rpqaselinifcoita` (44,726 points), which contains "prequalifications." An exhaustive search proved this in about 220 CPU hours. It found 40,754 boards with 40,000 or more points, and every one of them contains that word. The [top 100][powers-100] are in the `results` directory.

Hill climbing doesn't work well here, since changing one letter can remove the longest word and most of the points. The best board it found in 50 runs only scored 28,542.

To reproduce this, check out the `powers-of-two` branch. Breaking board classes with this scoring requires a special build that leaves more room for points. It only supports boards up to 4x4:

```sh
./build.sh -DWIDE_POINTS
poetry run python -m boggle.break_all 'aeijou bcdfgmpqvwxz hklnrsty, corner:abcdefghijklmnopqrstuvwxyz' 40000 --size 44 --scoring powers --switchover_score 125000
```

### Highest-scoring boards containing a 16- or 17-letter word

While there are 16 cells on a Boggle board, one of the dice has a "Qu" on it, so the longest word you can form has 17 letters. One might ask, what's the highest-scoring board that contains a 16- or 17-letter word?

This can be answered directly and combines two interesting problems: enumerating [Hamiltonian cycles] on a Boggle graph, and quickly scoring Boggle boards. There are only ~68,000 distinct paths through all 16 cells on a Boggle board, and there are only ~2,000 16-letter words. (There are just a handful of 17-letter words containing a "q".) So we can exhaustively search the cross product of these in an hour or two to get the answer (`hamiltonian.py`):

Wordlist | 16 letters | 17 letters
--: | --- | ---
**ENABLE2K** | [hclbaiaertnssese](https://www.danvk.org/boggle/?board=hclbaiaertnssese) (2149) ”charitablenesses” | [qaicdrneetasnnil](https://www.danvk.org/boggle/?board=qaicdrneetasnnil) (1391) ”quadricentennials”
**YAWL** | [usaupltreaiernsd](https://www.danvk.org/boggle/?board=usaupltreaiernsd&wordlist=yawl) (2988) ”supernaturalised” | [qressatstiseremr](https://www.danvk.org/boggle/?board=qressatstiseremr&wordlist=yawl) (1935) ”quartermistresses”

This analysis only works with ENABLE2K and YAWL. It's impossible for the other wordlists (OSPD, NASPA, TWL, SOWPODS) since they don't have words longer than 15 letters. They were created for Scrabble, after all, which is played on a 15x15 grid.

[performance-boggle]: https://github.com/danvk/performance-boggle
[ENABLE2K word list]: https://github.com/danvk/hybrid-boggle/tree/main/wordlists
[33]: https://www.danvk.org/wp/2009-08-08/breaking-3x3-boggle/index.html
[34]: https://www.danvk.org/2025/02/13/boggle2025.html
[35]: https://www.danvk.org/2025/04/23/boggle-solved.html
[bnb]: https://www.danvk.org/2025/02/10/boggle34.html#how-did-i-find-the-optimal-3x3-board-in-2009
[simulated annealing]: https://github.com/danvk/hybrid-boggle/blob/main/boggle/anneal.py
[hill climbing]: https://github.com/danvk/hybrid-boggle/blob/main/boggle/hillclimb.py
[board classes]: https://www.danvk.org/2025/02/10/boggle34.html#board-classes
[upper bound]: https://www.danvk.org/wp/2009-08-11/a-few-more-boggle-examples/index.html
[np-hard]: https://stackoverflow.com/questions/79381817/calculate-an-upper-bound-on-a-tree-containing-sum-nodes-choice-nodes-and-requi
[pybind11]: https://www.danvk.org/2025/09/11/pybind11.html
[Boggle]: https://en.wikipedia.org/wiki/Boggle
[danvk/boggle]: https://hub.docker.com/repository/docker/danvk/boggle/general
[danvk/boggle:2025-03-13]: https://hub.docker.com/repository/docker/danvk/boggle/tags/2025-03-13/sha256-e6a23b324af22b077af2b7b79ec31e17e668a5e166156818aedea188e791c1e1
[545 points]: https://www.danvk.org/boggle/?board=streaedlp
[1651 points]: https://www.danvk.org/boggle/?board=perslatesind
[3625 points]: https://www.danvk.org/boggle/?board=perslatgsineters
[10406 points]: https://www.danvk.org/boggle/?board=ligdrmanesietildsracsepes
[orderly trees]: https://www.danvk.org/2025/02/21/orderly-boggle.html#orderly-trees
[Hamiltonian cycles]: https://en.wikipedia.org/wiki/Hamiltonian_path
[top ten]: https://github.com/danvk/hybrid-boggle/blob/main/results/best-boards-4x4.enable2k.txt
[32 boards]: /results/most-words/best-boards-44-enable2k.txt
[confirmed]: https://github.com/danvk/hybrid-boggle/issues/132#issuecomment-2887347092
[Financial Times]: https://www.ft.com/content/0ab64ced-1ed1-466d-acd3-78510d10c3a1
[archive]: https://archive.ph/siaAO
[Hacker News]: https://news.ycombinator.com/item?id=44082892
[Ars Technica]: https://arstechnica.com/science/2025/11/research-roundup-6-cool-science-stories-we-almost-missed-3/
