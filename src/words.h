#pragma once

#include <string>
#include <vector>

#include "bitboard.h"
#include "board.h"
#include "notation.h"

// Small pieces of text for sentences about the board.

inline std::string name_of(Color c) { return c == WHITE ? "White" : "Black"; }
inline const char* word_of(PieceType t) {
    constexpr const char* WORDS[] = {"pawn", "knight", "bishop", "rook", "queen", "king"};
    return WORDS[int(t)];
}
inline std::string capital(std::string s) {
    if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = char(s[0] - 'a' + 'A');
    return s;
}
// "a, b and c"
inline std::string listed(const std::vector<std::string>& parts) {
    std::string s;
    for (std::size_t i = 0; i < parts.size(); ++i) s += (i == 0 ? "" : i + 1 == parts.size() ? " and " : ", ") + parts[i];
    return s;
}
inline std::string squares_text(Bitboard b) {
    std::vector<std::string> all;
    while (b) all.push_back(square_to_string(pop_lsb(b)));
    return listed(all);
}
inline std::string piece_on_text(const Board& b, Square s) { return std::string(word_of(type_of(b.piece_on(s)))) + " on " + square_to_string(s); }
// "the queen", or "the rook on d1" if there are more of them
inline std::string the_piece(const Board& b, Square s) {
    const Piece p = b.piece_on(s);
    const Bitboard same = b.pieces(p);
    return "the " + (same & (same - 1) ? piece_on_text(b, s) : std::string(word_of(type_of(p))));
}
inline std::string the_pieces(const Board& b, Bitboard squares) {
    std::vector<std::string> all;
    while (squares) all.push_back(the_piece(b, pop_lsb(squares)));
    return listed(all);
}
// " isn't developed yet", or "much", if one of these knights and bishops has moved before
// and is back on the first rank, or a rook is among them.
inline std::string not_developed(const Board& b, Bitboard pieces) {
    const bool many = (pieces & (pieces - 1)) != 0;
    bool moved = false;
    while (pieces) {
        const Square s = pop_lsb(pieces);
        const PieceType t = type_of(b.piece_on(s));
        const int f = file_of(s);
        moved |= t == KNIGHT ? f != 1 && f != 6 : t == BISHOP ? f != 2 && f != 5 : true;
    }
    return std::string(many ? " aren't" : " isn't") + " developed " + (moved ? "much" : "yet");
}
inline std::string file_text(int f) { return std::string(1, char('a' + f)) + "-file"; }
// "9... Ng4"
inline std::string move_text(const Board& b, Move m) { return line_to_san(b, {m}); }
