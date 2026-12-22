#pragma once

#include <vector>

#include "board.h"
#include "causes.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// Reasons: why an idea of the game plan (plan.h) fits this position. "Because
// your knight on f3 can reach an outpost in one move."
//
// That a pattern is on the board together with an idea doesn't make it the
// reason. So only causes (causes.h) are used that passed this test, for this
// very idea: in real positions with both, the board was changed a little so
// that the cause was gone, and strong play then dropped the idea clearly more
// often than after a like change that left the cause there. All of them passed
// it twice: in the big study (tools/cause_test.cpp and cause_report.py), and
// again on 6,000 positions that the study hadn't seen, or 14,000 for those
// that come up rarely (tools/card_check.py).
// There, the idea stayed 43% of the time with the cause and 14% without it.
// ---------------------------------------------------------------------------

// Which squares a cause has to be on, to be a reason: those of the idea's own
// pieces, or of its pawns, ... (see idea_where), or anywhere on the board.
enum About : int { OURS = 1, OUR_PAWNS = 2, THEIRS = 4, EMPTY = 8, ANYWHERE = 16 };

struct ReasonRule {
    IdeaKind idea;
    int about;          // one or more of About
    const char* cause;  // its key
    int group;          // a card tells only one reason of each group: they say much the same
    const char* text;   // {at}: the square it's on, {file}: the file
};
const std::vector<ReasonRule>& reason_rules();  // the ones to tell first come first

// The reasons for an idea of the side to move in `start`, at most `most`.
// Empty if none of the proven ones is there.
std::vector<Reason> find_reasons(const Board& start, const Idea& idea, int most = 2);

// The same before it's put into words: for each group of the table that says
// something about this idea, the first rule that holds, and where. NO_SQUARE
// for a cause that isn't about one place.
struct Match {
    const ReasonRule* rule;
    const Cause* cause;
    Square at;
};
std::vector<Match> match_rules(const Board& start, const Idea& idea);

// Where an idea happens, on the board at the start: the pieces of `side` that
// carry it out, and the enemy pieces and empty squares it aims at or goes to.
Bitboard idea_where(const Board& start, Color side, const Idea& idea);
