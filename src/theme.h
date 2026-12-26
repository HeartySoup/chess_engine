#pragma once

#include <string>
#include <vector>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// The one thing a positional plan is about: a weak square, the dark squares, a
// knight against a bad bishop. A strong player doesn't list ten ideas; they
// name a target and let all pieces work for it.
//
// First all targets that the board offers are collected: those are facts, and
// each comes with its reason. Which of them is the plan is read off how the
// engine plays: in several lines of play, how many of the side's own moves
// serve the target? Any move serves something by chance (most queen moves
// attack a square near the king), so it's compared with how often the legal
// moves in those positions would have served it. The target that is served
// most above chance is the theme.
//
// Moves that are forced (answers to a check, taking back) don't count: they
// say nothing about what a side is after. Nor does a piece that only passes
// through a square: it has to stay there. And early moves count for more, as
// the plan has to explain the best move.
// ---------------------------------------------------------------------------
struct Theme {
    enum Kind {
        SQUARE,       // a square that no enemy pawn can guard any more
        COLOR,        // many such squares of one color, and the bishop of that color is gone
        GOOD_KNIGHT,  // a knight against a bishop that is stuck behind its own pawns
        BISHOPS,      // the two bishops, which want open lines
        PAWN,         // a weak enemy pawn
        FILE,         // an open or half-open file for the rooks
        KING,         // the enemy king
        PASSED,       // an own passed pawn
        BLOCKADE,     // an enemy passed pawn
        DEVELOP,      // the opening: pieces out, king to safety
        TRADES,       // ahead in material: fewer pieces make it count more
        PIECE,        // a piece of its own that does too little
        BREAK,        // a pawn of its own attacks one of theirs, to open the position
        SPACE,        // pawns move up on one side of the board
        KING_WALK,    // the endgame: the king joins in
        COUNT
    } kind;
    Color side = WHITE;    // whose plan it is
    std::string title;     // "Use the weak square d5"
    std::string because;   // "No black pawn can guard d5 any more."
    Bitboard target = 0;
    // What each piece does for it, in the order it happens.
    struct Role {
        Square from = NO_SQUARE;   // where it stands now
        std::string name;          // "Knight c3"
        std::string text;          // "goes to d5"
        std::vector<Move> moves;
        double lines = 0;          // in what part of the lines
        double when = 0;           // after how many moves
    };
    std::vector<Role> roles;
    Bitboard helpers = 0;          // own pieces that work for it already, where they stand
    double lift = 0;               // how far above chance, in standard deviations
    double sure = 0;               // how likely it's right, from the numbers below: see find_themes
    double often = 0;              // in what part of the lines the side goes for it
    bool now = false;              // the best move itself serves it
};
const char* theme_name(Theme::Kind k);  // "weak square"

// All targets for `side`, the surest first. Each line starts at `start`. How
// sure is measured: how often much stronger play from the same position went
// for the target as well (tools/theme_check).
std::vector<Theme> find_themes(const Board& start, Color side, const std::vector<std::vector<Move>>& lines);
// Is it sure enough to be told as the plan?
constexpr double THEME_CLEAR = 0.6;
bool is_clear(const Theme& t);

// How much one line serves the theme: all of its moves that do, each counted
// up to 1 (`served`), and the same with early moves counting for more
// (`early`), against what chance would give.
struct Service {
    double served = 0, early = 0, chance = 0, spread = 0;
    bool goes_for = false;  // enough to say that the side is after it
};
Service service(const Theme& t, const Board& start, const std::vector<Move>& line);
