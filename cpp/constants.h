#ifndef CONSTANTS_H
#define CONSTANTS_H

// clang-format off

// Points for a word, indexed by its length with "Qu" counted as two letters.
// There's only one "Qu" die, but we allow a board with many of Qus.
// This prevents reading uninitialized memory on words with lots of Qus, which
// can cause spuriously high scores.
// Not const so that SetWordScores can switch scoring schemes (e.g. to count words)
// at startup. Lookups cost the same either way: the index is always a runtime length.
inline unsigned int gWordScores[] = {
    // 1, 2, 3, 4, 5, 6, 7,  8,  9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25
    0, 0, 0, 1, 1, 2, 3, 5, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11};

constexpr unsigned int kMaxStandardScore = 11;

// 5x5 board, 26 letters.
const int MAX_CELLS = 5 * 5;
const int MAX_STACK_DEPTH = MAX_CELLS * 26;

// clang-format on

// How SumNode's 64-bit header is split up. Powers of two scoring needs more room for
// points, which only leaves enough for the cells of a 4x4 board.
#ifdef WIDE_POINTS
constexpr bool kWidePoints = true;
constexpr int kPointsBits = 21;
constexpr int kBoundBits = 27;
constexpr int kCellBits = 16;
#else
constexpr bool kWidePoints = false;
constexpr int kPointsBits = 16;
constexpr int kBoundBits = 23;
constexpr int kCellBits = 25;
#endif
static_assert(kPointsBits + kBoundBits + kCellBits == 64);
constexpr unsigned int kMaxPoints = (1u << kPointsBits) - 1;

#endif  // CONSTANTS_H
