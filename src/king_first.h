#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// A knight up, and the king stands in the open. What now? Not "attack something": first the
// king walks to where pawns cover it, and then the extra material wins by itself. Engines
// see no attack there, so they say nothing about the king, and a player wonders why the best
// move is a step with it.
//
// Measured on 90 positions of games never used before, all with 2 pawns' worth or more ahead
// and three or more pieces left against the king. With two or three files without a pawn in
// front of the king, Stockfish moved it (or castled) within its next eight moves in most of
// its games in 39 of 45 positions. With a pawn on each of them: in 12 of 45.
//
// Where this plan is told (23 positions, 9 of them fresh), the king moves in most of the games
// in all 23, and stands better covered afterwards in 20.
// ---------------------------------------------------------------------------
struct KingFirst {
    std::string goal;  // "Get your king to safety first, and win with the extra knight afterwards. ..."
    std::string why;   // "It's on d1 now, with no pawn in front of it on ..."
    std::string then;  // "Once it's safe, the other pieces join in: **19. Nf3** and **20. Rac1**."
    std::vector<Move> moves;  // up to the last step of the king
    Bitboard squares = 0;     // the king, and the pawns it goes to
};
// Nothing if the line doesn't do it, or the king has enough cover.
std::optional<KingFirst> king_first(const Board& start, const std::vector<Move>& line);

// The files next to and under the king without a pawn of its own in the two squares in
// front of it, as file numbers.
std::vector<int> bare_files(const Board& b, Color side);

// A knight or bishop more, and everything else equal (pawns within one): then look for
// trades. Engines don't show that, since to them it's won either way. People do. In 36019
// games of players rated 1400 to 2100 (Lichess, January 2013), the side with the extra piece
// scored this much, by the pieces that the other side had left:
//
//   6 pieces 64%   5: 68%   4: 70%   3: 73%   2: 75%   1: 76%        (each +-1 to 2)
//
// And from the same start, if it was still a piece more six moves later:
//
//   three or four pieces left   none traded 70.5%   one 78.4%   two 82.3%
//   with queens on the board    the queens stay 70.2%   they're traded 78.5%
//
// (That's what went together, not proof of a cause. With only one or two pieces left it's
// 77.9% against 80.5%, so there nothing is said. And "but don't trade pawns" didn't show:
// 71.1% if no pawn goes, 74.0% if two or more do.)
struct Trades {
    std::string text;         // "Look for trades. You're a knight up, and Black has two rooks and a bishop left: ..."
    std::string shortly;      // "Then look for trades: the fewer pieces Black has left, the more your extra knight counts."
    std::vector<Move> moves;  // of the line, up to the first trade in it
};
std::optional<Trades> look_for_trades(const Board& start, const std::vector<Move>& line);
