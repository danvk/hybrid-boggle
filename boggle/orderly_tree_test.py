import itertools
import math
import random

import pytest
from cpp_boggle import Trie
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


def force(tree, depth, choices, cells, split_order, arena):
    """Force the cell at a depth, given a letter for each cell."""
    cell = split_order[depth]
    return tree.dedup_force_cell(
        cell,
        choices[cell],
        cells,
        split_order[depth + 1 :],
        [(c, choices[c]) for c in split_order[:depth]],
        arena,
    )


@pytest.mark.parametrize("shuffle_order", [False, True])
@pytest.mark.parametrize("scoring", ["points", "words"])
@pytest.mark.parametrize(
    "dims, dict_file, num_classes",
    [
        ((3, 3), "testdata/boggle-words-9.txt", 40),
        ((3, 4), "wordlists/enable2k.txt", 15),
        ((4, 4), "wordlists/enable2k.txt", 6),
        ((4, 5), "testdata/boggle-words-9.txt", 2),
        ((5, 5), "testdata/boggle-words-9.txt", 1),
    ],
)
def test_dedup_force_to_board(scoring, dims, dict_file, num_classes, shuffle_order):
    """No bound is ever less than the score of a board that's still possible. Once every
    cell is forced, the bound is exactly the score."""
    set_scoring(scoring)
    try:
        trie, otb = get_trie_otb(dict_file, dims, is_python=False)
        boggler = cpp_boggler(trie, dims)
        num_cells = dims[0] * dims[1]
        split_order = [*SPLIT_ORDER[dims]]
        rng = random.Random(f"{dims}{scoring}")
        num_tighter = 0
        for _ in range(num_classes):
            if shuffle_order:
                rng.shuffle(split_order)
                otb.set_split_order(split_order)
            cells = random_class(rng, num_cells, *split_order[:2])
            assert otb.parse_board(" ".join(cells))
            arena = otb.create_arena()
            root = otb.build_tree(arena, word_sets_min_paths=1)
            assert arena.has_word_sets()

            # Go down the tree and back up, as when breaking a class. The numbers for
            # word sets get reused after each reset_level.
            choices = [0] * num_cells
            trees = [root]
            levels = []
            for _ in range(200):
                for cell in split_order[len(trees) - 1 :]:
                    choices[cell] = rng.randrange(len(cells[cell]))
                score = boggler.score("".join(c[i] for c, i in zip(cells, choices)))
                while len(trees) <= num_cells:
                    levels.append(arena.save_level())
                    depth = len(trees) - 1
                    tree = trees[-1]
                    if tree and tree.children:
                        cell = split_order[depth]
                        plain = tree.orderly_force_cell(cell, choices[cell], arena)
                        tree = force(tree, depth, choices, cells, split_order, arena)
                        bound = tree.bound if tree else 0
                        assert bound <= (plain.bound if plain else 0)
                        num_tighter += bool(plain) and bound < plain.bound
                    trees.append(tree)
                    assert (tree.bound if tree else 0) >= score
                assert (tree.bound if tree else 0) == score, cells

                depth = rng.randrange(num_cells)
                arena.reset_level(levels[depth])
                del levels[depth:]
                del trees[depth + 1 :]
        assert num_tighter > 0
    finally:
        set_scoring("points")


def test_dedup_force_matches_python():
    dims = (3, 3)
    dict_file = "testdata/boggle-words-9.txt"
    split_order = SPLIT_ORDER[dims]
    # The C++ builder does not keep its trie alive.
    _py_trie, py_otb = get_trie_otb(dict_file, dims, is_python=True)
    _trie, otb = get_trie_otb(dict_file, dims, is_python=False)
    rng = random.Random(0)
    for _ in range(20):
        cells = random_class(rng, 9, *split_order[:2])
        choices = [rng.randrange(len(cell)) for cell in cells]
        trees = []
        for builder in (py_otb, otb):
            assert builder.parse_board(" ".join(cells))
            arena = builder.create_arena()
            tree = builder.build_tree(arena, word_sets_min_paths=1)
            shapes = [tree_shape(tree)]
            for depth in range(9):
                if tree and tree.children:
                    tree = force(tree, depth, choices, cells, split_order, arena)
                if isinstance(tree, SumNode):
                    tree.assert_invariants(builder)
                shapes.append(tree_shape(tree))
            trees.append(shapes)
        assert trees[0] == trees[1]


@pytest.mark.parametrize("is_python", [True, False])
def test_word_sets_build(is_python):
    """Trees with word sets and with points are the same until you force a cell, and can
    exist at the same time."""
    dims = (3, 3)
    _trie, otb = get_trie_otb("testdata/boggle-words-9.txt", dims, is_python)
    assert otb.parse_board("lnrsy chkmpt . aeiou aeiou aeiou . lnrsy e")
    set_arena = otb.create_arena()
    set_tree = otb.build_tree(set_arena, word_sets_min_paths=1)
    arena = otb.create_arena()
    tree = otb.build_tree(arena)
    assert set_arena.has_word_sets()
    assert not arena.has_word_sets()
    assert tree_shape(tree) == tree_shape(set_tree)

    num_paths = otb.get_stats().n_paths
    for min_paths, expected in [(num_paths, True), (num_paths + 1, False)]:
        arena = otb.create_arena()
        otb.build_tree(arena, word_sets_min_paths=min_paths)
        assert arena.has_word_sets() == expected

    with pytest.raises(ValueError):
        tree.dedup_force_cell(4, 0, ["ab"] * 9, [], [], arena)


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
