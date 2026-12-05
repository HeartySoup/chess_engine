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

// ---------------------------------------------------------------------------
// Shifting a whole bitboard
//
// Moving one square is a fixed change in square number (see the diagram in
// types.h): up is +8, right is +1, up-right is +9, and so on. So shifting a
// bitboard's bits moves every piece in it at once: shift(pawns, NORTH) is
// "every pawn one square up", in a single operation.
//
// Sideways moves need care: h4 shifted right by 1 would land on a5, wrapping
// around the edge. So anything on the h-file is removed before shifting
// right, and anything on the a-file before shifting left. Up and down need
// nothing: bits shifted past either end of the number simply fall off.
// ---------------------------------------------------------------------------
enum Direction : int {
    NORTH = 8,       SOUTH = -8,
    EAST = 1,        WEST = -1,
    NORTH_EAST = 9,  NORTH_WEST = 7,
    SOUTH_EAST = -7, SOUTH_WEST = -9,
};

constexpr Bitboard shift(Bitboard b, Direction d) {
    switch (d) {
        case NORTH:      return b << 8;
        case SOUTH:      return b >> 8;
        case EAST:       return (b & ~FILE_H_BB) << 1;
        case WEST:       return (b & ~FILE_A_BB) >> 1;
        case NORTH_EAST: return (b & ~FILE_H_BB) << 9;
        case NORTH_WEST: return (b & ~FILE_A_BB) << 7;
        case SOUTH_EAST: return (b & ~FILE_H_BB) >> 7;
        case SOUTH_WEST: return (b & ~FILE_A_BB) >> 9;
    }
    return 0;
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
// (Bishops, rooks and queens are harder, because other pieces can block
// them. They're further down.)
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
// How they're looked up: "magic bitboards"
//
// For a rook on a given square, only some squares can block it: the ones on
// its rank and file, not counting the board edge (a piece on the edge
// square changes nothing, because the ray ends there either way). That's at
// most 12 squares, so there are at most 2^12 = 4096 ways they can be filled,
// and each way gives one answer. All the answers are worked out once at
// startup and stored in a table.
//
// The clever part is turning "which of those squares are filled" into a
// table position fast:
//   1. keep only the squares that matter:  occupied & mask
//   2. multiply by this square's "magic" number
//   3. keep only the top bits of the result (>> shift)
// The multiplication copies the scattered blocker bits up into the top of
// the number, where they form the table position. Magic numbers that do
// this without mixing up two different blocker layouts are found by trial
// and error when the program starts (see init_magics in bitboard.cpp).
// ---------------------------------------------------------------------------

// Everything needed to look up attacks from one square, for bishops or rooks.
struct Magic {
    Bitboard mask;      // the squares that can block this piece (edges left out)
    Bitboard magic;     // the magic multiplier
    Bitboard* attacks;  // this square's slice of the attack table
    int shift;          // 64 minus the number of squares in mask

    // Turns "which mask squares are occupied" into a position in the table.
    unsigned index(Bitboard occupied) const {
        return unsigned(((occupied & mask) * magic) >> shift);
    }
};

extern Magic BishopMagics[SQUARE_NB];
extern Magic RookMagics[SQUARE_NB];

inline Bitboard bishop_attacks(Square s, Bitboard occupied) {
    const Magic& m = BishopMagics[s];
    return m.attacks[m.index(occupied)];
}

inline Bitboard rook_attacks(Square s, Bitboard occupied) {
    const Magic& m = RookMagics[s];
    return m.attacks[m.index(occupied)];
}

inline Bitboard queen_attacks(Square s, Bitboard occupied) {
    return bishop_attacks(s, occupied) | rook_attacks(s, occupied);
}

// ---------------------------------------------------------------------------
// Lines between squares (used for pins and for blocking checks)
//
// between_bb(a, b): the squares strictly between a and b, if they share a
//                   rank, file or diagonal; empty otherwise.
//                   between_bb(E1, E8) = e2..e7.
// line_bb(a, b):    the whole line through a and b, edge to edge, if they
//                   share one; empty otherwise. line_bb(E1, E4) = e1..e8.
// Both are filled in by init_attack_tables.
// ---------------------------------------------------------------------------
extern Bitboard BetweenBB[SQUARE_NB][SQUARE_NB];
extern Bitboard LineBB[SQUARE_NB][SQUARE_NB];

inline Bitboard between_bb(Square a, Square b) { return BetweenBB[a][b]; }
inline Bitboard line_bb(Square a, Square b) { return LineBB[a][b]; }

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
