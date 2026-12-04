#pragma once

#include <cstdint>
#include <string>

#include "types.h"

// What kind of move it is, in 4 bits. The values are chosen so that single
// bits can be tested on their own:
//   bit 3 (value 8) set  -> it's a promotion
//   bit 2 (value 4) set  -> it's a capture
//   for promotions, the lowest 2 bits say which piece: 0 knight, 1 bishop, 2 rook, 3 queen
enum MoveFlag : int {
    QUIET                = 0,   // 0000  ordinary move, nothing captured
    DOUBLE_PAWN_PUSH     = 1,   // 0001  pawn moves two squares (creates an en passant square)
    KING_CASTLE          = 2,   // 0010  O-O
    QUEEN_CASTLE         = 3,   // 0011  O-O-O
    CAPTURE              = 4,   // 0100
    EP_CAPTURE           = 5,   // 0101  en passant capture
    KNIGHT_PROMO         = 8,   // 1000
    BISHOP_PROMO         = 9,   // 1001
    ROOK_PROMO           = 10,  // 1010
    QUEEN_PROMO          = 11,  // 1011
    KNIGHT_PROMO_CAPTURE = 12,  // 1100
    BISHOP_PROMO_CAPTURE = 13,  // 1101
    ROOK_PROMO_CAPTURE   = 14,  // 1110
    QUEEN_PROMO_CAPTURE  = 15,  // 1111
};
constexpr int CAPTURE_BIT   = 0b0100;
constexpr int PROMOTION_BIT = 0b1000;

// A move, packed into one 16-bit number:
//
//    bits 15..12   bits 11..6   bits 5..0
//   [   flag    ] [    to    ] [   from   ]
//
// 6 bits are enough for a square (0..63), and 4 bits for the flag.
// Keeping moves this small matters: the search will create and store
// millions of them, and a 16-bit value is as cheap to copy as an int.
class Move {
public:
    constexpr Move() = default;  // the "null move" (all zeros), meaning "no move"
    constexpr Move(Square from, Square to, MoveFlag flag = QUIET)
        : data(std::uint16_t(from | (to << 6) | (flag << 12))) {}

    // Unpacking: shift the field down to bit 0, then keep only its bits.
    // 0x3F is 63, i.e. six 1-bits, which keeps exactly one square's worth.
    constexpr Square from() const { return Square(data & 0x3F); }
    constexpr Square to() const { return Square((data >> 6) & 0x3F); }
    constexpr MoveFlag flag() const { return MoveFlag(data >> 12); }

    constexpr bool is_capture() const { return (flag() & CAPTURE_BIT) != 0; }
    constexpr bool is_promotion() const { return (flag() & PROMOTION_BIT) != 0; }

    // Which piece a pawn promotes to. Only meaningful if is_promotion().
    constexpr PieceType promotion_type() const { return PieceType(KNIGHT + (flag() & 3)); }

    constexpr bool is_null() const { return data == 0; }
    constexpr bool operator==(const Move&) const = default;

    // The move as UCI writes it: "e2e4", or "e7e8q" for a promotion.
    std::string to_uci() const {
        if (is_null()) return "0000";
        std::string s = square_to_string(from()) + square_to_string(to());
        if (is_promotion()) s += "nbrq"[flag() & 3];
        return s;
    }

private:
    std::uint16_t data = 0;
};
