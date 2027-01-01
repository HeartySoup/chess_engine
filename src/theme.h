#pragma once

#include <optional>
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

// The same question with two sets of games that don't know of each other: the plan
// builder's (several good moves, twelve plies) and the long ones of whole_plan.h (the best
// move, 24 plies). `line` is the one that is told: if it does nothing for a target, that's
// no plan. It needn't get there in the same way as the games, though: with other moves it
// was right just as often (82% of 22, against 81% of 195).
//
// The best of them, if it's sure enough, with the roles that the pieces have in the line.
// If there's none, the first choice of one set alone is still good.
//
// Measured against Stockfish's own games: is it after the same target in at least half of
// them? Each of the 648 positions with weights that were fitted without it. One set alone
// told a target in 341, and was right in 84%; with this one first it's 410, and 85%. So
// it's more plans, not surer ones. Of those that were added 81% of 69 are right from 0.7
// on, and only 54% of 35 below that.
//
// Where nothing is told at all (29% of 870 positions, 33% before), there mostly is no single
// plan: Stockfish's own four games share a target that the line goes for in 9% of those, and
// in 38% of the others.
//
// What didn't help, though it sounds like it should: that two targets share a piece (the
// weak square, and the knight that could go there), or that one fits an advantage you have.
// Such clues add nothing once it's known how often the games go for it.
//
// A pawn break only counts if it's the move to play now, and comes in every long game: 75%
// of 16. Later ones came in half of Stockfish's games in only 50% of 16.
std::optional<Theme> shared_theme(const Board& start, Color side, const std::vector<std::vector<Move>>& games, const std::vector<std::vector<Move>>& longer, const std::vector<Move>& line);
constexpr double SHARED_CLEAR = 0.7;
// Does the line go for it, more than by chance?
bool goes_for(const Theme& t, const Board& start, const std::vector<Move>& line);
// The roles that the pieces have in this line, instead of those in the games.
Theme as_in(const Theme& t, const Board& start, const std::vector<Move>& line);

// In which of these games does the side go for which target? The most frequent first.
struct Counted {
    Theme theme;
    std::vector<bool> in;  // for each game
    int count = 0;
};
std::vector<Counted> count_themes(const Board& start, Color side, const std::vector<std::vector<Move>>& games);

// Once the pieces are out, what then? One target alone is a guess: even one that came in
// 80% of the engine's games was right in only 13 of 21 positions. That's how the opening
// is: what comes next depends on what the other side does. But two to choose from can be
// told. In at least half of Stockfish's games there is one or the other in 50 of 63 such
// positions (29 of the 38 that nothing was chosen on); two others from the same board were
// there in 13 of 26. It's told in every sixth position where development is the plan.
//
// Letting the engine play on from where the pieces are out didn't help: once it's known
// what the games from now on go for, those games said nothing more (121 positions).
//
// Each of the two comes in at least a fifth of the games (there are 9 or 14), and in 70% of
// them there is one or the other. Not "gain space" and not "a better place for that piece": the first was right
// least often, and the second only means bringing it out.
struct TwoThemes {
    Theme first, second;
    int together = 0, games = 0;  // so many of the games go for one of them
};
constexpr int ENOUGH_GAMES = 9;
std::optional<TwoThemes> two_themes(const Board& start, Color side, const std::vector<std::vector<Move>>& games);

// How much one line serves the theme: all of its moves that do, each counted
// up to 1 (`served`), and the same with early moves counting for more
// (`early`), against what chance would give.
struct Service {
    double served = 0, early = 0, chance = 0, spread = 0;
    bool goes_for = false;  // enough to say that the side is after it
};
Service service(const Theme& t, const Board& start, const std::vector<Move>& line);
