#pragma once

// Zobrist hashing: turning a whole position into one 64-bit number, its "key".
//
// Every (piece, square) pair gets its own random 64-bit number, and so do the
// castling rights, the en passant file and "black to move". A position's key
// is every number that applies to it, XORed together:
//
//   key = Z[white rook][a1] ^ Z[white knight][b1] ^ ... ^ Z[castling KQkq] ^ ...
//
// Why XOR? Because it undoes itself: x ^ z ^ z == x. So a move doesn't need
// the whole board added up again. Moving a knight from g1 to f3 is just
//
//   key ^= Z[white knight][g1];   // take it off g1
//   key ^= Z[white knight][f3];   // put it on f3
//
// and the order things were XORed in doesn't matter, so the same position
// always gets the same key, however it was reached:
//   1. Nf3 Nf6 2. d4   and   1. d4 Nf6 2. Nf3   end with the same key.
//
// Two different positions can in principle share a key, but with 2^64 (about
// 18 billion billion) possible keys it is so unlikely that engines accept it.

#include <cstdint>

#include "types.h"

using Key = std::uint64_t;

struct ZobristKeys {
    Key piece[PIECE_NB][SQUARE_NB];
    Key castling[16];      // one for each combination of the 4 castling rights (0 = none)
    Key enPassantFile[8];  // the file is enough: the rank follows from who is to move
    Key blackToMove;       // XORed in when Black is to move (White to move adds nothing)
};

namespace zobrist_detail {

// SplitMix64: a tiny generator of random-looking numbers. It always starts
// from the same seed, so every run of the engine gets the same keys, and a
// key printed while debugging means the same thing next time.
constexpr Key splitmix64(Key& state) {
    Key z = (state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

constexpr ZobristKeys make_keys() {
    ZobristKeys k{};
    Key state = 2026;
    for (auto& squares : k.piece)
        for (Key& key : squares)
            key = splitmix64(state);
    for (Key& key : k.castling)
        key = splitmix64(state);
    k.castling[NO_CASTLING] = 0;  // no rights: nothing to add
    for (Key& key : k.enPassantFile)
        key = splitmix64(state);
    k.blackToMove = splitmix64(state);
    return k;
}

}  // namespace zobrist_detail

// Worked out by the compiler (constexpr), so it's ready before the program starts.
inline constexpr ZobristKeys ZOBRIST = zobrist_detail::make_keys();
