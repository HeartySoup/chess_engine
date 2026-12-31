#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "imbalance.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// "White is a little better" is an answer without a reason. This file gives
// the reason, in three steps:
//
//   1. The imbalances (imbalance.h): what one side has and the other hasn't.
//   2. Are they really what counts here? A worth is only an average over many
//      positions. So each one is taken off the board, and the engine looks
//      again: without the rooks, is White's advantage smaller? Then the rooks
//      are a reason, and else they aren't told as one.
//   3. What does the best line do with them? It uses the own ones, or takes
//      away the other side's. And does the best move even work only because
//      of one? Then it's no longer good once that one is off the board.
//
// How often it's true, in 384 positions from games that were never used for
// anything else, asked of Stockfish (tools/balance_check):
//
//   the side that is said to be better is    94% of 331
//   it's equal, if that is said              91% of 53
//   a reason: less is left without it        90% of 229
//     (king safety 96%, passed pawn 95%, two bishops 90%, better rooks 86%...)
//   the best move only works because of it   9 of 9   (few, so not much is proven)
//   Stockfish does something about the same imbalance: 71% if our best move
//   does, 59% if the next one does, 13% if our line does nothing about it.
//
// Material, development, space and an active king can't be taken off the board
// like that. For them only the average worth speaks.
// Weak pawns are tested by our engine (step 2), but Stockfish wasn't asked
// about them: the 90% says nothing about those.
//
// It takes about a million nodes for a position.
//
// Used like PlanBuilder: search position() with one line and nodes() nodes,
// and give the lines to answer(), until done().
// ---------------------------------------------------------------------------
struct BalanceStory {
    struct Reason {
        Imbalance what;
        std::string use;          // "18. Rd7 brings a rook in." Or empty
        std::vector<Move> moves;  // that do it
        int when = -1;            // 0: the best move does it, 1: the next own one
        std::string because;      // "without the rooks, 18. Rd7 wouldn't be good". Or empty
        bool small = false;       // it weighs little, but nothing weighs more
    };
    std::string verdict;          // one sentence: who is better, and what makes it so
    std::string counted;          // "after 14. Bxf6 gxf6": when the exchange comes first. Or empty
    std::vector<Reason> reasons;  // those in the verdict, the ones that decide it first
    std::vector<Imbalance> idle;  // tried as well: it is there, but nothing changes without it
    bool explained = false;       // what stands on the board accounts for the score
    std::vector<Move> first;      // there's an exchange to finish first: the reasons are for after it
    // Nothing on the board speaks for the better side yet: this is what the best
    // line brings it, and the moves up to where it's there.
    struct Coming { Imbalance what; std::vector<Move> after; };
    std::optional<Coming> coming;
};

// What the imbalance looks like when it's gone: both sides' rooks off the board,
// a knight instead of the bishop... Several if there are several ways, none if
// it can't be done without changing something else.
std::vector<Board> without(const Board& b, const Imbalance& i);
// What one side's next moves in the line do with an imbalance (own or the other side's).
BalanceStory::Reason use_of(const Board& start, const std::vector<Move>& line, const Imbalance& i);

class BalanceStudent {
public:
    // `score`: the engine's, for the side to move.
    BalanceStudent(const Board& start, const std::vector<Move>& line, LineScore score);

    bool done() const { return finished; }
    const Board& position() const { return wanted.at; }
    int line_count() const { return 1; }
    int nodes() const { return wanted.nodes; }
    void answer(const std::vector<PlanLine>& lines);
    double progress() const;  // 0 to 1, roughly
    const BalanceStory& result() const { return found; }

    static constexpr int LOOK = 250000, SURE = 400000;  // nodes
    static constexpr double LEAST = 10;  // centipawns: less isn't worth telling
    // How much has to be gone when the imbalance is (centipawns), to count as a reason.
    static constexpr int DROP = 20, DROP_KING = 30;
    // If nothing weighs that much, a smaller thing is a reason for a small
    // advantage: this much at least, and this share of the score.
    static constexpr int DROP_SMALL = 10;
    static constexpr double SHARE = 0.25;
    // How much worse than the best the move has to be then (points), to say that it only works because of it.
    static constexpr double NEEDS = 0.05;

private:
    struct Question { Board at; int nodes = 0; };
    struct Missing {};  // as in Commentator (commentary.h)
    const PlanLine& ask(const Board& at, int nodes);
    int worth(const Board& at, int nodes);  // for White, in centipawns
    bool is_reason(const Board& b, const Imbalance& i);
    double weighs(const Board& b, const Imbalance& i, int nodes);  // centipawns that are gone with it; -1 if it can't be tried
    void why_it_works(BalanceStory::Reason& r);
    void study();

    Board start;
    std::vector<Move> line;
    LineScore score;
    std::map<std::string, PlanLine> answers;
    Question wanted;
    bool finished = false;
    BalanceStory found;
};
