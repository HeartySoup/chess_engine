#include "search.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <memory>
#include <thread>

#include "evaluate.h"
#include "movegen.h"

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
    Searcher(Board& board, const SearchLimits& limits, const SearchOptions& options,
             TranspositionTable& tt, const std::atomic<bool>& stop)
        : board(board), limits(limits), options(options), tt(tt), stopSignal(stop), start(Clock::now()) {}

    Move run(const std::function<void(const SearchReport&)>& onIteration);

private:
    void search_root(RootLine& line);
    int negamax(int depth, int ply, int alpha, int beta, PvLine& pv);
    int quiescence(int ply, int alpha, int beta);
    int move_order_score(Move m, int ply, Move ttMove) const;
    void update_history(Move m, int bonus);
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
    const std::atomic<bool>& stopSignal;
    Clock::time_point start;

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
    // History: for each side and each (from, to) pair, how well that quiet
    // move has done anywhere in the search so far. Goes up when it causes a
    // cutoff, down when it was tried and didn't. See update_history.
    int history[COLOR_NB][SQUARE_NB][SQUARE_NB] = {};
};

// History scores stay between -MAX_HISTORY and +MAX_HISTORY.
constexpr int MAX_HISTORY = 16384;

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
    tt.new_search();
    std::vector<RootLine> lines;  // from the last finished depth, best first
    const int lineCount = std::clamp(options.multiPv, 1, rootMoves.size());
    const int maxDepth = std::clamp(limits.depth, 1, MAX_PLY - 1);

    for (rootDepth = 1; rootDepth <= maxDepth; ++rootDepth) {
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

        SearchReport report{ rootDepth, selDepth, lines[0].score, nodes, elapsed_ms(),
                             lines[0].pv.to_vector(), tt.hashfull(), stats, {} };
        for (std::size_t i = 1; i < lines.size(); ++i)
            report.others.push_back({ lines[i].score, lines[i].pv.to_vector() });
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
    return lines[0].pv.moves[0];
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
        const int score = line.score = negamax(rootDepth, 0, alpha, beta, line.pv);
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
int Searcher::negamax(int depth, int ply, int alpha, int beta, PvLine& pv) {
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
        return evaluate(board, options.eval);

    // Has this position been searched before? Then its best move is the
    // best guess here too. And if that search went at least as deep as this
    // one needs, its score may settle things without searching at all:
    //   EXACT              the score is known
    //   LOWER and >= beta  at least beta: the opponent won't allow this (cutoff)
    //   UPPER and <= alpha at most alpha: no better than what we have elsewhere
    // Not at the root, which must search to choose a move. And not near the
    // 50-move limit, which a stored score doesn't know about either.
    Move ttMove;
    if (const TTEntry* entry = tt.probe(board.key())) {
        ttMove = entry->move;
        const int ttScore = score_from_tt(entry->score, ply);
        if (ply > 0 && entry->depth >= depth && board.halfmove_clock() < 90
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

    // Null-move pruning. Suppose we pass, letting the opponent move twice in
    // a row, and a quick, shallower search says we're *still* at least at
    // beta. Then with a real move we'd surely do even better, so the opponent
    // will avoid this position: cut it off without searching any moves.
    // Not when:
    //   - in check (passing would leave the king to be taken);
    //   - the last move was also a pass (two passes in a row prove nothing);
    //   - only pawns are left (zugzwang: there, moving can be what loses);
    //   - our position doesn't even look good enough before passing.
    if (options.nullMove && !pvNode && !inCheck && depth >= 3 && ply > 0
        && !board.last_move().is_null()
        && board.has_non_pawn_material(board.side_to_move())
        && evaluate(board, options.eval) >= beta) {
        const int reduction = 3 + depth / 4;  // search after the pass this many plies less deep
        PvLine unused;
        board.make_null_move();
        const int score = -negamax(depth - 1 - reduction, ply + 1, -beta, -beta + 1, unused);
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
    for (int i = 0; i < moves.size(); ++i) {
        pick_next(moves, scores, i);
        const Move m = moves.moves[i];
        const bool quiet = !m.is_capture() && !m.is_promotion();

        board.make_move(m);
        const bool givesCheck = board.in_check();
        int score;
        if (i == 0) {
            // The first move (the best guess) is searched normally.
            score = -negamax(depth - 1, ply + 1, -beta, -alpha, childPv);
        } else {
            // Late move reductions: with good ordering, a quiet move this far
            // down the list is very rarely the best one, so search it less
            // deeply. Never for captures, promotions or checks, never when
            // escaping check, and less in PV nodes.
            int reduction = 0;
            if (options.lmr && depth >= 3 && i >= 3 && quiet && !inCheck && !givesCheck) {
                reduction = lmr_reduction(depth, i + 1) - (pvNode ? 1 : 0);
                reduction = std::clamp(reduction, 0, depth - 2);  // always search at least 1 ply
                if (reduction > 0)
                    ++stats.reducedMoves;
            }

            // Principal variation search: we expect this move to be worse
            // than the first, so just prove it, with a null window around
            // alpha. Proving "worse" is much cheaper than finding out by how
            // much. (Without PVS: the normal window.)
            const int windowAlpha = options.pvs ? -alpha - 1 : -beta;
            score = -negamax(depth - 1 - reduction, ply + 1, windowAlpha, -alpha, childPv);

            // The reduced search says it might be good after all: check at full depth.
            if (score > alpha && reduction > 0) {
                ++stats.reSearches;
                score = -negamax(depth - 1, ply + 1, windowAlpha, -alpha, childPv);
            }
            // The null window only told us "better than alpha". If it might be
            // a new best move here, search again with the real window to get
            // its exact score (and its line).
            if (options.pvs && score > alpha && score < beta)
                score = -negamax(depth - 1, ply + 1, -beta, -alpha, childPv);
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
            if (i == 0)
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
            if (quiet && options.history) {
                const int bonus = std::min(depth * depth, 1600);
                update_history(m, bonus);
                for (int q = 0; q < quietCount; ++q)
                    update_history(quietsTried[q], -bonus);
            }
            break;
        }
        if (quiet)
            quietsTried[quietCount++] = m;
    }

    // Remember what was found. What the score means depends on how the
    // search here ended (see Bound in tt.h). If no move beat alpha, there's
    // no best move to remember: they were all "too weak", by unknown amounts.
    // And without the best moves, the score isn't this position's real score.
    if (skipping)
        return best;
    const Bound bound = best >= beta           ? Bound::LOWER
                      : best > alphaAtStart    ? Bound::EXACT
                                               : Bound::UPPER;
    tt.store(board.key(), depth, score_to_tt(best, ply), bound, bestMove);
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
        return evaluate(board, options.eval);

    const bool inCheck = board.in_check();
    int best = -INFINITE_SCORE;
    if (!inCheck) {
        // "Standing pat": the side to move never has to capture, so it can
        // at least keep the current evaluation. (Not when in check: then it
        // must answer the check, so every legal move is searched below.)
        best = evaluate(board, options.eval);
        if (best >= beta)
            return best;
        alpha = std::max(alpha, best);
    }

    MoveList all;
    generate_legal_moves(board, all);
    if (inCheck && all.size() == 0)
        return -MATE_SCORE + ply;  // checkmated

    // In check: every move (all ways out of check). Otherwise: only noisy moves.
    MoveList moves;
    for (Move m : all)
        if (inCheck || is_noisy(m))
            moves.add(m);
    int scores[256];
    for (int i = 0; i < moves.size(); ++i)
        scores[i] = move_order_score(moves.moves[i], ply, Move());

    for (int i = 0; i < moves.size(); ++i) {
        pick_next(moves, scores, i);
        board.make_move(moves.moves[i]);
        const int score = -quiescence(ply + 1, -beta, -alpha);
        board.undo_move();
        if (stopped)
            return 0;

        if (score > best) {
            best = score;
            alpha = std::max(alpha, score);
            if (alpha >= beta)
                break;
        }
    }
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
    if (m.is_capture()) {
        const PieceType victim = (m.flag() == EP_CAPTURE) ? PAWN : type_of(board.piece_on(m.to()));
        const PieceType attacker = type_of(board.piece_on(m.from()));
        return 100'000 + 10 * victim - attacker;
    }

    // 3. Promotions, queen first.
    if (m.is_promotion())
        return 90'000 + m.promotion_type();

    // 4. Killer moves: quiet moves that caused a cutoff at this ply before.
    if (m == killers[ply][0])
        return 80'000;
    if (m == killers[ply][1])
        return 79'000;

    // 5. Other quiet moves: by their history score (-16384 to 16384), so
    //    moves that have worked well elsewhere in the search go first.
    return options.history ? history[board.side_to_move()][m.from()][m.to()] : 0;
}

// Moves a history score towards +MAX_HISTORY (bonus > 0) or -MAX_HISTORY
// (bonus < 0). The closer it already is, the smaller the step, so scores
// never run away, and a move that stops working loses its high score quickly.
void Searcher::update_history(Move m, int bonus) {
    int& h = history[board.side_to_move()][m.from()][m.to()];
    h += bonus - h * std::abs(bonus) / MAX_HISTORY;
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
    // The first depth always finishes, so there is always a move to play.
    if (rootDepth <= 1)
        return;
    if (stopSignal.load(std::memory_order_relaxed)
        || (hardLimit > 0 && elapsed_ms() >= hardLimit)
        || (limits.nodes > 0 && nodes >= limits.nodes))
        stopped = true;
}

}  // namespace

Move search(Board board, const SearchLimits& limits, const SearchOptions& options,
            TranspositionTable& tt, const std::atomic<bool>& stop,
            const std::function<void(const SearchReport&)>& onIteration) {
    // The Searcher holds tables (history, killers) too big to be comfortable
    // on the stack, so it lives on the heap.
    auto searcher = std::make_unique<Searcher>(board, limits, options, tt, stop);
    return searcher->run(onIteration);
}

std::vector<Move> line_from_tt(Board board, const TranspositionTable& tt, int maxLength) {
    std::vector<Move> line;
    while (int(line.size()) < maxLength) {
        const TTEntry* entry = tt.probe(board.key());
        if (!entry || entry->move.is_null() || !is_legal(board, entry->move))
            break;
        board.make_move(entry->move);
        line.push_back(entry->move);
        if (board.is_repetition(int(line.size())))
            break;  // going round in a circle
    }
    return line;
}
