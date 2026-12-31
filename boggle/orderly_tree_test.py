import itertools
import math
import random

import pytest
from cpp_boggle import WIDE_POINTS, Trie
from inline_snapshot import external, outsource, snapshot

from boggle.boggler import PyBoggler, set_scoring
from boggle.dimensional_bogglers import (
    cpp_boggler,
    cpp_bucket_boggler,
    cpp_orderly_tree_builder,
)
from boggle.eval_node import (
    ChoiceNode,
    SumNode,
    eval_all,
    eval_node_to_string,
    merge_orderly_tree,
    orderly_force_all_letters,
    split_orderly_tree,
)
from boggle.ibuckets import PyBucketBoggler
from boggle.orderly_tree_builder import OrderlyTreeBuilder
from boggle.split_order import SPLIT_ORDER
from boggle.trie import PyTrie, make_py_trie


@pytest.mark.parametrize(
    "TrieT, TreeBuilderT",
    [(PyTrie, OrderlyTreeBuilder), (Trie, cpp_orderly_tree_builder)],
)
def test_build_orderly_tree(TrieT, TreeBuilderT):
    words = [
        "sea",
        "seat",
        "seats",
        "tea",
        "teas",
    ]
    t = TrieT.create_from_wordlist(words)

    bb = TreeBuilderT(t, (3, 3))
    arena = bb.create_arena()

    # s e h
    # e a t
    # p u c
    board = "s e p e a u h t c"
    cells = board.split(" ")
    assert bb.parse_board(board)
    t = bb.build_tree(arena)
    if isinstance(t, SumNode):
        t.assert_invariants(bb)
    assert outsource(eval_node_to_string(t, cells)) == snapshot(
        external("714561b862b3*.txt")
    )


OTB_PARAMS = [
    (make_py_trie, OrderlyTreeBuilder),
    (Trie.create_from_file, cpp_orderly_tree_builder),
]


def get_trie_otb(dict_file: str, dims: tuple[int, int], is_python: bool):
    if is_python:
        trie = make_py_trie(dict_file)
        otb = OrderlyTreeBuilder(trie, dims=dims)
    else:
        trie = Trie.create_from_file(dict_file)
        otb = cpp_orderly_tree_builder(trie, dims=dims)
    return trie, otb


@pytest.mark.parametrize("make_trie, get_tree_builder", OTB_PARAMS)
def test_lift_invariants_33(make_trie, get_tree_builder):
    trie = make_trie("testdata/boggle-words-9.txt")
    board = ". . . . lnrsy e aeiou aeiou ."
    # board = ". . . . nr e ai au ."
    cells = board.split(" ")
    otb = get_tree_builder(trie, dims=(3, 3))
    otb.parse_board(board)
    arena = otb.create_arena()
    t = otb.build_tree(arena)
    if isinstance(t, SumNode):
        t.assert_invariants(otb)

    assert outsource(eval_node_to_string(t, cells)) == snapshot(
        external("328a775b0027*.txt")
    )


@pytest.mark.parametrize("is_python", [True, False])
def test_orderly_bound22(is_python):
    _, otb = get_trie_otb("testdata/boggle-words-4.txt", (2, 2), is_python)
    board = "ab cd ef gh"
    cells = board.split(" ")
    # num_letters = [len(cell) for cell in cells]
    otb.parse_board(board)
    arena = otb.create_arena()
    t = otb.build_tree(arena)
    if isinstance(t, SumNode):
        t.assert_invariants(otb)
    assert t.bound == 8

    failures = t.orderly_bound(6, cells, SPLIT_ORDER[(2, 2)], [])
    assert failures == [(8, "adeg"), (7, "adeh")]


@pytest.mark.parametrize("is_python", [True, False])
def test_orderly_no_words(is_python):
    _, otb = get_trie_otb("testdata/boggle-words-4.txt", (2, 2), is_python)
    board = "cd cd cd cd"
    cells = board.split(" ")
    # num_letters = [len(cell) for cell in cells]
    otb.parse_board(board)
    arena = otb.create_arena()
    t = otb.build_tree(arena)
    if isinstance(t, SumNode):
        t.assert_invariants(otb)
    assert t.bound == 0

    failures = t.orderly_bound(6, cells, SPLIT_ORDER[(2, 2)], [])
    assert failures == []


