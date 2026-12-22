// Small changes of a position, for the tools that take a cause off the board
// and look what happens to the idea (cause_test, cause_together).
#pragma once

#include <bit>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "bitboard.h"
#include "board.h"

// One change: the piece on `from` goes to `to`; without a `from` a pawn is
// added, without a `to` one is taken away.
struct Change { Piece piece; Square from, to; };
inline std::string apply(const Board& b, const Change& c) {
    Piece at[64];
    for (int s = 0; s < 64; ++s) at[s] = b.piece_on(Square(s));
    if (c.from != NO_SQUARE) at[c.from] = NO_PIECE;
    if (c.to != NO_SQUARE) at[c.to] = c.piece;
    std::string fen;
    for (int r = 7; r >= 0; --r) {
        int empty = 0;
        for (int f = 0; f < 8; ++f) {
            const Piece p = at[r * 8 + f];
            if (p == NO_PIECE) { ++empty; continue; }
            if (empty) fen += char('0' + empty);
            empty = 0;
            fen += "PNBRQKpnbrqk"[p];
        }
        if (empty) fen += char('0' + empty);
        if (r) fen += '/';
    }
    // Castling stays possible if the king and rook are where they were.
    std::string rights;
    const int have = b.castling_rights();
    const std::pair<int, std::pair<int, char>> CORNERS[] = {{WHITE_OO, {7, 'K'}}, {WHITE_OOO, {0, 'Q'}}, {BLACK_OO, {63, 'k'}}, {BLACK_OOO, {56, 'q'}}};
    for (const auto& [flag, corner] : CORNERS)
        if ((have & flag) && at[corner.first] == b.piece_on(Square(corner.first))) rights += corner.second;
    return fen + (b.side_to_move() == WHITE ? " w " : " b ") + (rights.empty() ? "-" : rights) + " - 0 20";
}

inline std::vector<Change> changes(const Board& b, Square keep) {
    std::vector<Change> all;
    for (int s = 0; s < 64; ++s) {
        const Piece p = b.piece_on(Square(s));
        if (p == NO_PIECE || Square(s) == keep) continue;
        for (int t = 0; t < 64; ++t) {
            const int df = std::abs((s & 7) - (t & 7)), dr = std::abs((s >> 3) - (t >> 3));
            if (s == t || Square(t) == keep || b.piece_on(Square(t)) != NO_PIECE || std::max(df, dr) > 2) continue;
            if (type_of(p) == KING && (b.castling_rights() & (color_of(p) == WHITE ? WHITE_OO | WHITE_OOO : BLACK_OO | BLACK_OOO))) continue;
            if (type_of(p) == PAWN && (df + dr > 1 || t < 8 || t >= 56)) continue;
            all.push_back({p, Square(s), Square(t)});
        }
        if (type_of(p) == PAWN) all.push_back({p, Square(s), NO_SQUARE});
    }
    for (Color c : {WHITE, BLACK}) {
        if (std::popcount(b.pieces(c, PAWN)) >= 8) continue;
        for (int t = 8; t < 56; ++t)
            if (b.piece_on(Square(t)) == NO_PIECE && Square(t) != keep && (c == WHITE ? t < 48 : t >= 16)) all.push_back({make_piece(c, PAWN), NO_SQUARE, Square(t)});
    }
    return all;
}
