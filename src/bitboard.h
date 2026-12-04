#pragma once

// Bitboard tools: looping over the squares in a bitboard, printing one, and
// the precomputed attack tables for pawns, knights and kings.

#include <bit>
#include <string>

#include "types.h"

// ---------------------------------------------------------------------------
// Looping over a bitboard
// ---------------------------------------------------------------------------

// The lowest-numbered square in b. b must not be empty.
// std::countr_zero counts the 0-bits below the lowest 1-bit, and that count
// is exactly the square number of that bit.
inline Square lsb(Bitboard b) { return Square(std::countr_zero(b)); }

// Removes the lowest square from b and returns it. This is the standard way
// to visit every square in a bitboard:
//
//     while (b) {
//         Square s = pop_lsb(b);
//         ...
//     }
inline Square pop_lsb(Bitboard& b) {
    Square s = lsb(b);
    b &= b - 1;  // clears the lowest 1-bit (b - 1 flips that bit and every 0 below it)
    return s;
}

// A picture of a bitboard (X = bit set), its value in hex, and the list of
// squares in it. For debugging.
std::string bitboard_to_string(Bitboard b);

// ---------------------------------------------------------------------------
// Attack tables
//
// A knight on g1 attacks e2, f3 and h3, no matter what else is on the board.
// So instead of working attacks out again and again during the search, we
// work them out once for every square when the program starts, and after
// that it's a lookup: knight_attacks(G1) is a bitboard with e2, f3, h3 set.
//
// The same works for kings, and for pawns, which need one table per color
// because white pawns capture upward and black pawns downward.
// (Bishops, rooks and queens are harder: other pieces can block them.
// They come in part 2.)
// ---------------------------------------------------------------------------

// Fills the tables below. Call it once, at the start of main().
void init_attack_tables();

// "extern" says these arrays exist without creating them here; they are
// created in bitboard.cpp. It's the same header/.cpp split as for functions:
// the header promises, the .cpp delivers.
extern Bitboard PawnAttacks[COLOR_NB][SQUARE_NB];
extern Bitboard KnightAttacks[SQUARE_NB];
extern Bitboard KingAttacks[SQUARE_NB];

inline Bitboard pawn_attacks(Color c, Square s) { return PawnAttacks[c][s]; }
inline Bitboard knight_attacks(Square s) { return KnightAttacks[s]; }
inline Bitboard king_attacks(Square s) { return KingAttacks[s]; }

// ---------------------------------------------------------------------------
// Sliding pieces: bishops, rooks and queens
//
// These can't be a fixed table, because what they attack depends on what is
// in the way. A rook on a1 sees the whole a-file on an empty board, but only
// a2 and a3 if a piece stands on a3. So these functions also take the
// board's occupied squares.
//
// In each direction the result includes the first piece hit, whatever its
// color: an enemy piece there can be captured, and a friendly one is
// defended. Move generation removes squares with your own pieces later.
//
// They walk the board one square at a time, which is simple but not the
// fastest way. Later they can be swapped for "magic bitboards" (a big lookup
// table) without changing any code that calls them.
// ---------------------------------------------------------------------------
Bitboard bishop_attacks(Square s, Bitboard occupied);
Bitboard rook_attacks(Square s, Bitboard occupied);

inline Bitboard queen_attacks(Square s, Bitboard occupied) {
    return bishop_attacks(s, occupied) | rook_attacks(s, occupied);
}

// Attacks of any piece, picked by its type. (The color only matters for pawns.)
inline Bitboard piece_attacks(Piece p, Square s, Bitboard occupied) {
    switch (type_of(p)) {
        case PAWN:   return pawn_attacks(color_of(p), s);
        case KNIGHT: return knight_attacks(s);
        case BISHOP: return bishop_attacks(s, occupied);
        case ROOK:   return rook_attacks(s, occupied);
        case QUEEN:  return queen_attacks(s, occupied);
        case KING:   return king_attacks(s);
    }
    return 0;
}