@pytest.mark.parametrize("make_trie, get_tree_builder", OTB_PARAMS)
def test_orderly_bound22_best(make_trie, get_tree_builder):
    trie = make_trie("testdata/boggle-words-4.txt")
    board = "st ea ea tr"
    cells = board.split(" ")
    # num_letters = [len(cell) for cell in cells]
    otb = get_tree_builder(trie, dims=(2, 2))
    otb.parse_board(board)
    arena = otb.create_arena()
    t = otb.build_tree(arena)
    if isinstance(t, SumNode):
        t.assert_invariants(otb)
    assert t.bound == snapshot(21)

    failures = t.orderly_bound(15, cells, SPLIT_ORDER[(2, 2)], [])
    assert failures == snapshot(
        [
            (18, "seat"),
            (17, "sear"),
            (18, "saet"),
            (17, "saer"),
            (15, "teat"),
            (15, "tear"),
            (15, "taet"),
            (15, "taer"),
        ]
    )

    # TODO: confirm these via ibuckets


# TODO: test C++ equivalence
def test_orderly_merge():
    is_python = True
    _, otb = get_trie_otb("testdata/boggle-words-4.txt", (2, 2), is_python)
    board = "st ea ea tr"
    cells = board.split(" ")
    num_letters = [len(cell) for cell in cells]
    otb.parse_board(board)
    arena = otb.create_arena()
    t = otb.build_tree(arena)
    split_order = SPLIT_ORDER[(2, 2)]
    if isinstance(t, SumNode):
        t.assert_invariants(otb)
        t.assert_orderly(split_order)
    assert t.bound == snapshot(21)

    assert isinstance(t, SumNode)
    assert len(t.children) == 2
    assert 0 in t.children
    assert 1 in t.children
    t0 = t.children[0]
    t1 = t.children[1]
    assert isinstance(t0, ChoiceNode)
    assert isinstance(t1, ChoiceNode)
    assert t0.bound == snapshot(16)
    assert len(t0.children) == 2
    assert isinstance(t1, ChoiceNode)
    assert t1.bound == 5

    choice0, tree1 = split_orderly_tree(t, arena)
    assert choice0 == t0
    assert tree1.bound == 5
    tree1.assert_orderly(split_order)
    for child in choice0.children:
        child.assert_orderly(split_order, 0)

    m0 = merge_orderly_tree(choice0.children[0], tree1, arena)
    assert m0.bound == snapshot(21)

    m1 = merge_orderly_tree(choice0.children[1], tree1, arena)
    assert m1.bound == snapshot(18)

    force = orderly_force_all_letters(t, 0, num_letters[0], arena)
    assert len(force) == 2
    for c in force:
        c.assert_orderly(split_order)
    # force[0] corresponds to letter 0, force[1] to letter 1, etc. by construction
    assert force[0].bound == m0.bound
    assert force[1].bound == m1.bound


@pytest.mark.parametrize("is_python", [True, False])
def test_orderly_force22(is_python):
    _, otb = get_trie_otb("testdata/boggle-words-4.txt", (2, 2), is_python)
    board = "st ea ea tr"
    cells = board.split(" ")
    num_letters = [len(cell) for cell in cells]
    otb.parse_board(board)
    arena = otb.create_arena()
    t = otb.build_tree(arena)
    force = orderly_force_all_letters(t, 0, num_letters[0], arena)

    txt = "\n\n".join(
        f"{i}: " + eval_node_to_string(t, cells, top_cell=0)
        for i, t in enumerate(force)
    )

    assert outsource(txt) == snapshot(external("7dd80d82a00c*.txt"))


@pytest.mark.parametrize("make_trie, get_tree_builder", OTB_PARAMS)
def test_orderly_bound33(make_trie, get_tree_builder):
    trie = make_trie("testdata/boggle-words-9.txt")
    board = "lnrsy chkmpt lnrsy aeiou lnrsy aeiou bdfgjvwxz lnrsy chkmpt"
    cells = board.split(" ")
    otb = get_tree_builder(trie, dims=(3, 3))
    otb.parse_board(board)
    arena = otb.create_arena()
    t = otb.build_tree(arena)
    if isinstance(t, SumNode):
        t.assert_invariants(otb)
        t.assert_orderly(SPLIT_ORDER[(3, 3)])
    assert t.bound > 500

    failures = t.orderly_bound(450, cells, SPLIT_ORDER[(3, 3)], [])
    # https://www.danvk.org/boggle/?board=stsaseblt&multiboggle=1&dims=33
    assert failures == snapshot([(470, "stsaseblt")])


