#pragma once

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
    // What `gain` says will be won, for break_check: after these moves from the
    // start (a null move: the other side does nothing about it).
    std::vector<std::vector<Move>> wins;
};
// Empty if it's no plan to tell after all.
// `line`: the one that is told, as only its moves should be named.
PlanWhy why_plan(const GamePlan& plan, const PlanStory& story, const std::vector<Move>& line);

// "the knight on f3 and the pawns on c4 and e4"
std::string whats_on(const Board& b, Bitboard pieces);
// "only the queen on d3 protects it", "nothing protects it"
std::string who_protects(const Board& b, Square s);
std::string number_text(int n);  // "three"
