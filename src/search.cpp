#include "search.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <memory>
#include <thread>

#include "evaluate.h"
#include "movegen.h"
#include "network.h"
#include "search_memory.h"

namespace {

using Clock = std::chrono::steady_clock;

// A line of moves: used to collect the principal variation as the search
// returns from each position.
struct PvLine {
    Move moves[MAX_PLY];
    int length = 0;

    std::vector<Move> to_vector() const { return { moves, moves + length }; }
};

// One of the best lines from the root, and its score.
struct RootLine {
    int score = 0;
    PvLine pv;
};

// Captures and queen promotions: the moves that change the material
// balance, so the ones quiescence search keeps playing.
bool is_noisy(Move m) {
    return m.is_capture() || m.flag() == QUEEN_PROMO;
}

bool is_legal(const Board& board, Move m) {
    MoveList moves;
    generate_legal_moves(board, moves);
    return std::find(moves.begin(), moves.end(), m) != moves.end();
}

// Mate scores count plies from the root: "mate in 5 plies from where the
// search started". But the table is shared by every path through the tree,
// and the same position can be reached at different plies. So the table
// stores mates counted from the position itself, and they're converted on
// the way in and out. (Other scores don't depend on the path and pass
// through unchanged.)
//   Found at ply 3: mate 5 plies from the root = 2 plies from here.
//   Stored: "2 plies from here". Met again at ply 7: 7 + 2 = 9 from the root.
int score_to_tt(int score, int ply) {
    if (score >= MATE_BOUND) return score + ply;
    if (score <= -MATE_BOUND) return score - ply;
    return score;
}

// What each piece is worth in an exchange (SEE), by PieceType. Rough and round
// on purpose: an exchange only needs to know who comes out ahead.
constexpr int SEE_VALUE[PIECE_TYPE_NB] = { 100, 300, 300, 500, 900, 20000 };

int score_from_tt(int score, int ply) {
    if (score >= MATE_BOUND) return score - ply;
    if (score <= -MATE_BOUND) return score + ply;
    return score;
}

// Moves are tried best-looking first, picked one at a time: find the
// highest-scoring move not tried yet and swap it into place i. When an early
// move causes a cutoff, the rest of the list never needs sorting at all.
void pick_next(MoveList& moves, int scores[], int i) {
    int best = i;
    for (int j = i + 1; j < moves.size(); ++j)
        if (scores[j] > scores[best])
            best = j;
    std::swap(moves.moves[i], moves.moves[best]);
    std::swap(scores[i], scores[best]);
}

// One search, start to finish. Holds everything that has to survive from
// one position to the next while searching: the board, the node count, the
// clock, and what earlier searches learned about good moves.
class Searcher {
public:
    // id: 0 for the main thread, which reports and answers; 1, 2, ... for
    // helpers (see search()).
    Searcher(Board& board, const SearchLimits& limits, const SearchOptions& options,
             TranspositionTable& tt, const std::atomic<bool>& stop, int id = 0)
        : board(board), limits(limits), options(options), tt(tt), memory(tt.memory(id)), stopSignal(stop), start(Clock::now()), id(id) {
        if (!options.keepMemory) memory.clear();
    }

    // The helpers, whose positions the main thread counts in its reports.
    std::vector<const Searcher*> helpers;
    // This thread's position count, for the others to read. Brought up to date
    // every 2048 positions (in check_limits): an atomic counter for every
    // single position would slow the search down.
    std::atomic<std::uint64_t> published{0};
    // Of this one and its helpers. A limit counts all of them, so a search is as long
    // as it should be even if other programs leave the helpers little time.
    std::uint64_t all_nodes() const {
        std::uint64_t all = nodes;
        for (const Searcher* helper : helpers) all += helper->published.load(std::memory_order_relaxed);
        return all;
    }

    Move run(const std::function<void(const SearchReport&)>& onIteration);

private:
    void search_root(RootLine& line);
    int negamax(int depth, int ply, int alpha, int beta, PvLine& pv, bool cutNode);
    int quiescence(int ply, int alpha, int beta);
    int move_order_score(Move m, int ply, Move ttMove) const;
    int quiet_score(Move m, int ply) const;
    void update_history(Move m, int ply, int bonus);
    std::int16_t& capture_score(Move m) const;
    // The evaluation of the position at this ply: the neural network's, or the hand-written one.
    int judge(int ply) {
        return useNetwork && !network::is_lopsided(board) ? std::clamp(network::evaluate(board, accumulators.data(), ply) * options.networkScale / 100, -MATE_BOUND + 1, MATE_BOUND - 1)
                          : evaluate(board, options.eval);
    }
    // The evaluation, corrected by how far off it was in similar positions.
    int corrected(int eval) const;
    void update_correction(int depth, int difference);
    // Plays a move during the search, and remembers which piece went where
    // at this ply (for the continuation history).
    void play(Move m, int ply) {
        movedTo[ply] = board.piece_on(m.from()) * SQUARE_NB + m.to();
        if (useNetwork) {
            accumulators[ply + 1].changes = network::changes_of(board, m);
            accumulators[ply + 1].known[WHITE] = accumulators[ply + 1].known[BLACK] = false;
        }
        board.make_move(m);
        tt.prefetch(board.key());
    }
    void extend_pv(PvLine& pv) const;
    void plan_time();
    void check_limits();
    std::int64_t elapsed_ms() const {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
    }

    Board& board;
    const SearchLimits& limits;
    const SearchOptions& options;
    TranspositionTable& tt;
    SearchMemory& memory;        // what earlier searches learned about moves
    const std::atomic<bool>& stopSignal;
    Clock::time_point start;
    const int id;

    std::int64_t softLimit = 0;  // ms: don't start another depth once half of this is used (0 = none)
    std::int64_t hardLimit = 0;  // ms: abandon the search here, even halfway through a depth (0 = none)
    bool stopped = false;        // set once the search must end; every position then returns at once

