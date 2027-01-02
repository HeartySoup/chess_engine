#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "imbalance.h"
#include "move.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// "Of course I take back. But with what?" When something has to be done at
// once, that it's done isn't what makes a move good: most of the time several
// moves do it. This file compares them, and says what is different on the board
// afterwards, for good.
//
// Only differences that really go with the better move are given as a reason.
// That was counted on 753 pairs of moves that do the same job, of which one is
// worse by 0.04 to 0.3 points (Stockfish, games between people, tools/ways_check):
//
//                                     the better one has it / the worse one
//   taking back: two pawns on a file        5 / 29
//                a pawn all alone          13 / 52
//                less cover for the king   18 / 36
//                a file open for a rook    10 / 2
//                a pawn in the center      26 / 12
//   a check:     less cover for the king   16 / 34
//                something is pinned       19 / 41
//   a check or a threat: takes something  160 / 28
//                takes one of two bishops  26 / 5
//
// If there's nothing to see at once, both are played on, and the pieces are
// counted. What is found like that was there in Stockfish's lines, too, in 26 of
// 29. (Not told: better rooks, minor pieces or king safety some moves later. They
// came in 11 of 20 only.)
//
// No reason, though it's often said: losing the right to castle (8 / 9), the
// room that the piece has after it (70 / 65).
//
// Used like PlanBuilder: search position() with one line and nodes() nodes,
// and give the lines to answer(), until done().
// ---------------------------------------------------------------------------
struct Way {
    enum Job { TAKE_BACK, CHECK, THREAT } job = TAKE_BACK;
    Move best, other;
    double loss = 0;           // points that the other one is worse
    enum Reason { DOUBLED, ALONE, COVER, FILE, CENTER, PINNED, TAKES, PAIR, LATER };
    std::vector<Reason> reasons;  // the strongest first, two at most
    std::string text;          // "**15. gxf3** takes back as well, but ..."
    // LATER: nothing to see at once, but a few moves on there's something that
    // one of the two has and the other hasn't.
    Imbalance what;
    bool have = false;         // you have it after the best one (or else they have it after the other)
    std::vector<Move> after;   // the moves until it can be seen
    double holds = 0;          // how much it's worth at least (centipawns), whenever it's thought through again
    Bitboard squares = 0;
};

class WayFinder {
public:
    // `line`: the best move first. `threat`: what has to be stopped, if there
    // is something (a move of the other side, as if you had passed).
    WayFinder(const Board& start, const std::vector<Move>& line, Move threat);

    bool done() const { return finished; }
    const Board& position() const { return wanted.at; }
    int line_count() const { return 1; }
    int nodes() const { return wanted.nodes; }
    void answer(const std::vector<PlanLine>& lines);
    const std::optional<Way>& result() const { return found; }

    static constexpr int GLANCE = 40000, LOOK = 2000000;  // nodes
    static constexpr double WORSE = 0.04, MUCH = 0.3;     // points: more is a blunder, and not another way
    static constexpr int CLOSEST = 3;
    static constexpr int SOON = 8, FURTHER = 6, AGAIN = 400000;  // half-moves (and so many more until it is quiet); nodes
    static constexpr double SHOWS = 60;                   // centipawns of material
    static constexpr double CLEAR = 0.05;                 // points: for a reason that only shows later

private:
    struct Question { Board at; int nodes = 0; };
    struct Missing {};  // as in Commentator (commentary.h)
    double after(Move m, int nodes);  // points for the side
    const PlanLine& ask(const Board& b, int nodes);
    std::vector<Move> goes_on(Move m, int again);  // until it's quiet; empty if it never is
    bool look_later(Way& way);
    void compare();

    Board start;
    std::vector<Move> line;
    Move threat;
    std::map<std::string, PlanLine> answers;
    Question wanted;
    bool finished = false;
    std::optional<Way> found;
};

// What is different after the two, as far as it's a reason. (For the tools.)
std::vector<std::pair<Way::Reason, std::string>> differences(const Board& start, Way::Job job, Move best, Move other, Bitboard* squares = nullptr);