@pytest.mark.parametrize("make_trie, get_tree_builder", OTB_PARAMS)
def test_orderly_bound_matches_brute_force(make_trie, get_tree_builder):
    trie = make_trie("testdata/boggle-words-9.txt")
    cells = "st ae rl ae lnr aei st er sd".split(" ")
    otb = get_tree_builder(trie, dims=(3, 3))
    otb.parse_board(" ".join(cells))
    arena = otb.create_arena()
    t = otb.build_tree(arena)

    scores = [
        (
            t.score_with_forces(list(forces)),
            "".join(cell[letter] for cell, letter in zip(cells, forces)),
        )
        for forces in itertools.product(*(range(len(cell)) for cell in cells))
    ]
    cutoff = sorted(scores)[-20][0]
    assert t.bound > max(scores)[0]
    failures = t.orderly_bound(cutoff, cells, SPLIT_ORDER[(3, 3)], [])
    assert sorted(failures) == sorted(s for s in scores if s[0] >= cutoff)


@pytest.mark.parametrize("make_trie, get_tree_builder", OTB_PARAMS)
@pytest.mark.parametrize(
    "board, check_scores",
    [
        ("lnrsy chkmpt lnrsy aeiou lnrsy aeiou bdfgjvwxz lnrsy chkmpt", False),
        (". . . lnrsy aeiou lnrsy . chkmpt aeiou", True),
    ],
)
def test_build_with_fixed_cell_matches_force(
    make_trie, get_tree_builder, board, check_scores
):
    trie = make_trie("testdata/boggle-words-9.txt")
    dims = (3, 3)
    cells = board.split(" ")
    otb = get_tree_builder(trie, dims=dims)
    assert otb.parse_board(board)
    arena = otb.create_arena()
    root = otb.build_tree(arena)

    cell = SPLIT_ORDER[dims][0]
    for letter, char in enumerate(cells[cell]):
        forced = root.orderly_force_cell(cell, letter, arena)
        fixed_cells = [*cells]
        fixed_cells[cell] = char
        direct_otb = get_tree_builder(trie, dims=dims)
        assert direct_otb.parse_board(" ".join(fixed_cells))
        direct_arena = direct_otb.create_arena()
        direct = direct_otb.build_tree(direct_arena)
        if isinstance(direct, SumNode):
            direct.assert_invariants(direct_otb)
            direct.assert_orderly(SPLIT_ORDER[dims])
        assert direct.bound == forced.bound
        if check_scores:
            assert eval_all(direct, fixed_cells) == eval_all(forced, fixed_cells)


def test_build_dedup():
    dims = (3, 3)
    trie, otb = get_trie_otb("testdata/boggle-words-9.txt", dims, is_python=False)
    boggler = cpp_boggler(trie, dims)

    board = "lnrsy chkmpt lnrsy aeiou lnrsy aeiou bdfgjvwxz lnrsy chkmpt"
    assert otb.parse_board(board)
    otb.build_tree(otb.create_arena(), dedup=True)
    assert otb.get_stats().n_dedup == 0

    # Fixed cells with repeated letters give many words several routes.
    board = "s e lnrsy e aeiou e s lnrsy s"
    cells = board.split(" ")
    assert otb.parse_board(board)
    plain_arena = otb.create_arena()
    plain = otb.build_tree(plain_arena)
    dedup_arena = otb.create_arena()
    dedup = otb.build_tree(dedup_arena, dedup=True)
    assert otb.get_stats().n_dedup > 0
    assert dedup.bound < plain.bound

    plain_scores = eval_all(plain, cells)
    dedup_scores = eval_all(dedup, cells)
    for choices, plain_score in plain_scores.items():
        bd = "".join(cell[i] for cell, i in zip(cells, choices))
        assert boggler.score(bd) <= dedup_scores[choices] <= plain_score
    assert dedup_scores != plain_scores