    int rootDepth = 0;           // the depth being searched right now
    std::uint64_t nodes = 0;
    SearchStats stats;
    int selDepth = 0;
    std::vector<Move> excluded;  // moves not to search at the root: their lines were found already
    PvLine previousPv;           // the line being searched, as the last depth found it
    Move killers[MAX_PLY][2];    // per ply, two quiet moves that recently caused a cutoff
    // For each ply of the line being searched: piece * 64 + to of the move
    // played there, or -1 for a pass (null move).
    int movedTo[MAX_PLY + 2] = {};
    // The evaluation of the position at each ply of the line being searched
    // (NO_EVAL when in check), to see whether the side to move is doing better
    // than two plies ago.
    int evalAt[MAX_PLY + 2] = {};
    // For the network: what it has worked out for each position of the line being searched.
    const bool useNetwork = options.network && network::ready();
    std::vector<network::Accumulator> accumulators = std::vector<network::Accumulator>(useNetwork ? MAX_PLY + 2 : 0);
    // While testing whether a move is singular: that move, which is left out.
    Move leftOut[MAX_PLY + 2];
};

constexpr int NO_EVAL = TT_NO_EVAL;

// Late move reductions: how many plies less to search the moveNumber-th
// move at this depth. It grows slowly with both: the deeper the search and
// the later the move, the more confident we are that it's bad.
//   depth 3, move 4  -> 1        depth 8, move 10 -> 2       depth 20, move 40 -> 4
int lmr_reduction(int depth, int moveNumber) {
    static const auto table = [] {
        std::array<std::array<int, 64>, 64> t{};
        for (int d = 1; d < 64; ++d)
            for (int m = 1; m < 64; ++m)
                t[d][m] = int(0.75 + std::log(d) * std::log(m) / 2.25);
        return t;
    }();
    return table[std::min(depth, 63)][std::min(moveNumber, 63)];
}

// ---------------------------------------------------------------------------
// Iterative deepening: search 1 ply deep, then 2, then 3, ... until time
// runs out. It sounds wasteful, but each depth takes several times longer
// than all the earlier ones together, so the repeats are cheap. In return:
//   - there is always a finished answer to play when time runs out;
//   - each depth's best line is tried first by the next depth, which makes
//     alpha-beta cut far more (see move_order_score).
//
// Alpha-beta only finds the best move: of the others it just proves that they
// are worse, not by how much. So to get several lines (multiPv), each depth is
// searched several times: once for the best move, then again without that move
// for the second best, then without those two, and so on.
// ---------------------------------------------------------------------------
Move Searcher::run(const std::function<void(const SearchReport&)>& onIteration) {
    MoveList rootMoves;
    generate_legal_moves(board, rootMoves);
    if (rootMoves.size() == 0)
        return Move();  // checkmate or stalemate: nothing to play

    plan_time();
    std::vector<RootLine> lines;  // from the last finished depth, best first
    const int lineCount = std::clamp(options.multiPv, 1, rootMoves.size());
    const int maxDepth = std::clamp(limits.depth, 1, MAX_PLY - 1);

    // Half of the helpers skip depth 1, so they're one depth out of step with
    // the others: then the threads don't all search the same depth at the
    // same time, and what one finds helps another sooner.
    for (rootDepth = 1 + id % 2; rootDepth <= maxDepth; ++rootDepth) {
        selDepth = 0;
        excluded.clear();
        std::vector<RootLine> found;
        while (int(found.size()) < lineCount) {
            // Start from what the last depth knew: its best line that isn't
            // taken yet. (None at depth 1, and after a surprise perhaps not.)
            RootLine line;
            for (const RootLine& old : lines) {
                if (std::find(excluded.begin(), excluded.end(), old.pv.moves[0]) == excluded.end()) {
                    line = old;
                    break;
                }
            }
            search_root(line);
            if (stopped)
                break;
            excluded.push_back(line.pv.moves[0]);
            found.push_back(line);
        }
        if (stopped)
            break;  // this depth didn't finish: its result can't be trusted, keep the last one

        // Nearly always in order already. But each line is a search of its own,
        // and a later one can see something that an earlier one missed.
        std::stable_sort(found.begin(), found.end(),
                         [](const RootLine& a, const RootLine& b) { return a.score > b.score; });
        lines = std::move(found);

        SearchReport report{ rootDepth, selDepth, shown_score(lines[0].score, options), all_nodes(), elapsed_ms(),
                             lines[0].pv.to_vector(), tt.hashfull(), stats, {} };
        for (std::size_t i = 1; i < lines.size(); ++i)
            report.others.push_back({ shown_score(lines[i].score, options), lines[i].pv.to_vector() });
        onIteration(report);

        if (limits.infinite)
            continue;  // keep going until told to stop
        // A mate within the depth searched is certain, and a deeper search
        // can't find a quicker one, so there's nothing left to find.
        if (std::all_of(lines.begin(), lines.end(), [&](const RootLine& line) {
                return is_mate_score(line.score) && MATE_SCORE - std::abs(line.score) <= rootDepth; }))
            break;
        // The next depth usually takes several times longer than everything
        // so far. If half the planned time is gone, it probably won't finish.
        if (softLimit > 0 && elapsed_ms() >= softLimit / 2)
            break;
    }

    // UCI rule: an infinite search may only answer after "stop", even if
    // it has nothing left to search.
    if (limits.infinite)
        while (!stopSignal.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    // (A helper that skipped depth 1 may be stopped before finishing any.)
    return lines.empty() ? Move() : lines[0].pv.moves[0];
}

// Searches the root to rootDepth, without the excluded moves. `line` comes in
// as what the last depth found and goes out as what this one found.
void Searcher::search_root(RootLine& line) {
    const int lastScore = line.score;
    previousPv = line.pv;

    // Aspiration window: the score rarely changes much from one depth to
    // the next, so instead of the full range, search a narrow window
    // around the last score. A narrow window means more cutoffs. If the
    // real score turns out to be outside it (the search "fails low" or
    // "fails high"), widen that side and search again.
    int delta = 25;  // centipawns either side of the last score
    int alpha = -INFINITE_SCORE, beta = INFINITE_SCORE;
    if (options.aspiration && rootDepth >= 5 && !is_mate_score(lastScore)) {
        alpha = lastScore - delta;
        beta = lastScore + delta;
    }
    while (true) {
        const int score = line.score = negamax(rootDepth, 0, alpha, beta, line.pv, false);
        if (stopped)
            return;
        if (score <= alpha)
            alpha = std::max(score - delta, -INFINITE_SCORE);   // failed low: the score is lower than hoped
        else if (score >= beta)
            beta = std::min(score + delta, INFINITE_SCORE);     // failed high: higher than hoped
        else
            break;  // inside the window: the score is exact
        ++stats.aspirationFails;
        delta *= 2;  // each time it fails, widen faster
    }
    extend_pv(line.pv);
}

// ---------------------------------------------------------------------------
// Negamax with alpha-beta pruning.
//
// "Negamax": a position's score for the side to move is the best of
//    -(score of the position after each move, for the opponent)
// because what's good for one side is exactly as bad for the other. So one
// function handles both sides, flipping the sign at every ply.
//
// "Alpha-beta": two numbers carried down the tree.
//   alpha: a score the side to move can already get elsewhere. A move that
//          can't beat it is no use.
//   beta:  the score the opponent can already hold us to elsewhere. As
//          soon as one move reaches beta, the opponent will never allow this
//          position, so the remaining moves don't matter: a "cutoff".
// The answer is the same as looking at every move, but with good move
// ordering it visits roughly the square root as many positions.
// ---------------------------------------------------------------------------
// cutNode: we expect some move here to reach beta. (After a move that is
// searched only to prove it worse, the opponent should have a good answer.)
int Searcher::negamax(int depth, int ply, int alpha, int beta, PvLine& pv, bool cutNode) {
    pv.length = 0;

    // Check extension: when in check, look one ply further. Checks are
    // forcing, and this keeps the search from stopping (and evaluating) in
    // the middle of a mating attack.
    const bool inCheck = board.in_check();
    if (inCheck)
        ++depth;

    // Out of depth: switch to only following captures (quiescence search).
    if (depth <= 0)
        return quiescence(ply, alpha, beta);

    ++nodes;
    if ((nodes & 2047) == 0)  // looking at the clock is slow, so only every 2048 positions
        check_limits();
    if (stopped)
        return 0;
    selDepth = std::max(selDepth, ply);

    // Draw by repetition (see Board::is_repetition). This must come before
    // the table: a stored score was worked out without knowing which moves
    // led to the position, so it can't know about repetitions.
    if (ply > 0 && board.is_repetition(ply))
        return 0;
    // Nobody can ever mate: a draw, and no move can change that (without
    // pawns, material only ever goes down).
    if (ply > 0 && board.is_insufficient_material())
        return 0;
    if (ply >= MAX_PLY - 1)
        return corrected(judge(ply));

    // Has this position been searched before? Then its best move is the
    // best guess here too. And if that search went at least as deep as this
    // one needs, its score may settle things without searching at all:
    //   EXACT              the score is known
    //   LOWER and >= beta  at least beta: the opponent won't allow this (cutoff)
    //   UPPER and <= alpha at most alpha: no better than what we have elsewhere
    // Not at the root, which must search to choose a move. And not near the
    // 50-move limit, which a stored score doesn't know about either.
    const Move skip = leftOut[ply];  // testing whether this move is singular: then the table doesn't answer the question
    Move ttMove;
    int ttScore = 0;
    TTEntry found;
    const bool known = tt.probe(board.key(), found);
    if (known) {
        const TTEntry* entry = &found;
        ttMove = entry->move;
        ttScore = score_from_tt(entry->score, ply);
        if (ply > 0 && skip.is_null() && entry->depth >= depth && board.halfmove_clock() < 90
            && (entry->bound == Bound::EXACT
                || (entry->bound == Bound::LOWER && ttScore >= beta)
                || (entry->bound == Bound::UPPER && ttScore <= alpha))) {
            ++stats.ttCutoffs;
            return ttScore;
        }
    }

    // A "PV node" has an open window (beta - alpha > 1): its exact score
    // matters, because it's on or near the expected best line. Everywhere
    // else, PVS searches with a "null window" (beta = alpha + 1), which only
    // asks "is this better than alpha, yes or no?". Pruning is safer in those.
    const bool pvNode = beta - alpha > 1;

    // How the position looks without searching: the guess the pruning below
    // goes by. (In check there is no such guess: every way out must be tried.)
    // "Improving": better than two plies ago, when it was our move as well.
    // Then our position is getting better, and it's less safe to give up on it.
    const int rawEval = inCheck                             ? NO_EVAL
                      : known && found.eval != TT_NO_EVAL ? found.eval
                                                          : judge(ply);
    const int staticEval = inCheck ? NO_EVAL : corrected(rawEval);
    evalAt[ply] = staticEval;
    const bool improving = !inCheck && ply >= 2 && evalAt[ply - 2] != NO_EVAL && staticEval > evalAt[ply - 2];

    // Reverse futility pruning. Little depth left, and we're so far above beta
    // that the opponent would need to win material back in the few moves
    // left: assume they can't, and give up on this position for them. The
    // margin grows with the depth (more moves, more chances), and is smaller
    // when we're improving. Not in pawn endings: there a pawn that runs to
    // promote can turn things around in a few moves, which the evaluation
    // can't see.
    if (options.reverseFutility && !pvNode && !inCheck && skip.is_null() && ply > 0 && depth <= 8 && !is_mate_score(beta)
        && board.has_non_pawn_material(board.side_to_move())
        && staticEval - 80 * (depth - (improving ? 1 : 0)) >= beta) {
        ++stats.reverseFutilityCutoffs;
        return staticEval;
    }

    // Internal iterative reduction. No best move in the table: the move
    // ordering is only guessing, so a full search here is expensive and its
    // result doubtful. Search one ply less; the next depth will have a move.
    if (options.iir && ply > 0 && depth >= 4 && ttMove.is_null()) {
        --depth;
        ++stats.iirReductions;
    }

    // Null-move pruning. Suppose we pass, letting the opponent move twice in
    // a row, and a quick, shallower search says we're *still* at least at
    // beta. Then with a real move we'd surely do even better, so the opponent
    // will avoid this position: cut it off without searching any moves.
    // Not when:
    //   - in check (passing would leave the king to be taken);
    //   - the last move was also a pass (two passes in a row prove nothing);
    //   - only pawns are left (zugzwang: there, moving can be what loses);
    //   - our position doesn't even look good enough before passing.
    if (options.nullMove && !pvNode && !inCheck && skip.is_null() && depth >= 3 && ply > 0
        && !board.last_move().is_null()
        && board.has_non_pawn_material(board.side_to_move())
        && staticEval >= beta) {
        const int reduction = 3 + depth / 4;  // search after the pass this many plies less deep
        PvLine unused;
        movedTo[ply] = -1;
        if (useNetwork) {
            accumulators[ply + 1].changes = {};
            accumulators[ply + 1].known[WHITE] = accumulators[ply + 1].known[BLACK] = false;
        }
        board.make_null_move();
        const int score = -negamax(depth - 1 - reduction, ply + 1, -beta, -beta + 1, unused, !cutNode);
        board.undo_null_move();
        if (stopped)
            return 0;
        if (score >= beta) {
            ++stats.nullMoveCutoffs;
            // A mate found after passing isn't a real mate: don't claim one.
            return score >= MATE_BOUND ? beta : score;
        }
    }

    MoveList moves;
    generate_legal_moves(board, moves);
    if (moves.size() == 0)
        return inCheck ? -MATE_SCORE + ply : 0;  // checkmated, or stalemate (a draw)
    if (ply > 0 && board.halfmove_clock() >= 100)
        return 0;  // draw by the 50-move rule (after the checkmate test: mate still wins)

    // Looking for the second best line or a later one: skip the moves whose
    // lines we have.
    const bool skipping = ply == 0 && !excluded.empty();
    if (skipping) {
        MoveList rest;
        for (Move m : moves)
            if (std::find(excluded.begin(), excluded.end(), m) == excluded.end())
                rest.add(m);
        moves = rest;
    }

    int scores[256];
    for (int i = 0; i < moves.size(); ++i)
        scores[i] = move_order_score(moves.moves[i], ply, ttMove);

    const int alphaAtStart = alpha;
    int best = -INFINITE_SCORE;
    Move bestMove;
    PvLine childPv;
    Move quietsTried[256];  // quiet moves searched here that didn't cause a cutoff
    int quietCount = 0;
    Move capturesTried[256];  // the same for captures
    int captureCount = 0;
    int searched = 0;
    for (int i = 0; i < moves.size(); ++i) {
        pick_next(moves, scores, i);
        const Move m = moves.moves[i];
        const bool quiet = !m.is_capture() && !m.is_promotion();
        if (m == skip)
            continue;
        const int orderScore = scores[i];
        // How it did before, always on about the same scale.
        const int experience = quiet ? quiet_score(m, ply) / (options.continuationHistory ? 2 : 1) : 0;

        // Moves not worth searching at all. Only once a move that doesn't
        // lose has been found (so we never skip our way into a false mate),
        // and never when escaping check.
        const bool mayPrune = ply > 0 && !inCheck && best > -MATE_BOUND;
        // A capture that loses material, with little depth left to win it back.
        if (mayPrune && options.see && m.is_capture() && depth <= 6 && !see_at_least(board, m, -100 * depth)) {
            ++stats.seePruned;
            continue;
        }
        // A quiet move that puts a piece where it's simply lost, or that hardly
        // ever worked before. (One that gives check may be a sacrifice: kept.)
        const bool doubtful = mayPrune && options.quietPruning && quiet && !pvNode && depth <= 6
                           && (experience < -4000 * depth || !see_at_least(board, m, -60 * depth));

        // Singular extension. The table says this move was good. Is it the only
        // good one? Search the others, less deeply, asking whether any comes
        // within a margin of it. If none does, everything hangs on this move,
        // so look one ply deeper (two if the others are far behind). And if
        // the others are good enough for a cutoff even so, there are several
        // good moves, and this position can be left at once.
        int extension = 0;
        if (options.singular && ply > 0 && ply < 2 * rootDepth && depth >= 7 && m == ttMove && skip.is_null()
            && found.bound != Bound::UPPER && found.depth >= depth - 3 && !is_mate_score(ttScore)) {
            const int target = ttScore - 2 * depth;
            PvLine unused;
            leftOut[ply] = m;
            const int others = negamax((depth - 1) / 2 - (inCheck ? 1 : 0), ply, target - 1, target, unused, cutNode);
            leftOut[ply] = Move();
            pv.length = 0;
            if (stopped)
                return 0;
            if (others < target) {
                extension = !pvNode && others < target - 30 ? 2 : 1;
                ++stats.singularExtensions;
            } else if (target >= beta) {
                return target;
            } else if (ttScore >= beta) {
                extension = -1;  // other moves are about as good: no need to look at this one so closely
            }
        }

        play(m, ply);
        const bool givesCheck = board.in_check();
        // Late move pruning: with good ordering, the quiet moves at the end
        // of a long list hardly ever matter when only a few plies are left:
        //   depth 1: 4 quiet moves     depth 2: 7     depth 3: 12
        // twice as many when we're improving. Checks are kept (here and below):
        // a mate is often a quiet move that checks. (Stricter limits, or using
        // it up to depth 8, lost in matches.)
        const int lateMoveLimit = (3 + depth * depth) * (improving ? 2 : 1);
        if (mayPrune && options.lateMovePruning && quiet && !givesCheck && depth <= 3 && quietCount >= lateMoveLimit) {
            board.undo_move();
            ++stats.lateMovesPruned;
            continue;
        }
        if (doubtful && !givesCheck) {
            board.undo_move();
            ++stats.quietsPruned;
            continue;
        }
        // Futility pruning: we're so far below alpha that a quiet move (which
        // wins no material) won't bring us back in the few moves left.
        if (mayPrune && options.futility && quiet && !givesCheck && depth <= 6
            && staticEval + 100 + 100 * depth <= alpha) {
            board.undo_move();
            ++stats.futilityPruned;
            continue;
        }
        const int newDepth = depth - 1 + extension;
        int score;
        if (searched++ == 0) {
            // The first move (the best guess) is searched normally.
            score = -negamax(newDepth, ply + 1, -beta, -alpha, childPv, !pvNode && !cutNode);
        } else {
            // Late move reductions: with good ordering, a quiet move this far
            // down the list is very rarely the best one, so search it less
            // deeply. Never for captures, promotions or checks, never when
            // escaping check, and less in PV nodes.
            int reduction = 0;
            if (options.lmr && depth >= 3 && i >= 3 && quiet && !inCheck && !givesCheck) {
                reduction = lmr_reduction(depth, i + 1) - (pvNode ? 1 : 0);
                // More where we expect a cutoff from another move anyway, or
                // our position is getting worse; less for a move that did
                // well before, more for one that did badly. (Not in pawn
                // endings, where everything can hang on one quiet king move.)
                if (options.betterReductions && board.has_non_pawn_material(board.side_to_move()))
                    reduction += (cutNode ? 1 : 0) + (improving ? 0 : 1) - std::clamp(experience / 8192, -2, 2);
                reduction = std::clamp(reduction, 0, depth - 2);  // always search at least 1 ply
            } else if (options.betterReductions && options.lmr && depth >= 3 && i >= 3 && !pvNode && !inCheck && !givesCheck
                       && m.is_capture() && orderScore < 0) {
                reduction = std::clamp(lmr_reduction(depth, i + 1) / 2, 0, depth - 2);  // a capture that loses material
            }
            if (reduction > 0)
                ++stats.reducedMoves;

            // Principal variation search: we expect this move to be worse
            // than the first, so just prove it, with a null window around
            // alpha. Proving "worse" is much cheaper than finding out by how
            // much. (Without PVS: the normal window.)
            const int windowAlpha = options.pvs ? -alpha - 1 : -beta;
            score = -negamax(newDepth - reduction, ply + 1, windowAlpha, -alpha, childPv, reduction > 0 || !cutNode);

            // The reduced search says it might be good after all: check at full depth.
            if (score > alpha && reduction > 0) {
                ++stats.reSearches;
                score = -negamax(newDepth, ply + 1, windowAlpha, -alpha, childPv, !cutNode);
            }
            // The null window only told us "better than alpha". If it might be
            // a new best move here, search again with the real window to get
            // its exact score (and its line).
            if (options.pvs && score > alpha && score < beta)
                score = -negamax(newDepth, ply + 1, -beta, -alpha, childPv, false);
        }
        board.undo_move();
        if (stopped)
            return 0;

        if (score > best) {
            best = score;
            if (score > alpha) {
                // A new best move. The best line from here is this move
                // followed by the best line found below it.
                alpha = score;
                bestMove = m;
                pv.moves[0] = m;
                std::copy(childPv.moves, childPv.moves + childPv.length, pv.moves + 1);
                pv.length = childPv.length + 1;
            }
        }
        if (alpha >= beta) {
            ++stats.cutoffs;
            if (searched == 1)
                ++stats.firstMoveCutoffs;
            // Cutoff. A quiet move that refutes a position this strongly
            // will probably refute its neighbours too (the positions at the
            // same ply elsewhere in the tree), so remember it as a "killer".
            if (!is_noisy(m) && m != killers[ply][0]) {
                killers[ply][1] = killers[ply][0];
                killers[ply][0] = m;
            }
            // History: reward the move that cut, and mark down the quiet moves
            // tried before it, which wasted time. Deeper searches count for
            // more: their results are more reliable, and their cutoffs save more.
            // (The steps have to be large enough that the scores mean something
            // after a few thousand positions: with depth * depth alone they
            // stayed near 0, and the search hardly learned anything.)
            const int bonus = std::min(16 * depth * depth + 128 * depth, 1800);
            if (quiet && options.history) {
                update_history(m, ply, bonus);
                for (int q = 0; q < quietCount; ++q)
                    update_history(quietsTried[q], ply, -bonus);
            }
            // The captures tried before it failed too, whatever move cut.
            if (options.captureHistory) {
                if (m.is_capture()) nudge(capture_score(m), bonus);
                for (int q = 0; q < captureCount; ++q)
                    nudge(capture_score(capturesTried[q]), -bonus);
            }
            break;
        }
        if (quiet)
            quietsTried[quietCount++] = m;
        else if (m.is_capture())
            capturesTried[captureCount++] = m;
    }

    // Remember what was found. What the score means depends on how the
    // search here ended (see Bound in tt.h). If no move beat alpha, there's
    // no best move to remember: they were all "too weak", by unknown amounts.
    // And without the best moves, the score isn't this position's real score.
    if (skipping)
        return best;
    // (Testing for a singular move, and that was the only legal one: nothing
    // else comes near it.)
    if (!skip.is_null())
        return best == -INFINITE_SCORE ? alphaAtStart : best;
    const Bound bound = best >= beta           ? Bound::LOWER
                      : best > alphaAtStart    ? Bound::EXACT
                                               : Bound::UPPER;
    // The evaluation was a guess of this score. Learn from the difference, for
    // positions like this one. Not if the position is about captures, which the
    // evaluation can't see, or if the score is only a limit on the wrong side.
    if (!inCheck && (bestMove.is_null() || !is_noisy(bestMove)) && !is_mate_score(best)
        && !(bound == Bound::LOWER && best <= staticEval) && !(bound == Bound::UPPER && best >= staticEval))
        update_correction(depth, best - staticEval);
    tt.store(board.key(), depth, score_to_tt(best, ply), bound, bestMove, rawEval);
    return best;
}

// ---------------------------------------------------------------------------
// Quiescence search: at the end of the normal search, keep playing captures
// until the position is quiet, and only evaluate then.
//
// Without it, the engine might stop right after QxP and count a pawn won,
// not seeing that the pawn was defended and the queen is lost next move (the
// "horizon effect"). evaluate() is only trustworthy in a quiet position.
// ---------------------------------------------------------------------------
int Searcher::quiescence(int ply, int alpha, int beta) {
    ++nodes;
    if ((nodes & 2047) == 0)
        check_limits();
    if (stopped)
        return 0;
    selDepth = std::max(selDepth, ply);
    if (board.is_insufficient_material())
        return 0;  // a capture that left nothing that can mate: a draw
    if (ply >= MAX_PLY - 1)
        return corrected(judge(ply));

    // The table may know this position already: any entry will do, since every
    // other search went at least as deep as this one.
    Move ttMove;
    TTEntry found;
    const bool known = options.quiescenceTable && tt.probe(board.key(), found);
    if (known) {
        ttMove = found.move;
        const int ttScore = score_from_tt(found.score, ply);
        if (beta - alpha == 1 && board.halfmove_clock() < 90
            && (found.bound == Bound::EXACT
                || (found.bound == Bound::LOWER && ttScore >= beta)
                || (found.bound == Bound::UPPER && ttScore <= alpha))) {
            ++stats.ttCutoffs;
            return ttScore;
        }
    }

    const bool inCheck = board.in_check();
    const int alphaAtStart = alpha;
    int rawEval = NO_EVAL;
    int best = -INFINITE_SCORE;
    if (!inCheck) {
        // "Standing pat": the side to move never has to capture, so it can
        // at least keep the current evaluation. (Not when in check: then it
        // must answer the check, so every legal move is searched below.)
        rawEval = known && found.eval != TT_NO_EVAL ? found.eval : judge(ply);
        best = corrected(rawEval);
        if (best >= beta) {
            if (options.quiescenceTable && !known)
                tt.store(board.key(), 0, score_to_tt(best, ply), Bound::LOWER, Move(), rawEval);
            return best;
        }
        alpha = std::max(alpha, best);
    }

    // In check: every move (all ways out of check). Otherwise: only noisy moves.
    MoveList moves;
    if (inCheck) {
        generate_legal_moves(board, moves);
        if (moves.size() == 0)
            return -MATE_SCORE + ply;  // checkmated
    } else {
        generate_legal_noisy_moves(board, moves);
    }
    int scores[256];
    for (int i = 0; i < moves.size(); ++i)
        scores[i] = move_order_score(moves.moves[i], ply, ttMove);

    Move bestMove;
    for (int i = 0; i < moves.size(); ++i) {
        pick_next(moves, scores, i);
        // A capture that loses material can't be what saves the position:
        // standing pat is better. (In check every way out counts.) Those have
        // scores below 0 and come last, so from here on there's nothing else.
        if (!inCheck && scores[i] < 0) {
            stats.seePruned += moves.size() - i;
            break;
        }
        // (The remembered best moves come first whatever they are.)
        if (!inCheck && options.see && scores[i] >= 1'000'000 && !moves.moves[i].is_promotion() && !see_at_least(board, moves.moves[i], 0)) {
            ++stats.seePruned;
            continue;
        }
        play(moves.moves[i], ply);
        const int score = -quiescence(ply + 1, -beta, -alpha);
        board.undo_move();
        if (stopped)
            return 0;

        if (score > best) {
            best = score;
            if (score > alpha) {
                alpha = score;
                bestMove = moves.moves[i];
            }
            if (alpha >= beta)
                break;
        }
    }
    if (options.quiescenceTable)
        tt.store(board.key(), 0, score_to_tt(best, ply),
                 best >= beta ? Bound::LOWER : best > alphaAtStart ? Bound::EXACT : Bound::UPPER, bestMove, rawEval);
    return best;
}

// ---------------------------------------------------------------------------
// Move ordering: alpha-beta cuts the most when the best move is tried first,
// so guess which moves look best. Higher number = tried earlier.
// ---------------------------------------------------------------------------
int Searcher::move_order_score(Move m, int ply, Move ttMove) const {
    // 0. The best move the transposition table remembers for this position.
    if (m == ttMove)
        return 2'000'000;

    // 1. The move the last, shallower search played at this ply in its best
    //    line. It's very often still the best.
    if (ply < previousPv.length && m == previousPv.moves[ply])
        return 1'000'000;

    // 2. Captures: "most valuable victim, least valuable attacker" (MVV-LVA).
    //    Taking a queen with a pawn first, taking a pawn with a queen last.
    //    A capture that loses material (by SEE) goes after the quiet moves.
    if (m.is_capture()) {
        const PieceType victim = (m.flag() == EP_CAPTURE) ? PAWN : type_of(board.piece_on(m.to()));
        const PieceType attacker = type_of(board.piece_on(m.from()));
        const bool losing = options.see && !m.is_promotion() && !see_at_least(board, m, 0);
        if (options.captureHistory)  // the same, but one that did well before can move past the next victim
            return (losing ? -100'000 : 100'000) + 1600 * victim - 10 * attacker + capture_score(m) / 8;
        return (losing ? -100'000 : 100'000) + 10 * victim - attacker;
    }

    // 3. Promotions, queen first.
    if (m.is_promotion())
        return 90'000 + m.promotion_type();

    // 4. Killer moves: quiet moves that caused a cutoff at this ply before.
    if (m == killers[ply][0])
        return 80'000;
    if (m == killers[ply][1])
        return 79'000;

    // 5. Other quiet moves: by their history scores, so moves that have
    //    worked well elsewhere in the search go first.
    return quiet_score(m, ply);
}

// How good a quiet move looks from experience: its history score (-16384 to
// 16384), plus, with the continuation history, how it did as an answer to
// the last move and to our move before that (each -16384 to 16384 too).
int Searcher::quiet_score(Move m, int ply) const {
    if (!options.history)
        return 0;
    int score = memory.quiet[board.side_to_move()][m.from()][m.to()];
    if (options.continuationHistory) {
        const Piece piece = board.piece_on(m.from());
        for (int back = 1; back <= 2 && back <= ply; ++back)
            if (movedTo[ply - back] >= 0)
                score += memory.continuation[movedTo[ply - back]][piece][m.to()];
    }
    return score;
}

void Searcher::update_history(Move m, int ply, int bonus) {
    nudge(memory.quiet[board.side_to_move()][m.from()][m.to()], bonus);
    if (options.continuationHistory) {
        const Piece piece = board.piece_on(m.from());
        for (int back = 1; back <= 2 && back <= ply; ++back)
            if (movedTo[ply - back] >= 0)
                nudge(memory.continuation[movedTo[ply - back]][piece][m.to()], bonus);
    }
}

// How this capture did before, by what takes what where. Only before the move is played.
std::int16_t& Searcher::capture_score(Move m) const {
    const PieceType victim = m.flag() == EP_CAPTURE ? PAWN : type_of(board.piece_on(m.to()));
    return memory.capture[board.piece_on(m.from())][m.to()][victim];
}

// ---------------------------------------------------------------------------
// Correction history. The evaluation makes the same mistake again and again
// in positions that are alike: with this pawn structure it's always 30 too
// high, say. Each time a search finds a position's real score, the difference
// is remembered under the position's pawns, and under each side's pieces. The
// next position with the same pawns or pieces gets its evaluation corrected.
// ---------------------------------------------------------------------------
namespace {
// Any set of bitboards, mixed into one index (the numbers are large and odd).
int correction_index(std::initializer_list<Bitboard> boards) {
    std::uint64_t h = 0;
    for (Bitboard b : boards) h = (h ^ b) * 0x9E3779B97F4A7C15ULL, h ^= h >> 32;
    return int(h & (CORRECTION_SIZE - 1));
}
int pawn_index(const Board& b) { return correction_index({ b.pieces(WHITE, PAWN), b.pieces(BLACK, PAWN) }); }
int piece_index(const Board& b, Color c) {
    return correction_index({ b.pieces(c, KNIGHT), b.pieces(c, BISHOP), b.pieces(c, ROOK), b.pieces(c, QUEEN), b.pieces(c, KING) });
}
}  // namespace

int Searcher::corrected(int eval) const {
    if (!options.correction) return eval;
    const Color us = board.side_to_move();
    const int sum = memory.pawnCorrection[us][pawn_index(board)] + memory.pieceCorrection[us][WHITE][piece_index(board, WHITE)]
                  + memory.pieceCorrection[us][BLACK][piece_index(board, BLACK)];
    return std::clamp(eval + sum / 16, -MATE_BOUND + 1, MATE_BOUND - 1);
}

void Searcher::update_correction(int depth, int difference) {
    if (!options.correction) return;
    const Color us = board.side_to_move();
    const int bonus = std::clamp(difference * depth / 8, -MAX_CORRECTION / 4, MAX_CORRECTION / 4);
    nudge(memory.pawnCorrection[us][pawn_index(board)], bonus, MAX_CORRECTION);
    for (Color c : { WHITE, BLACK }) nudge(memory.pieceCorrection[us][c][piece_index(board, c)], bonus, MAX_CORRECTION);
}

// The best line can end early: where the search met a position the table
// already had an exact score for, it took that score and searched no
// further, so nothing below it was collected. The rest of the line is still
// in the table, though, so follow the stored best moves from there.
void Searcher::extend_pv(PvLine& pv) const {
    if (pv.length >= rootDepth)
        return;
    Board end = board;
    for (int i = 0; i < pv.length; ++i)
        end.make_move(pv.moves[i]);
    if (end.is_repetition(pv.length) || end.halfmove_clock() >= 100)
        return;  // the line really does end here, in a draw
    for (Move m : line_from_tt(end, tt, rootDepth - pv.length))
        pv.moves[pv.length++] = m;
}

// ---------------------------------------------------------------------------
// Time: decide how long this move may take.
// ---------------------------------------------------------------------------
void Searcher::plan_time() {
    if (limits.moveTime > 0) {
        // "Use this long": stop just before it runs out, to leave a moment
        // for sending the answer.
        hardLimit = std::max<std::int64_t>(1, limits.moveTime - 10);
        return;
    }

    const Color us = board.side_to_move();
    const std::int64_t left = limits.time[us];
    if (left <= 0)
        return;  // no clock given: no time limit

    // Spread the remaining time over the moves still to play (assume 30 if
    // nobody says), plus most of the increment, which comes back each move.
    const int movesLeft = limits.movesToGo > 0 ? limits.movesToGo : 30;
    softLimit = left / movesLeft + limits.inc[us] * 3 / 4;
    // Never more than 3 times the plan, and never more than half the clock.
    hardLimit = std::max<std::int64_t>(1, std::min(softLimit * 3, left / 2));
    softLimit = std::min(softLimit, hardLimit);
}

void Searcher::check_limits() {
    published.store(nodes, std::memory_order_relaxed);
    // The first depth always finishes, so there is always a move to play.
    if (rootDepth <= 1)
        return;
    if (stopSignal.load(std::memory_order_relaxed)
        || (hardLimit > 0 && elapsed_ms() >= hardLimit)
        || (limits.nodes > 0 && all_nodes() >= limits.nodes))
        stopped = true;
}

}  // namespace

int shown_score(int score, const SearchOptions& options) {
    if (!options.network || !network::ready() || is_mate_score(score)) return score;
    return score * 20 / 23;  // divided by 1.15
}

// ---------------------------------------------------------------------------
// Several threads ("Lazy SMP"): every thread searches the same position, each
// on its own board and with its own history and killers, and all of them
// share the transposition table. That's all. They don't divide the work; but
// each one stores what it finds, and the others use it: a position one thread
// has worked out, another finds in the table, and a best move one found, the
// others try first. Because they're never quite in step, they keep finding
// things the others then need. The main thread reports and answers; the
// helpers just help, and stop when it's done.
// ---------------------------------------------------------------------------
Move search(Board board, const SearchLimits& limits, const SearchOptions& options,
            TranspositionTable& tt, const std::atomic<bool>& stop,
            const std::function<void(const SearchReport&)>& onIteration) {
    tt.new_search();
    // A Searcher holds tables (killers, the best line) too big to be comfortable on
    // the stack, so it lives on the heap.
    const int helperCount = std::clamp(options.threads, 1, MAX_THREADS) - 1;
    tt.memory(helperCount);  // all of them exist before any thread uses one
    auto main = std::make_unique<Searcher>(board, limits, options, tt, stop);
    if (helperCount == 0)
        return main->run(onIteration);

    // The helpers search until the main thread is done (but no deeper than it
    // may go).
    SearchLimits helperLimits;
    helperLimits.depth = limits.depth;
    helperLimits.infinite = true;
    std::atomic<bool> helpersStop{false};
    std::vector<Board> boards(helperCount, board);
    std::vector<std::unique_ptr<Searcher>> helpers;
    std::vector<std::thread> threads;
    for (int i = 0; i < helperCount; ++i) {
        helpers.push_back(std::make_unique<Searcher>(boards[i], helperLimits, options, tt, helpersStop, i + 1));
        main->helpers.push_back(helpers.back().get());
    }
    for (auto& helper : helpers)
        threads.emplace_back([&helper] { helper->run([](const SearchReport&) {}); });

    const Move best = main->run(onIteration);
    helpersStop = true;
    for (std::thread& t : threads)
        t.join();
    return best;
}

// The exchange, played out with bitboards instead of moves. `balance` is how
// far ahead the side making the move is, minus the threshold, assuming the
// piece now on the square gets taken. Each round, the side whose turn it is
// takes with its cheapest piece, and the side ahead can stop at any time.
bool see_at_least(const Board& board, Move m, int threshold) {
    if (m.is_promotion() || m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE)
        return 0 >= threshold;

    const Square from = m.from(), to = m.to();
    const PieceType victim = m.flag() == EP_CAPTURE ? PAWN
                           : m.is_capture()         ? type_of(board.piece_on(to))
                                                    : PieceType(-1);
    int balance = (victim == PieceType(-1) ? 0 : SEE_VALUE[victim]) - threshold;
    if (balance < 0)
        return false;  // even if nobody takes back, it's not enough
    balance = SEE_VALUE[type_of(board.piece_on(from))] - balance;
    if (balance <= 0)
        return true;   // even if our piece is taken for nothing, it's enough

    Bitboard occupied = board.occupied() ^ (Bitboard(1) << from) ^ (Bitboard(1) << to);
    if (m.flag() == EP_CAPTURE)
        occupied ^= Bitboard(1) << (to ^ 8);  // the pawn taken en passant is beside, not on the square
    Color side = color_of(board.piece_on(from));
    bool weWin = true;  // who comes out ahead if the side to move now stops
    while (true) {
        side = opposite(side);
        // Recomputed each round: a piece that captured may have uncovered a
        // bishop, rook or queen behind it.
        const Bitboard attackers = board.attackers_to(to, occupied) & occupied;
        const Bitboard ours = attackers & board.pieces(side);
        if (!ours)
            break;
        weWin = !weWin;
        PieceType cheapest = PAWN;
        while (!(ours & board.pieces(side, cheapest)))
            cheapest = PieceType(cheapest + 1);
        if (cheapest == KING)  // the king may only take if nothing can take it back
            return (attackers & board.pieces(opposite(side))) ? !weWin : weWin;
        balance = SEE_VALUE[cheapest] - balance;
        if (balance < (weWin ? 1 : 0))
            break;
        occupied ^= Bitboard(1) << lsb(ours & board.pieces(side, cheapest));
    }
    return weWin;
}

std::vector<Move> line_from_tt(Board board, const TranspositionTable& tt, int maxLength) {
    std::vector<Move> line;
    while (int(line.size()) < maxLength) {
        TTEntry entry;
        if (!tt.probe(board.key(), entry) || entry.move.is_null() || !is_legal(board, entry.move))
            break;
        board.make_move(entry.move);
        line.push_back(entry.move);
        if (board.is_repetition(int(line.size())))
            break;  // going round in a circle
    }
    return line;
}
