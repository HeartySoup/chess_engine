#include "bitboard.h"

#include <format>

// The actual arrays promised by "extern" in bitboard.h. Arrays like these,
// created outside any function, start out filled with zeros.
Bitboard PawnAttacks[COLOR_NB][SQUARE_NB];
Bitboard KnightAttacks[SQUARE_NB];
Bitboard KingAttacks[SQUARE_NB];

namespace {

// The square reached from s by moving df files to the right and dr ranks up,
// as a bitboard. Returns an empty bitboard if that would leave the board.
//
// Working with file and rank separately, instead of just adding to the
// square number, is what stops pieces from "wrapping around" the edge:
// one file right of h4 is off the board, but square number H4 + 1 is A5.
Bitboard step(Square s, int df, int dr) {
    int file = file_of(s) + df;
    int rank = rank_of(s) + dr;
    if (file < 0 || file > 7 || rank < 0 || rank > 7) return 0;
    return square_bb(make_square(file, rank));
}

// All squares a sliding piece on s sees in one direction (df, dr): keep
// stepping until we leave the board or land on an occupied square. That
// occupied square is included, but nothing behind it.
Bitboard ray(Square s, int df, int dr, Bitboard occupied) {
    Bitboard attacks = 0;
    int file = file_of(s) + df;
    int rank = rank_of(s) + dr;
    while (file >= 0 && file <= 7 && rank >= 0 && rank <= 7) {
        Bitboard sq = square_bb(make_square(file, rank));
        attacks |= sq;
        if (sq & occupied) break;  // a piece is in the way: can't see past it
        file += df;
        rank += dr;
    }
    return attacks;
}

}  // namespace

Bitboard bishop_attacks(Square s, Bitboard occupied) {
    return ray(s, 1, 1, occupied)     // up-right
         | ray(s, 1, -1, occupied)    // down-right
         | ray(s, -1, -1, occupied)   // down-left
         | ray(s, -1, 1, occupied);   // up-left
}

Bitboard rook_attacks(Square s, Bitboard occupied) {
    return ray(s, 0, 1, occupied)     // up
         | ray(s, 1, 0, occupied)     // right
         | ray(s, 0, -1, occupied)    // down
         | ray(s, -1, 0, occupied);   // left
}

void init_attack_tables() {
    // Each piece's possible steps, as (files right, ranks up).
    const int knightSteps[8][2] = { {1, 2}, {2, 1}, {2, -1}, {1, -2}, {-1, -2}, {-2, -1}, {-2, 1}, {-1, 2} };
    const int kingSteps[8][2]   = { {0, 1}, {1, 1}, {1, 0}, {1, -1}, {0, -1}, {-1, -1}, {-1, 0}, {-1, 1} };

    for (int i = 0; i < SQUARE_NB; ++i) {
        Square s = Square(i);

        // Pawns capture one square diagonally forward: up for white, down for black.
        PawnAttacks[WHITE][s] = step(s, -1, 1) | step(s, 1, 1);
        PawnAttacks[BLACK][s] = step(s, -1, -1) | step(s, 1, -1);

        // OR together every square the knight / king can step to.
        KnightAttacks[s] = 0;
        for (const auto& [df, dr] : knightSteps)
            KnightAttacks[s] |= step(s, df, dr);

        KingAttacks[s] = 0;
        for (const auto& [df, dr] : kingSteps)
            KingAttacks[s] |= step(s, df, dr);
    }
}

std::string bitboard_to_string(Bitboard b) {
    std::string out;
    for (int rank = 7; rank >= 0; --rank) {
        out += char('1' + rank);
        out += ' ';
        for (int file = 0; file < 8; ++file) {
            out += ' ';
            out += (b & square_bb(make_square(file, rank))) ? 'X' : '.';
        }
        out += '\n';
    }
    out += "   a b c d e f g h\n\n";

    out += std::format("hex     : 0x{:016X}\n", b);
    out += "squares :";
    for (Bitboard rest = b; rest; )   // pop_lsb in action: visit each set square
        out += ' ' + square_to_string(pop_lsb(rest));
    out += '\n';
    return out;
}
