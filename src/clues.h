#pragma once

#include <map>
#include <string>
#include <vector>

#include "board.h"
#include "move.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// What on the board points to the best move? Many things are there, and it's
// easy to name some that sound right. So here each of them is put to the test:
// the board is changed in one place (a piece taken away, a pawn put a square
// back), and the best move is compared with the same other moves as before. Is
// it still better than those? Then the thing had nothing to do with it. If not,
// it's a reason, and the answer that works now says what it did:
//
//   "Your pawn on e3 protects the knight on d4. Without it, 21... Bxd4 would be
//    strong."
//
// (Only compared with the moves from before: without a knight there may be
// something new to take, but that says nothing about the best move.)
//
// Tried and dropped: "joins in with the next move" (right in 5 of 10), "guards
// the square of the next step" (0 of 3), and "their piece is too far away": right
// in 22 of 23, but it only says that a piece could take if it could take. And
// "the other move would be better if that piece weren't there to answer it": 9 of
// 11 at first, but only 12 of 17 in other games. "You take it a little later": 1
// of 3 there. And things that only cost the best move much of its lead, while it
// stays the best: 7 of 7 at first, then 16 of 22.
//
// What is left was right in 115 of 123 (data/human_games6, 0-559) and in 89 of 92
// (human_games7, 0-309), all from games that weren't used to find the limits.
//
// Used like PlanBuilder: search position() with one line and nodes() nodes,
// and give the lines to answer(), until done(). How often it's right is measured
// by tools/clue_check.
// ---------------------------------------------------------------------------
struct Clue {
    enum How {
        GUARDS,   // yours: protects what they would take
        COVERS,   // yours: keeps a piece out of a square
        SHUTS,    // yours: stands in the way of a line of theirs
        BLOCKS,   // theirs: stands in the way of their own piece
        PAST,     // their pawn has gone too far to attack the square
        TARGET,   // theirs: it's what the move is aimed at
        KING,     // their king: one square further it wouldn't work
        NONE
    } how = NONE;
    Square at = NO_SQUARE;   // what it's about
    Square about = NO_SQUARE; // what it protects, or covers, or whose way it's in
    Board changed;           // the board without it
    Move best, rival, answer; // on the changed board: the rival is better, as the best move is met by `answer`
    Square instead = NO_SQUARE; // PAST, KING: where it stands on the changed board
    std::vector<Move> replies; // from `answer` on, until it can be seen what the thing does: one move, or three
    double lead = 0;         // of the best move over the others there (points); on the real board it's above 0
    double sure = 0;         // ... the same after a longer look
    std::string text;
    Bitboard squares = 0;
};

// The board with one thing changed: a piece taken away, a pawn of theirs put a
// square back, their king a square aside. Only boards that are possible, and on
// which `best` can still be played.
struct Change { Square at, to; Board b; };  // (to: where it stands instead)
std::vector<Change> board_changes(const Board& b, Move best);

class ClueFinder {
public:
    // `best`: the best moves, the best one first, five or so. It's compared with
    // the first two that are clearly worse: about as good needs no reason.
    ClueFinder(const Board& start, const std::vector<Move>& best);

    bool done() const { return finished; }
    const Board& position() const { return wanted.at; }
    int line_count() const { return 1; }
    int nodes() const { return wanted.nodes; }
    void answer(const std::vector<PlanLine>& lines);
    double progress() const { return finished ? 1 : reached; }
    const std::vector<Clue>& result() const { return found; }  // the clearest first
    double lead() const { return real; }

    static constexpr int GLANCE = 40000, LOOK = 600000, CONFIRM = 3000000;  // nodes
    static constexpr double AHEAD = 0.03;    // points: the best move has to be this much better, or there's nothing to explain
    // ... and this much worse on the changed board, in both looks. (Stockfish
    // agreed with 86 of 109 without a limit, with 76 of 88 above 0.06, and with 66
    // of 73 above 0.08. A target and the king need the higher one.)
    static constexpr double TURNS = 0.06, CLEAR = 0.08;
    static constexpr double FAILS = 0.04;    // what their answer costs them on the real board
    static constexpr int RIVALS = 2;

private:
    struct Question { Board at; int nodes = 0; };
    struct Missing {};  // as in Commentator (commentary.h)
    const PlanLine& ask(const Board& b, int nodes);
    double value(const Board& b, Move m, int nodes);  // points for the side to move, after m
    void choose();
    double lead_on(const Board& b, int nodes, Move* rival = nullptr);
    void find();

    Board start;
    std::vector<Move> given, moves;
    std::map<std::string, PlanLine> answers;
    Question wanted;
    bool finished = false;
    double real = 0, reached = 0;
    std::vector<Clue> found;
};
