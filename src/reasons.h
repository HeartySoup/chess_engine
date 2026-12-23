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
// again on up to 22,999 positions that the study hadn't seen (card_check.py).
// There, the idea stayed 42% of the time with the cause and 16% without it.
//
// Many causes say two things: "your king can walk to e5, and from there it
// attacks a pawn". For these it was also tested if the second part matters by
// itself, while the first stays true (card_check.py --parts). If it made no
// difference, the text doesn't claim it.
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

// Most ideas have more than one cause, and usually each adds a bit: with two
// of them on the board an idea stayed 39% of the time, with either one taken
// away 30%, with both 23% (10,165 positions, tools/cause_together.cpp). These
// pairs do more: together they add more than the two by themselves.
// All were found on the study's positions and seen again on 62,973 others.
struct ReasonPair {
    IdeaKind idea;
    const char *first, *second;  // the causes' keys
};
const std::vector<ReasonPair>& reason_pairs();

// The reasons for an idea of the side to move in `start`, at most `most`: a
// pair that counts together first, then the others in the table's order.
// Empty if none of the proven ones is there.
std::vector<Reason> find_reasons(const Board& start, const Idea& idea, int most = 3);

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
