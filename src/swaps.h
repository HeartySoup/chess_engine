#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "line_words.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// Which trades are good for you, and why? Everybody knows rules for it: "ahead in
// material, trade", "with less space, trade", "two bishops: keep them". Measured
// on 6,111 trades in 1,682 positions from games between people (tools/swap_check:
// one of each side taken off, and Stockfish says who gained), most are true on
// average, but weak. The side that has it gains by a trade in
//
//   a weak enemy king     31% if the queens go
//   better rooks          31% if rooks go, 38% if the queens go
//   more space            35% if rooks go, 37% if the queens go
//   more pieces out       35% if rooks go, 42 to 43% if others go
//   two bishops           38% if a knight or bishop goes
//   more material         47 to 49%: no rule at all for an engine
//
// So a rule alone is no advice. But the board can be asked: take the two off, and
// look again. If our engine says that it changes 0.08 points or more, Stockfish
// says the same side gains in 97% of 1,073. So that is what is told, and the
// rules only give the reason: those that point the same way. Of the trades that
// change something, what is seen on the board names the right side in 77%.
//
// Used like PlanBuilder: search position() with one line and nodes() nodes, and
// give the lines to answer(), until done().
// ---------------------------------------------------------------------------
struct Swap {
    PieceType own = PAWN, theirs = PAWN;
    Square from = NO_SQUARE, to = NO_SQUARE;  // the pair that is closest to being traded
    int steps = 0;             // moves until one of them attacks the other
    Board after;               // the board without them
    LineScore now, then;       // for the side to move, by the longest look
    double gain = 0;           // points (0 to 1) that the trade brings the side to move
    // Tested: is it because one side has more? COUNTS: with even material the trade
    // would matter far less. DECIDES: after it that side is winning, or nearly so,
    // and with even material it wouldn't be.
    enum Material { NO, COUNTS, DECIDES } material = NO;
};
// One of each kind that can be traded for each other, not yet judged. The side to
// move is the one that asks.
std::vector<Swap> swaps_of(const Board& b);
// The same without what makes the side with more material better: an extra piece is
// gone, a rook for a knight is a knight again. (The pawns that the others have for
// it stay.) That pair is still on it. None if something would hang then.
std::optional<Board> evened(const Board& b, const Swap& s);

// Why it helps, or why it doesn't: what on the board points that way, the most
// important first. Written to "you", as parts of a sentence.
struct SwapReason {
    enum Kind { KING, QUEEN, ROOKS, ROOM, SPACE, MATERIAL, DEVELOPMENT, PAIR, POST, BAD, COLOR, AIMED, PASSER } kind;
    double share = 0;          // points, positive if it speaks for the trade
    std::string text;          // "White has more pieces in play, and a trade takes one of them off"
    Bitboard squares = 0;
};
std::vector<SwapReason> swap_reasons(const Board& b, const Swap& s);  // all, for and against
// In words. `name`: "Keep the queens on"; `text`: why, and what it would come to.
struct SwapWords { std::string name, text; Bitboard squares = 0; std::vector<SwapReason> because; };
SwapWords swap_words(const Board& b, const Swap& s);

class SwapStudent {
public:
    explicit SwapStudent(const Board& start);
    bool done() const { return finished; }
    const Board& position() const { return wanted; }
    int line_count() const { return 1; }
    int nodes() const { return size; }
    void answer(const std::vector<PlanLine>& lines);
    double progress() const { return finished ? 1 : std::min(0.95, double(answers.size()) / 10); }
    // Those that matter: the queens first, then what changes most.
    const std::vector<Swap>& result() const { return found; }

    // What every pair would come to by the first look, those that change nothing too.
    struct Tried { PieceType own, theirs; double gain; };
    const std::vector<Tried>& tried() const { return seen; }

    // What it is worth to White that the queens are on the board (points): both are simply
    // taken off, whether they could be traded now or not. For the kings (king_danger.h).
    const std::optional<double>& queens() const { return onBoard; }

    static constexpr int LOOK = 150000, SURE = 800000;  // nodes
    static constexpr double MATTERS = 0.06;             // points, in both looks
    static constexpr int MEETS = 1;                     // knights and bishops further apart are no trade to think about now (dream.h)
    static constexpr int TACTIC = 150;                  // centipawns: more than that isn't the trade, something is won or lost

private:
    struct Missing {};  // as in Commentator (commentary.h)
    LineScore ask(const Board& at, int nodes);
    void study();
    Board start, wanted;
    int size = 0;
    bool finished = false;
    std::map<std::string, PlanLine> answers;
    std::vector<Swap> found;
    std::vector<Tried> seen;
    std::optional<double> onBoard;
};
