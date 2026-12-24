import random

import pytest
from cpp_boggle import Trie
from inline_snapshot import snapshot

from boggle.boggler import PyBoggler
from boggle.breaker import HybridTreeBreaker
from boggle.dimensional_bogglers import cpp_orderly_tree_builder
from boggle.orderly_tree_builder import OrderlyTreeBuilder
from boggle.split_order import SPLIT_ORDER
from boggle.trie import make_py_trie


def get_trie_otb(dict_file: str, dims: tuple[int, int], is_python: bool):
    if is_python:
        trie = make_py_trie(dict_file)
        otb = OrderlyTreeBuilder(trie, dims=dims)
    else:
        trie = Trie.create_from_file(dict_file)
        otb = cpp_orderly_tree_builder(trie, dims=dims)
    return trie, otb


@pytest.mark.parametrize(
    "is_python",
    [
        True,
        # False -- the byte and node counts don't agree
    ],
)
def test_breaker(is_python):
    trie, otb = get_trie_otb("testdata/boggle-words-4.txt", (2, 2), is_python)
    board = "aeiou lnrsy chkmpt aeiou"
    boggler = PyBoggler(trie, dims=(2, 2))

    breaker = HybridTreeBreaker(
        otb,
        boggler,
        (2, 2),
        15,
        switchover_score=20,
        max_depth=3,
        log_breaker_progress=False,
    )

    breaker.SetBoard(board)
    details = breaker.Break()
    # blank out non-deterministic fields
    details.secs_by_level = []
    details.elapsed_s = 0.0
    details.test_secs = 0.0
    details.bound_secs = []
    details.tree_secs = []

    # poetry run python -m boggle.exhaustive_search --size 22 15 'aeiou lnrsy chkmpt aeiou' --python
    # 16 alte
    # 15 arte
    # 18 aste
    # 16 elta
    # 15 erta
    # 18 esta

    assert details.asdict() == snapshot(
        {
            "num_reps": 750,
            "elapsed_s": 0.0,
            "failures": ["alte", "arte", "aste", "elta", "erta", "esta"],
            "elim_level": [0, 0, 2],
            "secs_by_level": [],
            "bounds": [21, 18],
            "depth": [0, 0, 3],
            "boards_to_test": 6,
            "init_nodes": 0,
            "total_nodes": 678,
            "tree_bytes": 0,
            "n_paths": 1492,
            "n_paths_uniq": 800,
            "tree_secs": [],
            "total_bytes": 21696,
            "n_bound": 3,
            "n_force": 1,
            "n_dedup": 0,
            "index_secs": 0.0,
            "dedup_secs": 0.0,
            "dedup_bound_before": 0,
            "dedup_bound_after": 0,
            "index_bytes": 0,
            "max_multi": 18,
            "bound_secs": [],
            "test_secs": 0.0,
            "best_board": (18, "aste"),
        }
    )


@pytest.mark.parametrize("is_python", [True, False])
def test_breaker_dedup_index(is_python):
    trie, otb = get_trie_otb("testdata/boggle-words-9.txt", (3, 3), is_python)
    board = "lnrsy chkmpt lnrsy aeiou lnrsy aeiou bdfgjvwxz lnrsy chkmpt"
    boggler = PyBoggler(trie, dims=(3, 3))

    def run(**kwargs):
        breaker = HybridTreeBreaker(
            otb,
            boggler,
            (3, 3),
            330,
            switchover_score=400,
            log_breaker_progress=False,
            **kwargs,
        )
        breaker.SetBoard(board)
        return breaker.Break()

    base = run()
    assert base.n_dedup == 0
    assert base.failures == snapshot(
        ["stseradlp", "stseraglp", "stseravlp", "stsareblp", "stsareblt"]
    )

    if not is_python:
        # Dropping dominated paths while forcing gives tighter trees, but never misses
        # a failure.
        indexed = run(index_min_paths=1)
        assert indexed.n_dedup > 0
        assert indexed.index_bytes > 0
        assert 0 < indexed.dedup_bound_after < indexed.dedup_bound_before
        assert indexed.failures == base.failures
        assert indexed.boards_to_test <= base.boards_to_test
        assert run(index_min_paths=base.n_paths + 1).n_dedup == 0


@pytest.mark.parametrize("is_python", [True, False])
def test_breaker_split_order(is_python):
    """The split order changes how long breaking takes, but not what it finds."""
    dims = (3, 3)
    trie, otb = get_trie_otb("testdata/boggle-words-9.txt", dims, is_python)
    board = "lnrsy chkmpt lnrsy aeiou lnrsy aeiou bdfgjvwxz lnrsy chkmpt"
    boggler = PyBoggler(trie, dims=dims)

    def run(split_order):
        breaker = HybridTreeBreaker(
            otb,
            boggler,
            dims,
            330,
            switchover_score=400,
            log_breaker_progress=False,
            split_order=split_order,
        )
        breaker.SetBoard(board)
        return breaker.Break()

    base = run("fixed")
    assert base.failures
    rng = random.Random(0)
    for _ in range(3):
        split_order = [*range(9)]
        rng.shuffle(split_order)
        details = run(split_order)
        assert sorted(details.failures) == sorted(base.failures)
        assert details.boards_to_test == base.boards_to_test
        assert details.total_nodes != base.total_nodes


def test_breaker_fixed_and_dynamic_order():
    dims = (4, 4)
    trie, otb = get_trie_otb("testdata/boggle-words-9.txt", dims, is_python=False)
    boggler = PyBoggler(trie, dims=dims)

    def orders(split_order, boards):
        breaker = HybridTreeBreaker(
            otb,
            boggler,
            dims,
            3500,
            switchover_score=6000,
            log_breaker_progress=False,
            split_order=split_order,
        )
        out = []
        for board in boards:
            assert breaker.SetBoard(board)
            out.append(breaker.split_order)
        return out

    rare_middle = " ".join(["aeijou"] * 5 + ["bcdfgmpqvwxz"] + ["hklnrsty"] * 10)
    other_buckets = " ".join(["aeiou"] * 16)
    fixed = SPLIT_ORDER[dims]
    assert orders("fixed", [rare_middle, other_buckets]) == [fixed, fixed]
    dynamic = orders("dynamic", [rare_middle, other_buckets, rare_middle])
    assert dynamic[0] != fixed
    assert dynamic[1] == fixed
    assert dynamic[2] == dynamic[0]