def tree_shape(node):
    """Everything about a tree that matters for bounds and scores, as nested tuples."""
    if node is None:
        return None
    return (
        node.points,
        node.bound,
        tuple(
            (
                cell,
                choice.bound,
                choice.child_letters,
                tuple(map(tree_shape, choice.get_children())),
            )
            for cell, choice in sorted(node.children.items())
        ),
    )


def random_class(rng: random.Random, num_cells: int, c0: int, c1: int) -> list[str]:
    """A class with 2-4 letters on every cell. The first two cells in the split order
    often share letters, which gives paths of one word through either of them."""
    pool = "aeiorstnldcmpbghk"
    cells = [
        "".join(sorted(rng.sample(pool, rng.randint(2, 4)))) for _ in range(num_cells)
    ]
    if rng.random() < 0.5:
        cells[c1] = cells[c0]
    return cells


@pytest.mark.parametrize("shuffle_order", [False, True])
@pytest.mark.parametrize("scoring", ["points", "words"])
@pytest.mark.parametrize(
    "dims, dict_file, num_classes",
    [
        ((3, 3), "testdata/boggle-words-9.txt", 40),
        ((3, 4), "wordlists/enable2k.txt", 15),
        ((4, 4), "wordlists/enable2k.txt", 4),
    ],
)
def test_dedup_index(scoring, dims, dict_file, num_classes, shuffle_order):
    """Forcing the first two cells and subtracting gives exactly the tree that you'd
    build with those cells fixed and dedup=True."""
    set_scoring(scoring)
    try:
        trie, otb = get_trie_otb(dict_file, dims, is_python=False)
        ref_trie, ref_otb = get_trie_otb(dict_file, dims, is_python=False)
        split_order = [*SPLIT_ORDER[dims]]
        rng = random.Random(f"{dims}{scoring}")
        n_changed = 0
        for _ in range(num_classes):
            if shuffle_order:
                rng.shuffle(split_order)
                otb.set_split_order(split_order)
                ref_otb.set_split_order(split_order)
            c0, c1 = split_order[:2]
            cells = random_class(rng, dims[0] * dims[1], c0, c1)
            assert otb.parse_board(" ".join(cells))
            arena = otb.create_arena()
            root = otb.build_tree(arena, index_min_paths=1)
            index = otb.take_dedup_index()
            assert otb.take_dedup_index() is None
            assert (index.cell(0), index.cell(1)) == (c0, c1)
            with pytest.raises(ValueError):
                index.subtract(root, 0, -1, arena)

            for letter0 in range(len(cells[c0])):
                forced = root.orderly_force_cell(c0, letter0, arena)
                for letter1 in range(len(cells[c1])):
                    fixed = [*cells]
                    fixed[c0] = cells[c0][letter0]
                    fixed[c1] = cells[c1][letter1]
                    assert ref_otb.parse_board(" ".join(fixed))
                    ref_arena = ref_otb.create_arena()
                    ref = ref_otb.build_tree(ref_arena, dedup=True)
                    if forced is None:
                        assert ref.bound == 0
                        continue
                    forced2 = forced.orderly_force_cell(c1, letter1, arena)
                    if forced2 is None:
                        assert ref.bound == 0
                        continue
                    tree = index.subtract(forced2, letter0, letter1, arena)
                    assert tree_shape(tree) == tree_shape(ref), (
                        cells,
                        letter0,
                        letter1,
                    )
                    n_changed += tree.bound < forced2.bound
        assert n_changed > 0
    finally:
        set_scoring("points")


def test_dedup_index_single_letter_cell():
    trie, otb = get_trie_otb("testdata/boggle-words-9.txt", (3, 3), is_python=False)
    assert otb.parse_board("lnrsy chkmpt lnrsy aeiou aeiou aeiou bdfgjvwxz lnrsy e")
    otb.build_tree(otb.create_arena(), index_min_paths=1)
    assert otb.take_dedup_index() is None


