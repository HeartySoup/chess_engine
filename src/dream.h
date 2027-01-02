#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "move.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// "If you could put one piece anywhere, where would it be?" Strong players
// find their long plans with questions like that: first the dream, then the
// way to get there. This file asks them for real, without any modesty: every
// piece is put on every square, every pawn further up the board, every pair of
// pieces that could be traded is taken off. Most of that is nonsense. So it has
// to pass three tests:
//
//   1. Is it worth something? The engine looks at the board where the wish has
//      come true, first quickly, and longer at the best ones.
//   2. Can it be done? The side plays for it, and the other side plays the best
//      it can against it. A move for the plan is only made if it costs nothing,
//      and else the best move first.
//   3. Is it still good at the end of that?
//
// Used like PlanBuilder: search position() with one line and nodes() nodes,
// and give the lines to answer(), until done().
// ---------------------------------------------------------------------------
struct Dream {
    enum Kind { PIECE, PAWN, TRADE } kind = PIECE;
    PieceType piece = KNIGHT;
    Square from = NO_SQUARE, to = NO_SQUARE;  // TRADE: the own piece, and theirs
    int before = 0, after = 0;     // the score for the side, as it is and as it would be (centipawns)
    double gain = 0;               // the same in points (0 to 1)
    int steps = 0;                 // moves it takes, if nobody is in the way (TRADE: until one of them attacks the other)
    // Played for, against the best answers (from the start of the search).
    std::vector<Move> line;
    std::vector<Move> moves;       // those of the plan
    bool reached = false;
    double confirmed = 1;          // the gain again, after a longer look (1: not asked)
    double cost = 0;               // points: the start against the end of that line
    // Once it's there: what the side would do next, if it had one more move.
    std::vector<Move> next;
    LineScore nextScore;
    // TRADE: how much more it brings than trades do here in general (points).
    double special = 0;
};
// Is it sure enough to be told? Checked with Stockfish on games between people
// (tools/dream_check): a piece or pawn that gets there, and is worth 0.05 points
// in both looks, really is worth something in 61 of 64, and getting there loses
// nothing in 59. A trade goes the way it's said in 91 of 98.
bool is_sure(const Dream& d);
// Still right in 9 of 10, but it isn't worth much: only told if there's no other plan.
bool is_fair(const Dream& d);

class Dreamer {
public:
    // The side to move does the dreaming, once the forced moves are over: `line`
    // is the best move and how the game goes on.
    Dreamer(const Board& start, const std::vector<Move>& line);

    bool done() const { return finished; }
    const Board& position() const { return wanted.at; }
    int line_count() const { return 1; }
    int nodes() const { return wanted.nodes; }
    void answer(const std::vector<PlanLine>& lines);
    double progress() const;  // 0 to 1, roughly
    // So many moves of the line come first (the rest is about the position after
    // them). -1: it never settles down.
    int first() const { return settled; }
    const Board& calm_board() const { return start; }
    const std::vector<Dream>& result() const { return found; }  // the best first
    const std::vector<Dream>& all() const { return tried; }     // at first sight, for the tools
    std::vector<Dream> wishes_made() const { std::vector<Dream> w; for (const auto& [d, b] : wishes) w.push_back(d); return w; }

    static constexpr int GLANCE = 6000, LOOK = 200000, PLAY = 100000, CONFIRM = 1000000;  // nodes
    static constexpr int LONGER = 4, TRY = 2;       // how many of each kind get a longer look, and are played for
    static constexpr int MOVES = 6;                 // of its own, to get there
    // A trade that changes more than that (centipawns) doesn't do it by itself:
    // some tactic comes with it, and that's no plan.
    static constexpr int TACTIC = 120;
    // (Points. The neural network counts an advantage as less than the evaluation before it
    // did, so these are smaller, too: with 0.05 and 0.04 only half as many wishes were told.)
    static constexpr double WORTH = 0.04, FAIR = 0.03, TRADED = 0.06, TRADE_WANTED = 0.08, SPECIAL = 0.03;
    // Two pieces that need more moves than that until one attacks the other are no
    // trade to think about now. In 3,319 positions of games between people they met
    // within six moves in 33% of the cases (one move), 18% (two), 8% (four or more).
    static constexpr int MEETS = 1;
    static constexpr double STEP = 0.025;           // points that a move for the plan may cost
    static constexpr int FORCED = 12;               // half-moves
    static constexpr double URGENT = 0.09;          // points: if doing nothing costs more, there's something to do first

private:
    struct Question { Board at; int nodes = 0; };
    struct Missing {};  // as in Commentator (commentary.h)
    const PlanLine& ask(const Board& at, int nodes);
    int worth(const Board& at, int nodes);  // for the side, in centipawns
    void settle();
    void make_wishes();
    void dream();
    void play_for(Dream& d);

    Board start;   // where the dreaming starts
    std::vector<Move> line;
    int settled = -1;
    Color us;
    std::map<std::string, PlanLine> answers;
    Question wanted;
    bool finished = false;
    std::vector<Dream> found, tried;
    std::vector<std::pair<Dream, Board>> wishes;  // made once: they don't depend on any answer
};

// What can be seen on the board about a wish: what the piece would do there that
// it doesn't do now, or what is different without the two that are traded.
// `amount` counts it (one pawn attacked, five more squares), and `worth` is what
// that is worth on average, in centipawns: see worth_of in dream_facts.cpp.
// (tools/dream_fit measured it.)
struct DreamFact {
    enum Kind {
        // a piece on another square
        FOREVER, HELD, HITS_PAWNS, HITS_PIECES, AT_KING, ROOM, OPEN_FILE, HALF_FILE, SEVENTH, BLOCKS, GUARDS, FREES, CRAMPS, ENTRY, MIDDLE, WAKES, BEHIND_PASSED,
        // a pawn further up
        LEVER, CHASES, P_CRAMPS, FIXES, RANK, P_FREES, P_PASSED, SUPPORTS, AIR, BARES, MENDS,
        // a trade
        T_ROOM, T_OWN_BAD, T_THEIR_BAD, T_AT_YOU, T_AT_THEM, T_GUARD, T_THEIR_POST, T_OWN_POST, T_THEIR_PAIR, T_OWN_PAIR, T_AHEAD, T_BEHIND, T_QUEENS, T_BLOCKER, T_COLOR,
        COUNT
    } kind;
    double amount = 0;
    std::string text;      // "it attacks the pawn on b6"
    Bitboard squares = 0;
    double worth = 0;
};
std::vector<DreamFact> dream_facts(const Board& b, const Dream& d);
// Those that count, the most important first: what isn't worth anything on
// average is no reason. (For trades also the negative ones: they speak against it.)
std::vector<DreamFact> dream_reasons(const Board& b, const Dream& d);
// The board where it has come true. (The side to move is the other one, but
// after a trade it's the same.)
std::optional<Board> dreamed(const Board& b, const Dream& d);

// The shortest way of a piece over squares where it isn't lost: the squares it
// stops on, without the first. Empty if there is none within `most` moves.
// In how many moves one of the two pieces attacks the other: 0, 1, or 2 for more.
int meet_in(const Board& b, Square a, Square z);
std::vector<Square> way_to(const Board& b, Square from, Square to, int most);
