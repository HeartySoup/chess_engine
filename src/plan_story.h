#pragma once

#include <string>
#include <vector>

#include "balance_story.h"
#include "board.h"
#include "board_study.h"
#include "commentary.h"
#include "label_links.h"
#include "move.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// The plan as it's told: short, and with one main thing.
//
// A puzzle (one move stands out) is explained like the solution of a puzzle:
// what is there to notice, the move and why it works, and why the most
// tempting other moves fail.
//
// Any other position is explained by its target (theme.h): what to use, why
// it's there, what each piece does for it, and how the best move starts it.
//
// Everything here was found and measured elsewhere; this file only chooses.
// ---------------------------------------------------------------------------
struct PlanStory {
    enum Kind { OVER, PUZZLE, POSITIONAL } kind = OVER;  // (PUZZLE also if other moves win as well)
    // One thing to say, and what to show on the board with it.
    // A positional plan can be about a target (theme.h), an idea (plan.h), a
    // threat to deal with first, an exchange to finish first, or nothing sure.
    enum About { NOTHING, TARGET, IDEA, THREAT, EXCHANGE } about = NOTHING;
    struct Part {
        std::string tag;   // "Knight c3"; or empty
        std::string text;
        Bitboard squares = 0;
        std::vector<Move> moves;
    };
    struct Section {
        std::string heading;
        std::vector<Part> parts;
    };
    // What stands on the board that leads to the plan (board_labels.h): three at
    // most, the most important first. And what is easily missed about them, in
    // one sentence.
    std::vector<BoardLabel> labels;
    std::vector<LabelLink> links;  // one for each of them: what the plan does about it (label_links.h)
    Part hidden;
    std::string meaning;   // of the title's idea: what it is, when it works, when it fails. Or empty
    std::string score;     // "White is a little better", and why, once that is known
    // What makes one side better (balance_story.h), and what the plan does with
    // it: three at most. In a puzzle there are none, the score says it.
    std::string counted;   // "after 14. Bxf6 gxf6": when the score's reasons are for later. Or empty
    struct Asset {
        Imbalance::Kind kind = Imbalance::MATERIAL;
        std::string name;   // "White's better rooks"
        std::string text;   // what the plan does with it, or else what can be seen of it
        bool answer = false;  // `text` is the plan's
        bool good = false;  // for the side that the plan is for
        std::string seen, advice;  // for whoever points at it
        Bitboard squares = 0;
        std::vector<Move> moves;
    };
    std::vector<Asset> assets;
    std::string title;     // "Find 13. Bg6+" / "Use the weak square d5"
    Part because;          // one sentence under the title: why
    std::vector<Section> sections;  // four at most
    bool waiting = false;  // more will come with the commentary
};

// `why`: the commentary (commentary.h) for the same position, or nothing
// while it's still being worked out.
// `study`: what was tried out on the board (board_study.h), or nothing.
// `balance`: why the score is what it is (balance_story.h), or nothing.
PlanStory tell_plan(const GamePlan& plan, const Commentary* why, const BoardStudy* study = nullptr, const BalanceStory* balance = nullptr);

// Leaves out what matters least of all that is there: for when it doesn't fit.
// False if everything left is needed.
bool shorten(PlanStory& story);

// What the plan does about any label of its position, chosen for the story or not.
LabelLink plan_link(const GamePlan& plan, const BoardLabel& label);
// "Pinned", and "knight on f6"; or "Weak pawn", and "d5": the label and what it's about.
std::string label_piece(const Board& b, const BoardLabel& l);
// Those that are shown before there's a plan: what matters most, `most` of them.
std::vector<BoardLabel> main_labels(const std::vector<BoardLabel>& all, std::size_t most);
