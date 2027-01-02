#pragma once

// Search: looking ahead through the moves to find the best one.
//
// The engine imagines every move, every reply, every reply to that, and so
// on to some depth, scores the positions at the end with evaluate(), and
// works back to the move that leads to the best position it can force.

#include <atomic>
#include <cstdint>
#include <functional>
#include <vector>

#include "board.h"
#include "evaluate.h"
#include "move.h"
#include "tt.h"

// Scores are in centipawns from the side to move's view, like evaluate().
// Checkmate is scored far outside any normal evaluation:
//   being checkmated right now          -> -MATE_SCORE
//   giving checkmate in n plies         ->  MATE_SCORE - n
// So a quicker mate scores higher than a slower one, and the engine goes for
// the quickest mate (and puts off being mated as long as it can).
// (A ply is one move by one side: 1. e4 e5 is two plies.)
inline constexpr int INFINITE_SCORE = 32000;
inline constexpr int MATE_SCORE = 31000;
inline constexpr int MAX_PLY = 128;  // the deepest search can ever go
inline constexpr int MATE_BOUND = MATE_SCORE - MAX_PLY;  // any score beyond this is a mate

inline bool is_mate_score(int score) { return score >= MATE_BOUND || score <= -MATE_BOUND; }

// For a mate score: in how many moves (not plies) the side to move mates.
// Positive: we give mate in that many moves. Negative: we get mated.
inline int mate_in_moves(int score) {
    return score > 0 ? (MATE_SCORE - score + 1) / 2 : -(MATE_SCORE + score) / 2;
}

// When to stop searching. Anything left at 0 means "no limit of this kind".
struct SearchLimits {
    int depth = MAX_PLY - 1;      // stop after finishing this many plies
    std::int64_t moveTime = 0;    // use exactly this long, in milliseconds
    std::int64_t time[2] = {};    // time left on each side's clock (ms), by Color
    std::int64_t inc[2] = {};     // increment per move for each side (ms)
    int movesToGo = 0;            // moves until the next time control
    std::uint64_t nodes = 0;      // stop after visiting this many positions
    bool infinite = false;        // search until told to stop
};

// The techniques that make the search faster by skipping work. All are on
// normally; each can be switched off (setoption) to see what it does.
//
// The first three never change the answer, only how quickly it's found.
// The others are "selective": they search moves that look bad less deeply, or
// not at all, betting that they really are bad. With those off, the search
// gives exactly the same scores as plain minimax (the tests check this).
struct SearchOptions {
    bool history = true;     // order quiet moves by how often they caused cutoffs before
    bool continuationHistory = false; // ...and by how they did as answers to the moves just played
                                      // (off: tested three times, last +3 Elo, -12 to +19, over 1200 games)
    bool pvs = true;         // principal variation search: prove other moves worse cheaply
    bool aspiration = true;  // start each depth with a narrow window around the last score
    bool nullMove = true;    // null-move pruning: skip positions that are good even after passing
    bool lmr = true;         // late move reductions: search moves late in the order less deeply
    bool reverseFutility = true;  // give up on positions far above beta when little depth is left
    bool futility = true;         // skip quiet moves that can't bring a position far below alpha back
                                  // (with the hand-written evaluation it made no clear difference, +5 +- 11 Elo
                                  // over 2000 games; with the network it's worth about +37)
    bool lateMovePruning = true;  // with little depth left, skip quiet moves late in the order
    bool see = true;              // skip captures that lose material, judged by static exchange evaluation
    bool iir = true;              // internal iterative reduction: less depth where the table knows no move
    bool keepMemory = true;       // remember which moves did well from one search to the next (search_memory.h)
    bool captureHistory = true;   // order captures also by how often they caused cutoffs before
    bool quiescenceTable = true;  // use the transposition table in the quiescence search too
    bool correction = true;       // correct the evaluation by how far off it was in similar positions
    bool singular = true;         // singular extensions: look deeper if one move is much better than all others
    bool betterReductions = true; // late move reductions also go by the moves' history, and take in captures
    bool quietPruning = true;     // with little depth left, skip quiet moves that lose material or have a bad history
    bool network = true;     // judge positions with the neural network (network.h), if there is one
    int networkScale = 150;  // the network's scores times this, in percent. By itself it counts an extra queen as
                             // about +500 where the hand-written evaluation says +1000, and the search's margins
                             // (how far behind is hopeless?) were set for that one. Tested: 150 beats 100, 200 is no better.
    EvalOptions eval;        // which evaluation terms are on, without the network (see evaluate.h)
    int multiPv = 1;         // how many of the best moves to report, each with its score and line
    int threads = 1;         // how many threads search together (see search() in search.cpp)
};

