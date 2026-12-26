#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// Explains a position the way a strong player would: who is better and why,
// what the best move is for, why the natural other moves are worse, what the
// other side wants, and what each move of the line does.
//
// The board alone can't tell why a move is best: every move attacks something
// and opens something (move_facts.h). So the reasons are tried out with the
// engine, by changing one thing at a time:
//
//   pass         What would happen if the side did nothing? What the other side
//                does then is what it wants, and what it gains by it says how
//                urgent things are.
//   pass after   What would the side do next, if it could move twice? If that
//                wins something, the move threatens it.
//   other moves  Moves that look good at first sight, and moves of the plan
//                itself played too early. The answer that makes them worse is
//                why they are.
//
// Nothing is said about a reason that didn't show in such a try. (The other
// moves' answers were tried against the best move too, to say that it stops
// them. By Stockfish that was right only 66% of the time, so it isn't told.)
//
// Measured by tools/commentary_check with Stockfish, on 300 positions of games
// between people that nothing was tuned on: 91% of all that is claimed is
// right. A move is worse 85%, too early 97%, about as good 90%, loses material
// 91%; it threatens something 89%; the other side wants something 94%; the
// main line wins material 79%.
//
// Used like PlanBuilder: search position() with line_count() lines and
// nodes() nodes, and give the lines to answer(), until done().
// ---------------------------------------------------------------------------
struct Commentary {
    // One thing to say, and what to show on the board with it.
    struct Part {
        enum Kind { BALANCE, FOR_WHITE, FOR_BLACK, POINT, NEXT, THREATENS, URGENT, WANTS, INSTEAD, AS_GOOD, OUTCOME, PLAN } kind;
        std::string text;
        Bitboard squares = 0;
        std::vector<Move> line;  // from `start`; empty: nothing to play through
    };
    struct Step {
        Move move;
        std::string name;  // "9. h3"
        std::string does;  // "takes g4 away from the bishop"; or nothing to say
        bool own = false;  // by the side the explanation is for
    };
    Board start;
    Move best;
    std::string bestText;         // "9. h3"
    std::vector<Part> position;   // who has what
    double passCost = 0;         // what doing nothing would cost, in points
    std::vector<Part> reasons;    // what the best move is for
    std::vector<Part> instead;    // why not another move
    std::string about;            // the same for the move that was asked about, if there is something to say
    std::vector<Step> steps;      // the line, move by move
    std::vector<Part> outcome;    // what has changed by its end
    std::vector<Part> plans;      // what each side is after, whatever is played first
};

// The most important of it in a few sentences, for the review card: with
// `compare` starting with what is wrong with the move that was asked about.
// `instead`: the best move is another one than was played.
std::string short_reasons(const Commentary& c, bool instead, bool compare);

// What the tools check with another engine: each claim, in numbers.
struct Claim {
    enum Kind { WORSE, THREAT, WISH, TOO_EARLY, EQUAL, LOSES, WINS, COUNT } kind;
    std::vector<Move> moves;  // from the start (a null move is a pass)
    std::vector<Move> other;  // ... compared with these
    Move answer;              // the move it's about
};

class Commentator {
public:
    // `line`: the best move and how the game would go on (GamePlan::line).
    // `asked`: a move to compare with it in any case, such as the one played.
    Commentator(const Board& start, const std::vector<Move>& line, Move asked = Move());

    bool done() const { return finished; }
    const Board& position() const { return wanted.at; }
    int line_count() const { return wanted.lines; }
    int nodes() const { return wanted.nodes; }
    void answer(const std::vector<PlanLine>& lines);
    double progress() const;  // 0 to 1, roughly
    const Commentary& result() const { return found; }
    const std::vector<Claim>& claims() const { return claimed; }

    static constexpr int WIDE = 1000000, LOOK = 400000, AGAIN = 800000, GLANCE = 3000;  // nodes
    static constexpr std::size_t SOON = 7;  // half-moves
    // In points (0 to 1), as everywhere: 0.1 is about 0.9 pawns in an even game.
    static constexpr double WORSE = 0.04, EARLY = 0.055, AS_GOOD = 0.015, HARDLY = 0.02, REAL_THREAT = 0.08, MUST_ACT = 0.1;

private:
    struct Question { Board at; int lines = 1, nodes = 0; };
    // The whole explanation is written as if every answer were there. If one is
    // missing, it stops there and asks; with the answer it starts again from
    // the top, and gets one further.
    struct Missing {};
    const std::vector<PlanLine>& ask(const Board& at, int lines, int nodes);
    void explain();

    void describe_position();
    void describe_reasons();
    void describe_others();
    void describe_line();
    void describe_plans();

    Board start;
    std::vector<Move> line;
    Move asked;
    std::map<std::string, std::vector<PlanLine>> answers;
    Question wanted;
    bool finished = false;
    Commentary found;
    std::vector<Claim> claimed;

    // Worked out on the way, again each time.
    double bestPoints = 0;
    LineScore bestScore;
    struct Other { Move move; double points; LineScore score; std::vector<Move> line, first; bool planned; };  // `line`: from the longer look, `first` from the one before
    std::vector<Other> others;     // that are worse, the most tempting first
    std::vector<Other> asGood;
};
