#pragma once

#include <functional>
#include <string>
#include <vector>

#include "bitboard.h"
#include "board.h"

// ---------------------------------------------------------------------------
// Causes: patterns on the board that may be the reason for a plan. "Their
// knight has no pawn or piece protecting it", "a hole that your knight can
// reach in one move", "your king is still in the center".
//
// Every cause is only a question about one position, answered with squares:
// where on the board it's true. It is not a claim that the pattern matters.
// Which causes go with which ideas (plan.h) is measured, with
// tools/cause_study.cpp, on many thousands of positions from real games.
//
// There are several hundred of them. Most are one question asked for each kind
// of piece and for both sides, so they're made in loops: see causes.cpp.
//
// Measured on 40,097 positions, checked on 15,000 others (December 2026), for
// the first 821 causes: 686 go with some idea or event more often than chance.
// But going together isn't being the reason. For that, cause_test takes the
// cause off the board and looks if the idea goes too: 355 causes are a reason
// for something, over 874 links. The links and their verdicts are written by
// tools/cause_report.py. Only a "reason" may be called a "because".
// About 290 more were added for ten ideas that had few reasons or none
// ("active king", "pawn storm"): add_goals in causes.cpp. The ones that end in
// ".any" are only the first part of others, to test the rest by itself.
// ---------------------------------------------------------------------------

// What a cause is about, and so what it has to be compared with: a knight that
// has no good squares with other knights, an open file with other files.
enum class Unit {
    PIECE,   // the pieces, pawns or kings on these squares
    SQUARE,  // the squares themselves
    FILE,    // whole files
    BOARD,   // the whole position: all squares or none
};

// What many causes need to know about a position, worked out once.
struct Scene {
    explicit Scene(const Board& board);

    const Board& b;
    Color us;                     // the side to move: "your" side
    int phase;                    // 24 with all pieces, 0 with only pawns
    Bitboard occupied;
    Bitboard open = 0;            // files without any pawns
    Bitboard from[SQUARE_NB] = {};   // what the piece here attacks
    Bitboard reach[SQUARE_NB] = {};  // where it can go without being lost there
    int room[SQUARE_NB] = {};     // squares it can go to that no pawn guards
    struct Side {
        Bitboard all = 0, pawns = 0, minors = 0, heavy = 0, pieces = 0;  // pieces: without pawns and king
        Square king = NO_SQUARE;
        Bitboard attacks = 0, twice = 0, byPawn = 0;  // squares attacked, by two or more, by pawns
        Bitboard lesser[PIECE_TYPE_NB] = {};          // attacked by something worth less than this kind of piece
        Bitboard zone = 0;                            // the king and the squares around it
        Bitboard holes = 0, unguarded = 0;            // see squares.h: holes, never_guarded
        Bitboard weak = 0, passed = 0, isolated = 0, backward = 0, doubled = 0;
        Bitboard halfOpen = 0;                        // files with only enemy pawns
        Bitboard levers = 0, hit = 0;                 // pawns that can attack an enemy pawn by moving, and the pawns they'd hit
        Bitboard pinnedToKing = 0, pinnedToQueen = 0; // this side's pieces that are pinned
        Bitboard skewered = 0;                        // in front of a piece worth less, on an enemy line
        Bitboard masks = 0;                           // pieces that open a line on the enemy king, queen or rook by moving away
        Bitboard loose = 0, hanging = 0, outnumbered = 0;
        int count[PIECE_TYPE_NB] = {};
        int material = 0;                             // in centipawns
    } side[COLOR_NB];
};

struct Cause {
    std::string key;   // "their.loose.knight"
    std::string text;  // "Their knight has nothing protecting it"
    Unit unit;
    std::function<Bitboard(const Scene&)> find;
};
const std::vector<Cause>& all_causes();
