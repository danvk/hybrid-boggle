"""Break a board class (prove it has no boards with >P points) using EvalTree.

This is the 2025 strategy, as described at:
https://www.danvk.org/2025/02/13/boggle2025.html

This performs several "force" operations on the tree to create smaller subtrees and
reduce the bound. After a few of these (determined by "switchover_score"),
it stops modifying the tree and does a DFS on the remaining choices until the board class
is fully broken.

Forcing cells uses memory to make the final bounding DFS dramatically faster, especially
for complex, hard-to-break board classes. On the other hand, forcing too many cells
wastes memory and is slower than the DFS (orderly_bound).
"""

import dataclasses
import json
import sys
import time
from collections import Counter, defaultdict
from dataclasses import dataclass
from typing import Optional

from boggle.arena import PyArena
from boggle.boggler import PyBoggler
from boggle.eval_node import SumNode
from boggle.orderly_tree_builder import OrderlyTreeBuilder
from boggle.split_order import SPLIT_ORDER


def counter_to_array(c: Counter):
    if not c:
        return []
    m = max(c.keys())
    return [c.get(k, 0) for k in range(0, m + 1)]


def float_dict_to_array(c: defaultdict[int, float]):
    if not c:
        return []
    m = max(c.keys())
    return [round(c.get(k, 0), 5) for k in range(0, m + 1)]


@dataclass
class BreakDetails:
    """details shared between hybrid and ibuckets."""

    num_reps: int
    elapsed_s: float
    failures: list[str]
    elim_level: Counter[int]
    secs_by_level: defaultdict[int, float]

    def asdict(self):
        d = dataclasses.asdict(self)
        d["elapsed_s"] = round(self.elapsed_s, 5)
        d["elim_level"] = counter_to_array(self.elim_level)
        d["secs_by_level"] = float_dict_to_array(self.secs_by_level)
        return d


@dataclass
class HybridBreakDetails(BreakDetails):
    bounds: dict[int, int]
    """Maximum bound at each depth."""
    depth: Counter[int]
    """This is the switchover depth"""
    boards_to_test: int
    """Number of boards that made it through to the Boggler"""
    init_nodes: int
    """Number of nodes in the initial orderly tree"""
    total_nodes: int
    """Total nodes ever allocated (not necessarily all at once)"""
    tree_bytes: int
    """Number of bytes used by the initial orderly tree"""
    n_paths: int
    n_paths_uniq: int
    tree_secs: list[float]
    total_bytes: int
    """Max bytes ever used while breaking"""
    n_bound: int
    """Number of calls to orderly_bound"""
    n_force: int
    """Number of calls to orderly_force"""
    n_builds: int
    """Number of calls to build_tree, including ones that gave up (see max_paths)"""
    n_splits: int
    """Number of builds that gave up because of max_paths, so their first unfixed cell
    was split by building a tree for each letter. 0 means max_paths never triggered."""
    n_dedup: int
    """Number of word paths dropped because another path dominated them (see dedup and
    index_min_paths)"""
    index_secs: float
    """Seconds spent building DedupIndexes (see index_min_paths)"""
    dedup_secs: float
    """Seconds spent subtracting dominated paths from forced trees"""
    dedup_bound_before: int
    """Sum of the bounds of the trees a DedupIndex subtracted from, before subtracting"""
    dedup_bound_after: int
    """The same sum after subtracting. Compare with dedup_bound_before to see how much
    the index tightened bounds."""
    index_bytes: int
    """Largest DedupIndex"""
    max_multi: int
    """Highest-observed bound (multiboggle score) from orderly_bound"""
    bound_secs: defaultdict[int, float]
    """Seconds spent in orderly_bound, by level"""
    test_secs: float
    """Seconds spent evaluating individual boards."""
    best_board: Optional[tuple[int, str]]
    """Highest-scoring board that was evaluated (if any did)"""

    def asdict(self):
        d = super().asdict()
        d["bounds"] = counter_to_array(self.bounds)[1:]
        d["depth"] = counter_to_array(self.depth)
        d["bound_secs"] = float_dict_to_array(self.bound_secs)
        d["test_secs"] = round(self.test_secs, 5)
        d["tree_secs"] = [round(v, 3) for v in d["tree_secs"]]
        return d