inline constexpr int MAX_THREADS = 64;

// What happened during a search, for people curious about how it went.
struct SearchStats {
    std::uint64_t ttCutoffs = 0;        // positions the transposition table answered, so they weren't searched again
    std::uint64_t cutoffs = 0;          // positions where a move reached beta, so the rest were skipped
    std::uint64_t firstMoveCutoffs = 0; // ...where it was the very first move tried (good move ordering)
    std::uint64_t nullMoveCutoffs = 0;  // positions skipped by null-move pruning
    std::uint64_t reducedMoves = 0;     // moves searched less deeply by late move reductions
    std::uint64_t reSearches = 0;       // ...that then looked good, so were searched again in full
    std::uint64_t aspirationFails = 0;  // depths redone because the score fell outside the window
    std::uint64_t reverseFutilityCutoffs = 0;  // positions given up on because they were far above beta
    std::uint64_t futilityPruned = 0;   // quiet moves skipped by futility pruning
    std::uint64_t lateMovesPruned = 0;  // quiet moves skipped by late move pruning
    std::uint64_t seePruned = 0;        // captures skipped because they lose material
    std::uint64_t iirReductions = 0;    // positions searched one ply less, as the table knew no move
    std::uint64_t singularExtensions = 0;  // moves searched deeper because nothing else came close
    std::uint64_t quietsPruned = 0;     // quiet moves skipped for losing material or for their history
};

// One move the engine considers, with what it's worth and how the game would
// go on.
struct SearchLine {
    int score;               // side to move's view, centipawns or a mate score
    std::vector<Move> pv;    // the "principal variation": the line the engine
                             // expects, best move first
};

// What the search found after finishing one depth.
// Scores are reported on the scale of the hand-written evaluation, whatever the
// search uses inside. With the network the same position gets a score about 15%
// larger (1200 positions: 75 against 66 where Stockfish sees about a pawn, 202
// against 168 for 2 to 4 pawns, 564 against 492 for 6 to 10). Everything that
// reads scores, like the review and the plans, was set for the old scale.
int shown_score(int score, const SearchOptions& options);

struct SearchReport {
    int depth;               // how many plies were searched in full
    int selDepth;            // the deepest ply reached (captures and checks go further)
    int score;               // the best line's score and moves, see SearchLine
    std::uint64_t nodes;     // positions visited so far
    std::int64_t timeMs;     // time used so far
    std::vector<Move> pv;
    int hashfull;            // how full the transposition table is, in thousandths
    SearchStats stats;       // counts so far, see above
    std::vector<SearchLine> others;  // the next best lines, better ones first (only if multiPv > 1)
};

// Searches the position and returns the best move found (the null move if
// there are no legal moves).
//   board        a copy: the search plays its moves on its own board. Its
//                move history is the game so far, which repetition needs.
//   limits       when to stop
//   options      which techniques to use (normally all of them)
//   tt           the transposition table. It's kept between searches, so
//                what one search learns helps the next.
//   stop         another thread can set this to true to end the search early
//                (with options.threads > 1, the search starts helper threads of
//                its own, and they're done before it returns)
//   onIteration  called after each completed depth, to report progress
Move search(Board board, const SearchLimits& limits, const SearchOptions& options,
            TranspositionTable& tt, const std::atomic<bool>& stop,
            const std::function<void(const SearchReport&)>& onIteration);

// Static exchange evaluation (SEE): if both sides keep capturing on the
// square this move goes to, cheapest piece first, and each may stop whenever
// going on would cost it, does the side making the move come out at least
// `threshold` centipawns ahead? It only looks at that one square, so it's a
// quick guess, not a search. Castling and promotions count as winning 0.
//   Pawn takes a knight defended by a pawn:     wins 300 - 100 = 200
//   Queen takes a pawn defended by a pawn:      loses 900 - 100 = 800
bool see_at_least(const Board& board, Move m, int threshold);

// The line the table remembers from this position: its best move, then the
// best move stored for the position after that, and so on. Stops where the
// table has no move, or the move isn't legal (two positions sharing a slot),
// or the line repeats, or after maxLength moves.
std::vector<Move> line_from_tt(Board board, const TranspositionTable& tt, int maxLength);
