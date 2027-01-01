import random

import pytest
from cpp_boggle import Trie

from boggle.anneal import A_TO_Z
from boggle.dimensional_bogglers import Bogglers, VariantBogglers
from boggle.hillclimb import neighbors


@pytest.fixture(scope="module")
def trie():
    return Trie.create_from_file("wordlists/enable2k.txt")


@pytest.mark.parametrize("dims", VariantBogglers.keys())
def test_matches_boggler(trie, dims):
    boggler = Bogglers[dims](trie)
    variant_boggler = VariantBogglers[dims](trie)
    rng = random.Random(2027)
    w, h = dims
    for letters in ("abcdefghijklmnopqrstuvwxyz", "aeinrstlod", "eeeeqiust", "est"):
        for _ in range(5):
            board = "".join(rng.choices(letters, k=w * h))
            expected = {(boggler.score(n), n) for n in neighbors(board, A_TO_Z)}
            actual = variant_boggler.score_variants(board)
            assert len(actual) == len(expected)
            assert {*actual} == expected


def test_good_boards(trie):
    for dims, board in (
        ((4, 4), "perslatgsineters"),
        ((5, 5), "ligdrmanesietildsracsepes"),
    ):
        boggler = Bogglers[dims](trie)
        expected = {(boggler.score(n), n) for n in neighbors(board, A_TO_Z)}
        assert {*VariantBogglers[dims](trie).score_variants(board)} == expected


def test_min_score_and_letters(trie):
    board = "perslatgsineters"
    boggler = Bogglers[4, 4](trie)
    letters = "abdeg"
    expected = {
        (boggler.score(n), n) for n in neighbors(board, [ord(c) for c in letters])
    }
    actual = VariantBogglers[4, 4](trie).score_variants(board, 3000, letters)
    assert {*actual} == {(score, n) for score, n in expected if score >= 3000}
    assert 1 < len(actual) < len(expected)


def test_invalid_board(trie):
    b = VariantBogglers[2, 2](trie)
    assert b.score_variants("abc") == []
    assert b.score_variants("ab.d") == []
