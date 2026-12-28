#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// "The king isn't safe" helps nobody. A player asks: what is missing in front of
// it, which line leads to it, and on which square can I break in?
//
// So this names them:
//   cover   what is wrong with the king's cover: a pawn that is gone, an open
//           file and who stands on it, a king that is out in the open or still
//           in the middle (and what is in the way of castling)
//   spot    the square next to the king where to break in: who attacks it, and
//           who protects it. None if no square stands out
//
// All of it is counted on the board, so it's true whenever it's told. But which
// square matters? The first idea, "attacked, and only the king protects it", was
// no better than chance: Stockfish went there in 45%, and to the other squares
// next to the king in 47%. So the rule was fitted to what Stockfish does in 445
// positions from games between people. In 586 others it put a piece on the named
// square within five moves in 51%, and on another one next to the king in 7%
// (then 102 more: 53% and 7%).
// What counts most: two attackers instead of one, and that a piece can land there
// without being lost.
//
// Tried and dropped: naming a piece that could join in with its next move. That
// very move came in only 2 of 34.
// ---------------------------------------------------------------------------
struct KingView {
    Color side = WHITE;        // whose king
    Square king = NO_SQUARE;
    enum Place { OUT, MIDDLE, HOME } place = HOME;
    double weight = 0;         // how bad it is; below ENOUGH it isn't worth a word
    static constexpr double ENOUGH = 30;

    std::string cover;         // "the g-file is open, and the rook on g1 stands on it"
    std::string castling;      // MIDDLE, if it still can: "the bishop on f8 is still in the way of castling"
    Square spot = NO_SQUARE;
    Bitboard attackers = 0, guards = 0;  // of the spot, without the king
    Bitboard paper = 0;        // guards that can't take back there: they are pinned
    Bitboard way = 0;          // MIDDLE: the pieces that stand in the way of castling
    Bitboard squares = 0;      // to show on the board

    std::string name() const;  // "Black's exposed king on g8"
};
KingView king_view(const Board& b, Color c);

// "The queen on g4 attacks h7, and only the king protects it". Empty without a spot.
std::string spot_text(const Board& b, const KingView& v);
// What follows from it, for whoever attacks that king, and for whoever has it.
std::string attack_plan(const Board& b, const KingView& v);
std::string defence_plan(const Board& b, const KingView& v);
