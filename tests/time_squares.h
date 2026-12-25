// The clock in the top left corner of the busy window: 48 black or white squares, each an 80th of the picture wide.
// The same as in mac/Tests/e2e/busy.swift: 42 bits of milliseconds since 1970, the highest first, then 6 bits to
// check them, the sum of its groups of 6.
#pragma once
#include <cstddef>
#include <cstdint>

namespace deskcam::testing {

inline constexpr int kSquares = 48;
inline constexpr int kSquaresInARow = 80; // So many would fill the width of the picture.

inline uint64_t SquaresOf(uint64_t time)
{
    uint64_t sum = 0;
    for (int i = 0; i < 7; ++i) sum += time >> (6 * i) & 63;
    return time << 6 | (sum & 63);
}

// The time in the squares of a picture, from its brightness (16 to 235), or 0 when they cannot be read.
inline uint64_t TimeShown(const uint8_t* y, uint32_t width)
{
    const uint32_t cell = width / kSquaresInARow;
    uint64_t code = 0;
    for (uint32_t i = 0; i < kSquares; ++i) {
        const uint8_t luma = y[size_t(cell / 2) * width + i * cell + cell / 2];
        if (luma > 90 && luma < 160) return 0;
        code = code << 1 | uint64_t(luma > 125);
    }
    const uint64_t time = code >> 6;
    return SquaresOf(time) == code ? time : 0;
}

}
