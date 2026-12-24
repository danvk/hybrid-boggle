from boggle.split_order import (
    COMMON,
    RARE,
    SPLIT_ORDER,
    VOWELS,
    split_order_for_class,
)

ANY = "abcdefghijklmnopqrstuvwxyz"
BUCKETS = {"V": VOWELS, "L": COMMON, "C": RARE, "*": ANY}
DEFAULT = SPLIT_ORDER[(4, 4)]


def order(board: str):
    return split_order_for_class([BUCKETS[c] for c in board], (4, 4))


def test_split_order_for_class():
    # Rare middle cells (5, 9) wait for two edge cells, and rare edge cells go last.
    # * L V *
    # C C V L
    # L C L C
    # * V C *
    assert order("*LV*CCVLLCLC*VC*") == (
        *(6, 10),  # vowel, common middle
        *(13, 2),  # two of the vowel edges
        *(5, 9),  # rare middle
        *(1, 7, 8),  # common edges
        *(14, 4, 11),  # rare edges
        *(0, 12, 3, 15),
    )


def test_split_order_all_rare():
    assert order("*CC*CCCCCCCC*CC*") == DEFAULT


def test_split_order_is_permutation():
    for i in range(3**12):
        if i % 997:
            continue
        inner = []
        for _ in range(12):
            inner.append("VLC"[i % 3])
            i //= 3
        board = "*{}{}*{}*{}{}*".format(*inner[:2], "".join(inner[2:10]), *inner[10:])
        assert sorted(order(board)) == [*range(16)]


def test_split_order_many_vowels():
    assert order("*VV*VCVVCCCC*VC*") != DEFAULT
    assert order("*VV*VCVVCCCC*VV*") == DEFAULT


def test_split_order_other_buckets():
    cells = [BUCKETS[c] for c in "*LV*CCVLLCLC*VC*"]
    cells[5] = "bcdfg"
    assert split_order_for_class(cells, (4, 4)) == DEFAULT
    cells = [VOWELS, COMMON, RARE] * 3
    assert split_order_for_class(cells, (3, 3)) == SPLIT_ORDER[(3, 3)]