@pytest.mark.parametrize("make_trie, get_tree_builder", OTB_PARAMS)
def test_set_split_order_invalid(make_trie, get_tree_builder):
    otb = get_tree_builder(make_trie("testdata/boggle-words-4.txt"), dims=(2, 2))
    for order in ([0, 1, 2], [0, 1, 2, 2], [0, 1, 2, 4], [0, 1, 2, 3, 4]):
        with pytest.raises(ValueError):
            otb.set_split_order(order)


# Invariants:
# - eval_all on a tree should yield the same score before and after any amount of forcing.
# - this score should match what you get from ibuckets (assuming no repeat letters)
@pytest.mark.parametrize("is_python", [True, False])
def test_force_invariants22(is_python):
    dims = (2, 2)
    trie, otb = get_trie_otb("testdata/boggle-words-4.txt", dims, is_python)
    # This has no dupes, so bounds converge to the true Boggle score
    board = "lnrsy aeiou chkmpt bdfgjvwxz"
    cells = board.split(" ")
    num_letters = [len(cell) for cell in cells]
    otb.parse_board(board)
    arena = otb.create_arena()
    root = otb.build_tree(arena)
    # print(t.to_dot(cells))

    scores = eval_all(root, cells)
    # This keeps the Python & C++ implementations in sync with each other.
    assert outsource(str(scores)) == snapshot(external("cdc47ced1c1f*.txt"))

    # This forces every possible sequence and evaluates all remaining possibilities.
    # If we ever get a null value out of a force, it and its desendants become zeroes.
    choices_to_trees = [{(): root}]
    all_scores = [scores]
    for i in range(4):
        next_level = {}
        next_scores = {}
        for prev_choices, tree in choices_to_trees[-1].items():
            prev_cells = [cell for cell, _letter in prev_choices]
            assert i not in prev_cells
            if tree:
                force = orderly_force_all_letters(tree, i, num_letters[i], arena)
            else:
                force = [None] * num_letters[i]
            assert len(force) == num_letters[i]
            # use a stand-in value for previously-forced cells
            remaining_cells = (["."] * (i + 1)) + cells[(i + 1) :]
            for letter, t in enumerate(force):
                seq = prev_choices + ((i, letter),)
                assert len(seq) == i + 1
                next_level[seq] = t
                if t is None:
                    indices = [range(len(c)) for c in remaining_cells]
                    letter_scores = {
                        choice: 0 for choice in itertools.product(*indices)
                    }
                else:
                    letter_scores = eval_all(t, remaining_cells)
                letter_seq = tuple(let for cell, let in seq)
                for score_seq, score in letter_scores.items():
                    next_scores[letter_seq + score_seq[(i + 1) :]] = score
        choices_to_trees.append(next_level)
        assert len(next_scores) == math.prod(num_letters)
        all_scores.append(next_scores)

    assert len(choices_to_trees[-1]) == math.prod(num_letters)
    assert len(choices_to_trees) == 5

    # Since the board has no repeat letters, the ibuckets bound, multiboggle score,
    # and true score are all identical to the fully-forced bound.
    boggler = (PyBoggler if is_python else cpp_boggler)(trie, dims)
    ibb = PyBucketBoggler(trie, dims)
    for idx in itertools.product(*(range(len(cell)) for cell in cells)):
        i0, i1, i2, i3 = idx
        bd = " ".join(cells[i][letter] for i, letter in enumerate(idx))
        assert ibb.parse_board(bd)
        ibb.upper_bound(123)
        score = ibb.details().max_nomark
        # print(idx, bd, score)
        assert score == all_scores[0][idx]
        assert score == all_scores[1][idx]
        assert score == all_scores[2][idx]
        assert score == all_scores[3][idx]
        assert score == all_scores[4][idx]

        t = choices_to_trees[4][(0, i0), (1, i1), (2, i2), (3, i3)]
        assert score == (t.bound if t else 0)
        assert score == PyBoggler.multiboggle_score(boggler, bd.replace(" ", ""))
        assert score == boggler.score(bd.replace(" ", ""))
        # print(t.to_string(etb))


