#pragma once

// Every number the evaluation is built from, in one struct.
//
// Gathering them in one place lets a tuner (tools/tune.cpp) adjust all of
// them together and write the result back out as eval_values.h, which is
// where the engine's actual numbers live. Every number is a Score, a
// middlegame/endgame pair (see score.h).

#include <format>
#include <string>

#include "score.h"
#include "types.h"

// How many steps of "how heavy is the attack on this king" the evaluation
// tells apart (see king_danger_step in evaluate.cpp).
inline constexpr int KING_DANGER_STEPS = 16;

struct EvalParams {
    // What each piece is worth, by PieceType. The king's is 0: it is always
    // on the board, so it never changes who is ahead.
    Score pieceValue[PIECE_TYPE_NB];

    // Piece-square tables: the bonus for a piece standing on each square, on
    // top of its value. Drawn the way you see the board from White's side:
    // entry 0 is a8, entry 7 is h8, ..., entry 56 is a1, entry 63 is h1.
    // The numbers are for a white piece; a black piece uses the mirrored
    // square (see psqt.cpp).
    Score psq[PIECE_TYPE_NB][SQUARE_NB];

    // The terms in evaluate.cpp (see the comments there for what each means).
    Score bishopPair;
    Score passedPawn[8];  // by the pawn's rank counted from its own side: 1 = not moved yet, 6 = about to promote
    Score doubledPawn;
    Score isolatedPawn;
    Score mobility[PIECE_TYPE_NB];  // per square a piece can go to, knights to queens
    Score rookOpenFile;
    Score rookHalfOpenFile;
    Score shieldNear;                        // per own pawn one step in front of a castled king
    Score shieldFar;                         // the same, two steps in front
    Score kingDanger[KING_DANGER_STEPS];     // for a king under attack, by how heavy the attack is
};

// Calls f(name, score) for every number in p, always in the same order, so a
// tuner can number them and print them. Works on an EvalParams or a const one.
template <class Params, class F>
void for_each_param(Params& p, F&& f) {
    constexpr const char* PIECES[PIECE_TYPE_NB] = { "pawn", "knight", "bishop", "rook", "queen", "king" };
    for (int pt = 0; pt < PIECE_TYPE_NB; ++pt)
        f(std::format("pieceValue[{}]", PIECES[pt]), p.pieceValue[pt]);
    for (int pt = 0; pt < PIECE_TYPE_NB; ++pt)
        for (int i = 0; i < SQUARE_NB; ++i)
            f(std::format("psq[{}][{}{}]", PIECES[pt], char('a' + i % 8), char('8' - i / 8)), p.psq[pt][i]);
    f(std::string("bishopPair"), p.bishopPair);
    for (int r = 0; r < 8; ++r)
        f(std::format("passedPawn[{}]", r), p.passedPawn[r]);
    f(std::string("doubledPawn"), p.doubledPawn);
    f(std::string("isolatedPawn"), p.isolatedPawn);
    for (int pt = 0; pt < PIECE_TYPE_NB; ++pt)
        f(std::format("mobility[{}]", PIECES[pt]), p.mobility[pt]);
    f(std::string("rookOpenFile"), p.rookOpenFile);
    f(std::string("rookHalfOpenFile"), p.rookHalfOpenFile);
    f(std::string("shieldNear"), p.shieldNear);
    f(std::string("shieldFar"), p.shieldFar);
    for (int i = 0; i < KING_DANGER_STEPS; ++i)
        f(std::format("kingDanger[{}]", i), p.kingDanger[i]);
}