class HybridTreeBreaker:
    """This uses orderly_force_cell at the top of the tree and orderly_bound at the bottom.

    This strikes a good balance of allocating memory only when it will save a lot of CPU.
    """

    def __init__(
        self,
        etb: OrderlyTreeBuilder,
        boggler: PyBoggler,
        dims: tuple[int, int],
        best_score: int,
        *,
        switchover_score: int,
        log_breaker_progress: bool,
        max_depth=None,
        max_paths: int = 0,
        dedup: bool = False,
        index_min_paths: int = 0,
    ):
        """If max_paths > 0, a board class with more word paths than this is never built
        as one tree. Instead, its first cell in the split order is fixed to each of its
        letters in turn, and a separate tree is built for each (recursively, if needed).
        This finds the same boards as forcing that cell, but it never has the whole
        class's tree in memory.

        If dedup is set, trees built with some cells fixed drop paths that are dominated
        by another path for the same word (C++ only).

        If index_min_paths > 0, trees with at least this many word paths and no
        single-letter cells get a DedupIndex (C++ only). After the first two cells in
        the split order are forced, it drops the paths that dedup would have dropped,
        without rebuilding the tree.
        """
        self.etb = etb
        self.boggler = boggler
        self.best_score = best_score
        self.details_ = None
        self.orig_reps_ = 0
        self.dims = dims
        self.split_order = SPLIT_ORDER[dims]
        self.switchover_score = switchover_score
        self.switchover_depth = max_depth or (dims[0] * dims[1] - 4)
        self.max_paths = max_paths
        self.dedup = dedup
        self.index_min_paths = index_min_paths
        self.index_ = None
        self.log_breaker_progress = log_breaker_progress

    def SetBoard(self, board: str):
        return self.etb.parse_board(board)

    def Break(self) -> HybridBreakDetails:
        self.cells = self.etb.as_string().split(" ")
        self.num_letters = [len(c) for c in self.cells]
        self.details_ = HybridBreakDetails(
            num_reps=0,
            elapsed_s=0.0,
            failures=[],
            elim_level=Counter(),
            secs_by_level=defaultdict(float),
            bounds={},
            boards_to_test=0,
            tree_secs=[],
            init_nodes=0,
            depth=Counter(),
            total_nodes=0,
            tree_bytes=0,
            total_bytes=0,
            n_bound=0,
            n_force=0,
            n_builds=0,
            n_splits=0,
            n_dedup=0,
            index_secs=0.0,
            dedup_secs=0.0,
            dedup_bound_before=0,
            dedup_bound_after=0,
            index_bytes=0,
            n_paths=0,
            n_paths_uniq=0,
            max_multi=0,
            bound_secs=defaultdict(float),
            test_secs=0.0,
            best_board=None,
        )
        self.orig_reps_ = self.details_.num_reps = self.etb.num_reps()
        self.details_.tree_secs = [0.0, 0.0, 0.0]
        start_time_s = time.time()
        arena = self.etb.create_arena()
        self.build_and_attack(1, [], arena)
        if self.details_.n_builds > 1:
            self.etb.parse_board(" ".join(self.cells))

        self.details_.elapsed_s = time.time() - start_time_s
        self.details_.total_nodes = arena.num_nodes()
        self.details_.total_bytes = arena.bytes_allocated()
        return self.details_

    def build_and_attack(
        self,
        level: int,
        choices: list[tuple[int, int]],
        arena: PyArena,
    ) -> None:
        start_s = time.time()
        can_split = len(choices) < self.switchover_depth
        max_paths = self.max_paths if can_split else 0
        kwargs = {"dedup": True} if self.dedup and choices else {}
        if self.index_min_paths:
            kwargs["index_min_paths"] = self.index_min_paths
        tree = self.etb.build_tree(arena, max_paths=max_paths, **kwargs)
        ts = self.etb.get_stats()
        d = self.details_
        d.n_builds += 1
        for i, secs in enumerate((ts.collect_s, ts.sort_s, ts.build_s)):
            d.tree_secs[i] += secs
        if kwargs.get("dedup"):
            d.tree_secs[0] += ts.dedup_s
            d.n_dedup += ts.n_dedup
        index = self.etb.take_dedup_index() if self.index_min_paths else None
        if index:
            d.index_secs += index.build_secs()
            d.index_bytes = max(d.index_bytes, index.bytes())
        d.secs_by_level[level - 1] += time.time() - start_s

        if tree is None:
            d.n_splits += 1
            if self.log_breaker_progress:
                print(f"{choices}: more than {max_paths} paths, splitting")
            self.split_and_build(level, choices, arena)
            return

        d.n_paths += ts.n_paths
        d.n_paths_uniq += ts.n_uniq
        d.init_nodes = max(d.init_nodes, arena.num_nodes())
        d.tree_bytes = max(d.tree_bytes, arena.bytes_allocated())
        if self.log_breaker_progress:
            print(f"{choices}: {tree.bound=}, {arena.num_nodes()} nodes")
        self.index_ = index
        self.attack_tree(tree, level, choices, arena)
        self.index_ = None
        if index:
            d.dedup_secs += index.subtract_secs()
            d.n_dedup += index.num_subtracted()

    def split_and_build(
        self,
        level: int,
        choices: list[tuple[int, int]],
        arena: PyArena,
    ) -> None:
        """Like force_and_filter, but builds each child tree from scratch."""
        cell = self.split_order[len(choices)]
        cells = [*self.cells]
        for c, letter in choices:
            cells[c] = self.cells[c][letter]
        choices.append(None)
        for letter in range(len(self.cells[cell])):
            cells[cell] = self.cells[cell][letter]
            self.etb.parse_board(" ".join(cells))
            choices[-1] = (cell, letter)
            arena_level = arena.save_level()
            self.build_and_attack(level + 1, choices, arena)
            arena.reset_level(arena_level)
        choices.pop()

    def attack_tree(
        self,
        tree: SumNode,
        level: int,
        choices: list[tuple[int, int]],
        arena: PyArena,
    ) -> None:
        self.details_.bounds[level] = max(
            self.details_.bounds.get(level, 0), tree.bound
        )
        if tree.bound < self.best_score:
            self.details_.elim_level[level] += 1
        elif tree.bound <= self.switchover_score or level > self.switchover_depth:
            self.switch_to_score(tree, level, choices)
        else:
            self.force_and_filter(tree, level, choices, arena)

    def force_and_filter(
        self,
        tree: SumNode,
        level: int,
        choices: list[tuple[int, int]],
        arena: PyArena,
    ) -> None:
        # choices list parallels split_order
        assert len(choices) < len(self.cells)

        cell = self.split_order[len(choices)]
        num_lets = len(self.cells[cell])
        index = self.index_
        letter0 = None
        if index and cell == index.cell(1):
            letter0 = next((x for c, x in choices if c == index.cell(0)), None)

        self.details_.n_force += 1
        choices.append(None)
        for letter in range(0, num_lets):
            start_s = time.time()
            arena_level = arena.save_level()
            subtree = tree.orderly_force_cell(
                cell,
                letter,
                arena,
            )
            if subtree and letter0 is not None:
                self.details_.dedup_bound_before += subtree.bound
                subtree = index.subtract(subtree, letter0, letter, arena)
                self.details_.dedup_bound_after += subtree.bound if subtree else 0
            self.details_.secs_by_level[level] += time.time() - start_s

            # subtree can be empty on truly dead-end paths
            if subtree:
                choices[-1] = (cell, letter)
                self.attack_tree(subtree, level + 1, choices, arena)
            arena.reset_level(arena_level)
        choices.pop()

    def switch_to_score(
        self, tree: SumNode, level: int, choices: list[tuple[int, int]]
    ) -> None:
        start_s = time.time()
        remaining_cells = self.split_order[len(choices) :]
        # TODO: make this just return the boards
        self.details_.n_bound += 1
        self.details_.depth[level] += 1
        score_boards = tree.orderly_bound(
            self.best_score, self.cells, remaining_cells, choices
        )
        boards_to_test = [board for _score, board in score_boards]
        bound_elapsed_s = time.time() - start_s
        self.details_.bound_secs[level] += bound_elapsed_s

        if not boards_to_test:
            if self.log_breaker_progress:
                time_fmt = time.strftime("%Y-%m-%d %H:%M:%S")
                print(
                    f"{time_fmt} {self.details_.n_bound} {choices} -> {tree.bound=} {bound_elapsed_s:.03} s"
                )
            return

        max_multi = max(score for score, _board in score_boards)
        self.details_.max_multi = max(self.details_.max_multi, max_multi)
        self.details_.boards_to_test += len(boards_to_test)
        start_s = time.time()
        best_board = self.details_.best_board or (-1, "")
        for board in boards_to_test:
            true_score = self.boggler.score(board)
            # print(f"{board}: {tree.bound} -> {true_score}")
            if true_score >= self.best_score:
                print(f"Unable to break board: {board} {true_score}")
                self.details_.failures.append(board)
            if true_score > best_board[0]:
                best_board = (true_score, board)
        elapsed_s = time.time() - start_s
        self.details_.test_secs += elapsed_s
        self.details_.best_board = best_board

        if self.log_breaker_progress:
            time_fmt = time.strftime("%Y-%m-%d %H:%M:%S")
            print(
                f"{time_fmt} {self.details_.n_bound} {choices} -> {tree.bound=} {bound_elapsed_s:.03}s / test {len(boards_to_test)} in {elapsed_s:.03}s"
            )


# Invoked as a script, this merges multiple output NDJSON files into a single summary.
if __name__ == "__main__":
    out = None
    for file in sys.argv[1:]:
        for line_num, line in enumerate(open(file)):
            details = json.loads(line)
            if not out:
                out = details
                continue
            for k, v in details.items():
                if k not in out:
                    out[k] = v
                elif k == "id":
                    out[k] = max(v, out[k])
                elif isinstance(v, (float, int)):
                    out[k] += v
                elif k == "failures":
                    out[k] += v
                elif k == "best_board":
                    if out[k] is None or (v and v[0] > out[k][0]):
                        out[k] = v
                elif isinstance(v, list):
                    if len(out[k]) < len(v):
                        out[k] += [0] * (len(v) - len(out[k]))
                    for i, val in enumerate(v):
                        out[k][i] += val
                elif isinstance(v, dict):
                    for sk, val in v.items():
                        out[k][sk] = out[k].get(sk, 0) + val
                else:
                    raise ValueError(f"{file}:{line_num} {k}: {v}")
    print(json.dumps(out))