def test_build_invariants44():
    is_python = False  # Python is pretty slow for this one.
    dims = (4, 4)
    trie, otb = get_trie_otb("wordlists/enable2k.txt", dims, is_python)
    board = "bdfgjqvwxz e s bdfgjqvwxz r r n e e e e h bdfgjqvwxz t e bdfgjqvwxz"
    cells = board.split(" ")

    arena = otb.create_arena()
    assert otb.parse_board(board)
    root = otb.build_tree(arena)
    assert root.bound == snapshot(625)

    # the orderly bound is only a bit better for this board thanks to all the repeat "e"s.
    ibb = cpp_bucket_boggler(trie, dims)
    assert ibb.parse_board(board)
    ibb.upper_bound(123_456)
    ibuckets_score = ibb.details().max_nomark
    assert ibuckets_score == snapshot(4348)

    scores = eval_all(root, cells)

    # Cells with one letter are left out of the tree, so paths of the same word that
    # only differ in those cells collapse. Once you force all the remaining cells, the
    # scores fall between the Boggle score and the multiboggle score.
    best_score = 0
    boggler = cpp_boggler(trie, (4, 4))
    for idx in itertools.product(*(range(len(cell)) for cell in cells)):
        bd = "".join(cells[i][letter] for i, letter in enumerate(idx))
        multi_score = PyBoggler.multiboggle_score(boggler, bd)
        assert boggler.score(bd) <= scores[idx] <= multi_score
        best_score = max(scores[idx], best_score)

    assert best_score == snapshot(555)


def test_force_invariants44():
    is_python = False  # Python is pretty slow for this one.
    dims = (4, 4)
    trie, otb = get_trie_otb("wordlists/enable2k.txt", dims, is_python)
    base_board = "bdfgjqvwxz ae hklnrsty bdfgjqvwxz hklnrsty hklnrsty hklnrsty ai ao au ae hklnrsty bdfgjqvwxz hklnrsty ae bdfgjqvwxz"

    base_cells = base_board.split(" ")

    arena = otb.create_arena()
    assert otb.parse_board(base_board)
    root = otb.build_tree(arena)
    assert root.bound == snapshot(15051)

    forces = [
        (5, 0),
        (6, 1),
        (9, 1),
        (10, 1),
        (1, 1),
        (13, 6),
        (2, 5),
        (14, 1),
        (4, 4),
        (7, 1),
        (8, 1),
        (11, 0),
    ]

    t = root
    cells = [*base_cells]
    unforced_cells = {*range(16)}
    for cell, letter in forces:
        t = t.orderly_force_cell(cell, letter, arena)
        cells[cell] = cells[cell][letter]
        unforced_cells.remove(cell)

    assert t.bound == snapshot(320)
    forced_scores = eval_all(t, cells)

    board = " ".join(cells)
    cells = board.split(" ")
    assert otb.parse_board(board)
    direct_root = otb.build_tree(arena)

    # The builder leaves single-letter cells out of the tree, so the direct tree is
    # synchronized like the forced one. It's tighter still because paths of the same
    # word that only differ in the forced cells collapse into one.
    assert direct_root.bound == snapshot(258)
    direct_scores = eval_all(direct_root, cells)

    boggler = cpp_boggler(trie, dims)
    for seq, direct_score in direct_scores.items():
        bd = "".join(
            cells[i] if i not in unforced_cells else base_cells[i][seq[i]]
            for i in range(16)
        )
        assert boggler.score(bd) <= direct_score <= forced_scores[seq]

    # These scores should all match the multiboggle score
    indices = [base_cells[i].index(c) for i, c in enumerate(cells)]
    for seq, root_score in forced_scores.items():
        for cell in unforced_cells:
            indices[cell] = seq[cell]
            cells[cell] = base_cells[cell][seq[cell]]
        bd = "".join(cells)
        multiboggle_score = PyBoggler.multiboggle_score(boggler, bd)
        forced_score = t.score_with_forces(indices)
        assert forced_score == root_score
        assert multiboggle_score == root_score


