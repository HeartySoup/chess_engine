#pragma once

#include <map>
#include <string>
#include <vector>

#include "board.h"
#include "board_labels.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// Finds out what the board alone doesn't tell, by trying things out with the
// engine:
//
//   Can it really be taken?   Every piece that is attacked gets taken, and
//       compared with doing nothing instead. Where that goes against what
//       counting attackers and protectors says, there's something to explain:
//       a poisoned pawn, or a protector that is pinned.
//   Is that square really guarded?   A piece goes there, though a protector
//       could take it by counting, if that one is pinned.
//   Can two things be attacked at once?   A move that forks two pieces, or
//       attacks one with another behind it on the same line, is played.
//   Where should it stand?    Each piece is put on other squares that it could
//       get to. If it's worth much more there, it's misplaced now.
//   Why not this?             Ideas that look good at first sight (take
//       something, jump to a weak square, fork two pieces) are played. If one
//       fails, the other side's answer is the reason.
//
// How often it's true, in 1,200 positions from games that were never used for
// anything else, asked of Stockfish (tools/label_check says what counts as true):
//
//   hanging                         95% of 622
//   badly guarded                   86% of 184
//   poisoned                        93% of 42
//   only seems to be guarded        97% of 36
//   misplaced                       84% of 1170
//   fork square                     92% of 39
//   lined up                        10 of 11   (few, so not much is proven)
//   the idea fails                  93% of 1087
//     what is said to be lost, is   89% of 694
//
// It takes 6 million nodes for a position.
//
// Used like PlanBuilder: search position() with line_count() lines and
// nodes() nodes, and give the lines to answer(), until done().
// ---------------------------------------------------------------------------
struct Attempt {
    enum Kind { TAKE, SQUARE, FORK, ATTACK, PLAN, COUNT } kind;
    Move move;
    std::string idea;          // "Take the pawn on b7"
    std::string looks;         // why it's tempting: "Nothing protects it."
    bool works = false;
    std::string why;           // if it doesn't: what goes wrong
    std::vector<Move> line;    // that shows it, from the start
    double worse = 0;          // than the best move, in points
    bool loses = false;        // `why` says what is lost (or else only what the answer does)
};
struct BoardStudy {
    Board start;
    std::vector<BoardLabel> labels;  // the facts and what was tried out, those that matter most first
    std::vector<Attempt> attempts;   // of the side to move: those that fail, with the reason
};

class BoardStudent {
public:
    // `planned`: moves that belong to the plan, but aren't the best one now.
    explicit BoardStudent(const Board& start, const std::vector<Move>& planned = {});

    bool done() const { return finished; }
    const Board& position() const { return wanted.at; }
    int line_count() const { return 1; }
    int nodes() const { return wanted.nodes; }
    void answer(const std::vector<PlanLine>& lines);
    double progress() const;  // 0 to 1, roughly
    const BoardStudy& result() const { return found; }

    static constexpr int QUICK = 60000, SURE = 400000, PLACE = 40000, AGAIN = 250000, LONG = 800000;  // nodes
    // In centipawns, against doing nothing.
    static constexpr int WINS = 80, LOSES = -40;
    // A protected piece that can be won is harder to believe: a third look, and more.
    static constexpr int WINS_ANYWAY = 100;
    // How much more a piece is worth on the better square.
    static constexpr int MISPLACED = 100;
    // In points, against the best move.
    static constexpr double FAILS = 0.08;

    // The moves of the plan that aren't played at once: worth asking why not.
    static std::vector<Move> planned_moves(const GamePlan& plan);

    // For the tools: how each piece did on its better square, in centipawns.
    struct Place { Square from, to; int gain; };
    const std::vector<Place>& places() const { return placed; }

private:
    struct Question { Board at; int nodes = 0; };
    // As in Commentator (commentary.h): study() is written as if every answer
    // were there. If one is missing, it stops and asks.
    struct Missing {};
    const PlanLine& ask(const Board& at, int nodes);
    // What `side` can expect at `at`, in centipawns.
    int worth(const Board& at, Color side, int nodes, std::vector<Move>* line = nullptr);
    void study();
    void try_captures();
    std::string why_no_taking_back(const Board& at, Move takes, std::vector<Move>& line);
    void try_squares();
    void try_shots();
    void try_places();
    void try_ideas();

    Board start;
    std::vector<Move> planned;
    std::map<std::string, PlanLine> answers;
    Question wanted;
    bool finished = false;
    BoardStudy found;
    std::vector<Place> placed;
};
