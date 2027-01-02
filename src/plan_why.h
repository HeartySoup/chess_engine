#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "move.h"
#include "plan.h"
#include "plan_story.h"

// ---------------------------------------------------------------------------
// The longer plan, told so that it can be understood: what to do, what on the
// board asks for it, and what it changes. "Play the pawn break d5" alone
// answers none of the last two.
//
// Which plan it is was found elsewhere (theme.h, plan.h). Here it's only
// explained, and only with what can be seen or counted on the board: no pawn
// can protect the pawn on c4, two pieces attack it, d7 isn't covered. For a
// pawn break the move is played on the board, and both things the other side
// can do about it are looked at: to take, or to leave it.
// ---------------------------------------------------------------------------
struct PlanWhy {
    std::string goal;   // "Push your pawn to d5, against White's pawn on c4."
    std::string how;    // "First **12... Ba6**, then **13... d5**." Or nothing
    std::string why;    // "The pawn on c4 is doubled, and no other pawn can protect it."
    std::string gain;   // "If White takes on d5, ... If not, ..."
    Bitboard whySquares = 0, gainSquares = 0;  // to show on the board
    std::vector<Move> steps;                   // those of `how`
    // How it comes about (build_up.h): what the moves on the way are good for,
    // and why it isn't played at once.
    std::string build, wait;
    Bitboard buildSquares = 0, waitSquares = 0;
    std::vector<Move> buildMoves;
    // What `gain` says will be won, for break_check: after these moves from the
    // start (a null move: the other side does nothing about it).
    std::vector<std::vector<Move>> wins;
    // For an attack on the king: what it says is threatened in the end, in the
    // same way, and whether that is mate (in how many moves), or else a piece.
    std::vector<Move> threat;
    int threatMate = 0;
};
// Empty if it's no plan to tell after all.
// `line`: the one that is told, as only its moves should be named.
PlanWhy why_plan(const GamePlan& plan, const PlanStory& story, const std::vector<Move>& line);

// The attack on their king, as the line carries it out. Empty if fewer than two
// of its moves have to do with the king.
PlanWhy why_king(const Board& b, const std::vector<Move>& line);

// A pawn of ours has asked their `pawn` a question, and it goes past instead of taking.
// `after` is the board with them to move. Nothing if it can't go past.
// (35 good pushes, Stockfish's games: where going past loses the pawn, nobody did it in 40
// games. Elsewhere it's common, and the best answer in 6 of 35. What to do then isn't told,
// since nothing held: the next pawn push against it came in 3 of 9 games, and a piece used
// a square that the pawn no longer guards in 1 of 13.)
struct GoesPast {
    Move past;
    bool loses = false;  // ... that pawn
};
std::optional<GoesPast> goes_past(const Board& after, Square pawn);

// Does own move `i` of the line only save the piece that moves, which their last move attacked?
// (Or gets out of a check.) Then where it goes says little about a plan: it had to go
// somewhere. Of 391 targets told as the longer plan, 11 had nothing but such moves to show
// for it, and Stockfish's games went for those in 73%, for the others in 89%.
bool only_saves(const Board& start, const std::vector<Move>& line, std::size_t i);

// "the knight on f3 and the pawns on c4 and e4"
std::string whats_on(const Board& b, Bitboard pieces);
// "your knight on f3 and pawns on c4 and e4", made from that
std::string yours(std::string list);
// "only the queen on d3 protects it", "nothing protects it"
std::string who_protects(const Board& b, Square s);
std::string number_text(int n);  // "three"
