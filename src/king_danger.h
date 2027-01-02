#pragma once

#include <array>
#include <optional>
#include <string>

#include "board.h"
#include "move.h"
#include "types.h"

// ---------------------------------------------------------------------------
// Whose king is in more danger? Counting the pawns in front of it isn't enough.
// In 1,902 games that ended in mate, the king with fewer pawns in front of it was
// the one that got mated in 54%: hardly better than a guess. What says more:
//
//   several enemy pieces aim at it                 73%
//   a rook aims at the squares next to it          67%
//   squares next to it that only the king guards   66%
//   a bishop does                                  65%
//   safe checks                                    64%
//   holes that an enemy bishop can use             63%
//   an enemy pawn that has come close              62%
//
// So all of it is added up here. The worths were fitted to what Stockfish says
// changes in 6,190 positions if the queens are taken off.
//
// And it is put to the test: our engine takes the queens off, too. If that king
// was in danger, its side is better off then. How often was "Safer king" right, and
// how often clearly wrong (Stockfish, 30 centipawns or more the other way)?
//
//                        right   wrong   the other king was the one that got mated
//   counting pawns        71%     16%     56%   (no better than the engine's score)
//   these signs           77%     13%     63%
//   signs and the test    95%      3%     67%
//
// On 577 positions of other games, that nothing was fitted to: counting pawns 77% and
// 15%, with the test 97% and 2%.
// ---------------------------------------------------------------------------
struct KingDanger {
    enum Sign {
        MIDDLE, BARE,                // not castled and too late for it; files next to it without an own pawn
        MOVED_ONE, MOVED_TWO,        // pawns in front of it that have moved up
        HOLES, HOLES_BISHOP,         // squares there that no pawn can guard; those an enemy bishop can use alone
        STORM_FAR, STORM_NEAR,       // enemy pawns on their 4th and 5th rank
        AIM_BISHOP, AIM_ROOK, AIM_MANY, FILE_AT_IT, JOIN,  // who aims at it, or can with one move
        CHECKS, KING_ONLY, NO_ROOM,  // safe checks; squares only the king guards; hardly a square to go to
        NO_KNIGHT, TOO_FAR, GUARDS, WING,  // who can help: no knight near it, pieces too far off, knights and bishops near it, more enemy pieces there
        COUNT
    };
    std::array<double, COUNT> signs{};
    double sum = 0;                  // in centipawns
    double attack() const;           // the same without the first two, and without who can help: for
                                     // the score those count as lines, and as development
    static constexpr double CLEAR = 10;  // so much more than the other king: that counts
};
KingDanger king_danger(const Board& b, Color c);  // all 0 if the other side has no queen

// Which side has the safer king, if that can be said at all. `queens`: what it is
// worth to White that the queens are on the board, by our engine (points, 0 to 1).
std::optional<Color> safer_king(const Board& b, std::optional<double> queens = {});

// What makes the king of `c` the one in more danger, compared with the other one: the
// one or two things that matter most, as parts of a sentence about it. "three of
// White's pieces aim at it, and only the knight on f8 helps to guard it".
std::string danger_text(const Board& b, Color c, Bitboard* squares = nullptr);

// ---------------------------------------------------------------------------
// A pawn right next to the enemy king: on h6, it takes g7 away from him. Many call
// such a pawn overextended, but it isn't. In games between people it was lost within
// ten moves in only 8% (another pawn that far up: 24%), and Stockfish calls it worth
// half a pawn more than on its first square.
//
// It counts most when there is something to use it: over a whole pawn if a rook's
// file leads to the king, if there are safe checks, or with few pieces left. With
// most pieces still on the board and nobody near, it's hardly worth more than any other.
//
// All that is about a- and h-pawns. Those nearer the middle stand where more pieces can get
// at them. Within six moves of Stockfish's play from 900 positions this many were taken:
//
//   an a- or h-pawn                       9%     (any other pawn: 5%)
//   others, not attacked                 13%
//   others, attacked and protected       27%
//   others, attacked more than protected 66%     so those are no strength: `loose`
// (And on h5 it was worth half a pawn more still: there it can open the file.)
// ---------------------------------------------------------------------------
struct KingClamp {
    Square pawn = NO_SQUARE, takes = NO_SQUARE;  // "h6", "g7"
    bool mate = false;                           // a queen on that square would be mate, if nobody else guarded it
    Bitboard guards = 0;                         // who does, without the king
    bool loose = false;                          // it's attacked more often than protected: see below
};
std::optional<KingClamp> king_clamp(const Board& b, Square pawn);   // empty if this pawn is no such pawn
std::optional<KingClamp> king_clamp_of(const Board& b, Color c);    // the best one that `c` has, without the loose ones
// "it takes g7 away from Black's king, and a queen there would be mate. Only the bishop on h8 guards it"
std::string clamp_text(const Board& b, const KingClamp& k);
// What a move has to do with it: "goes after the bishop on h8, the only piece that keeps a
// queen from giving mate on g7". Empty if nothing.
std::string clamp_move(const Board& before, Move m, Bitboard* squares = nullptr);