def test_missing_top_choice():
    is_python = False  # Python is pretty slow for this one.
    dims = (4, 4)
    # TODO: cache the trie across tests
    trie, otb = get_trie_otb("wordlists/enable2k.txt", dims, is_python)
    base_cells = [
        "bcdfghjklmnpqrtvwxz",
        "bcdfgmpqvwxz",
        "aeijou",
        "bcdfghjklmnpqrtvwxz",
        "hklnrsty",
        "ej",  # 5
        "vw",  # 6
        "bcdfgmpqvwxz",
        "bcdfgmpqvwxz",
        "ej",  # 9
        "hklnrsty",
        "hklnrsty",
        "bcdfghjklmnpqrtvwxz",
        "aeijou",
        "hklnrsty",
        "aeiosuy",
    ]
    arena = otb.create_arena()
    assert otb.parse_board(" ".join(base_cells))
    root = otb.build_tree(arena)
    assert root.bound == snapshot(21049)

    forces = [
        (5, 0),
        (6, 0),
        (9, 0),
        (10, 4),
        (1, 0),
        (13, 1),
        (2, 3),
        (14, 5),
        (4, 4),
        (7, 6),
        (8, 8),
        (11, 4),
        (0, 13),
        (12, 13),
        (3, 3),  # this force triggers the "!top_choice" path in OrderlyForceCell
        (15, 0),
    ]

    t = root
    cells = [*base_cells]
    unforced_cells = {*range(16)}
    for cell, letter in forces:
        t = t.orderly_force_cell(cell, letter, arena)
        cells[cell] = cells[cell][letter]
        unforced_cells.remove(cell)

    # https://www.danvk.org/boggle/?board=rbjfrevpverrresa&multiboggle=1
    assert t.bound == snapshot(1029)


def test_word_scoring_bound():
    board = "lnrsy chkmpt lnrsy aeiou lnrsy aeiou bdfgjvwxz lnrsy chkmpt"
    bounds = {}
    for scoring in ("points", "words"):
        set_scoring(scoring)
        try:
            for is_python in (True, False):
                _, otb = get_trie_otb("testdata/boggle-words-9.txt", (3, 3), is_python)
                assert otb.parse_board(board)
                arena = otb.create_arena()
                bounds[scoring, is_python] = otb.build_tree(arena).bound
        finally:
            set_scoring("points")
    assert bounds["points", True] == bounds["points", False]
    assert bounds["words", True] == bounds["words", False]
    assert bounds["words", True] < bounds["points", True]


# Contains rpqaselinifcoita, which has "prequalifications", worth 16,384.
POWERS_BOARD = "lnrst prst q aeiou lnrst e lnr aeiou nrst i frst cdt aeiou aeiou t aers"


@pytest.fixture
def power_scoring():
    set_scoring("powers")
    yield
    set_scoring("points")


@pytest.mark.skipif(not WIDE_POINTS, reason="needs -DWIDE_POINTS")
def test_power_scoring_tree(power_scoring):
    dims = (4, 4)
    cells = POWERS_BOARD.split(" ")
    py_trie, py_otb = get_trie_otb("wordlists/enable2k.txt", dims, is_python=True)
    _, otb = get_trie_otb("wordlists/enable2k.txt", dims, is_python=False)
    assert py_otb.parse_board(POWERS_BOARD)
    assert otb.parse_board(POWERS_BOARD)
    arena = otb.create_arena()
    root = otb.build_tree(arena)
    assert root.bound == py_otb.build_tree(py_otb.create_arena()).bound
    assert root.bound > 2**16

    boggler = PyBoggler(py_trie, dims)
    split_cells = [cell for cell in SPLIT_ORDER[dims] if len(cells[cell]) > 1]
    rng = random.Random("powers")
    boards = ["rpqaselinifcoita"]
    boards += ["".join(rng.choice(c) for c in cells) for _ in range(200)]
    for board in boards:
        node = root
        for cell in split_cells:
            letter = cells[cell].index(board[cell])
            next_node = node.orderly_force_cell(cell, letter, arena)
            assert next_node.bound <= node.bound
            node = next_node
        # The multi-Boggle score can count a word more than once.
        assert node.bound == boggler.multiboggle_score(board)


@pytest.mark.skipif(WIDE_POINTS, reason="works with -DWIDE_POINTS")
def test_power_scoring_overflow(power_scoring):
    _, otb = get_trie_otb("wordlists/enable2k.txt", (4, 4), is_python=False)
    assert otb.parse_board(POWERS_BOARD)
    with pytest.raises(RuntimeError, match="WIDE_POINTS"):
        otb.build_tree(otb.create_arena())
