// Tests for the search. Prints "all checks passed", or each check that failed.
// Takes several minutes: the first part compares the search against plain
// minimax, which looks at every move and is very slow. "test_search quick"
// leaves most of that part out. "test_search part 2 8" does the second of 8
// parts of it: run all 8 at the same time to be done sooner. (Everything after
// the comparisons is in part 1.)

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "evaluate.h"
#include "movegen.h"
#include "network.h"
#include "notation.h"
#include "perft.h"
#include "search.h"

static int failures = 0;

// The table's entry for a key, or nullptr. (probe copies it out; one copy at a time is enough here.)
static const TTEntry* look(const TranspositionTable& t, Key key) {
    static TTEntry found;
    return t.probe(key, found) ? &found : nullptr;
}
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

// The search with every technique on, and with only the ones that never change the answer.
static const SearchOptions ALL_ON;
static const SearchOptions EVERYTHING = [] { SearchOptions o; o.continuationHistory = true; return o; }();  // the ones off by default too
static const SearchOptions EXACT = { .history = true, .pvs = true, .aspiration = true, .nullMove = false, .lmr = false,
                                     .reverseFutility = false, .futility = false, .lateMovePruning = false, .see = false, .iir = false,
                                     .correction = false, .singular = false, .betterReductions = false, .quietPruning = false };

// What the search is told at its leaves: the network's view from scratch (the search works it out
// step by step, so the comparisons below check that too), or the hand-written one without a network.
static int judge(const Board& b) {
    return network::ready() && !network::is_lopsided(b) ? std::clamp(network::evaluate(b) * EXACT.networkScale / 100, -MATE_BOUND + 1, MATE_BOUND - 1) : evaluate(b);
}

// ---- Plain minimax: the engine's rules, but no pruning, no ordering, no table ----
static long long refNodes = 0;
static long long REF_BUDGET = 3'000'000;  // positions the reference may visit before giving up
static bool is_noisy(Move m) { return m.is_capture() || m.flag() == QUEEN_PROMO; }

static int ref_qsearch(Board& b, int ply) {
    if (++refNodes > REF_BUDGET) return 0;
    if (b.is_insufficient_material()) return 0;
    if (ply >= MAX_PLY - 1) return judge(b);
    const bool inCheck = b.in_check();
    int best = inCheck ? -INFINITE_SCORE : judge(b);
    MoveList all; generate_legal_moves(b, all);
    if (inCheck && all.size() == 0) return -MATE_SCORE + ply;
    for (Move m : all) {
        if (!inCheck && !is_noisy(m)) continue;
        b.make_move(m); const int s = -ref_qsearch(b, ply + 1); b.undo_move();
        best = std::max(best, s);
    }
    return best;
}

// The same capture search with alpha-beta, written separately from the engine's. Used at the
// leaves of the deeper comparisons so they stay affordable (it's checked itself at depth 1,
// against ref_qsearch above, which doesn't prune at all).
static bool useAbLeaves = false;
static int ab_qsearch(Board& b, int ply, int alpha, int beta) {
    if (++refNodes > REF_BUDGET) return 0;
    if (b.is_insufficient_material()) return 0;
    if (ply >= MAX_PLY - 1) return judge(b);
    const bool inCheck = b.in_check();
    int best = -INFINITE_SCORE;
    if (!inCheck) { best = judge(b); if (best >= beta) return best; if (best > alpha) alpha = best; }
    MoveList all; generate_legal_moves(b, all);
    if (inCheck && all.size() == 0) return -MATE_SCORE + ply;
    for (Move m : all) {
        if (!inCheck && !is_noisy(m)) continue;
        b.make_move(m); const int s = -ab_qsearch(b, ply + 1, -beta, -alpha); b.undo_move();
        if (s > best) { best = s; if (s > alpha) alpha = s; if (alpha >= beta) break; }
    }
    return best;
}

static int ref_negamax(Board& b, int depth, int ply) {
    const bool inCheck = b.in_check();
    if (inCheck) ++depth;
    if (depth <= 0) return useAbLeaves ? ab_qsearch(b, ply, -INFINITE_SCORE, INFINITE_SCORE) : ref_qsearch(b, ply);
    if (++refNodes > REF_BUDGET) return 0;
    if (ply > 0 && b.is_repetition(ply)) return 0;
    if (ply > 0 && b.is_insufficient_material()) return 0;
    if (ply >= MAX_PLY - 1) return judge(b);
    MoveList moves; generate_legal_moves(b, moves);
    if (moves.size() == 0) return inCheck ? -MATE_SCORE + ply : 0;
    if (ply > 0 && b.halfmove_clock() >= 100) return 0;
    int best = -INFINITE_SCORE;
    for (Move m : moves) { b.make_move(m); best = std::max(best, -ref_negamax(b, depth - 1, ply + 1)); b.undo_move(); }
    return best;
}

static bool legal_here(const Board& b, Move m) {
    MoveList l; generate_legal_moves(b, l);
    return std::find(l.begin(), l.end(), m) != l.end();
}

// Every reported line must be a series of legal moves (the table can extend it, so check).
static long linesChecked = 0;
static void check_line(const Board& root, const std::vector<Move>& line) {
    Board b = root; ++linesChecked;
    for (Move m : line) {
        if (!legal_here(b, m)) { std::printf("FAIL illegal move %s in a reported line from %s\n", m.to_uci().c_str(), root.fen().c_str()); ++failures; return; }
        b.make_move(m);
    }
}

static TranspositionTable noTable(0);
struct Result { Move best; SearchReport last{}; int reports = 0; };
static Result run(const Board& b, SearchLimits limits, const SearchOptions& options = ALL_ON, TranspositionTable& tt = noTable) {
    Result r; std::atomic<bool> stop{false};
    r.best = search(b, limits, options, tt, stop, [&](const SearchReport& rep) {
        r.last = rep; ++r.reports; check_line(b, rep.pv);
        for (const SearchLine& line : rep.others) check_line(b, line.pv);
    });
    return r;
}
static Result run_fen(const char* fen, int depth, const SearchOptions& options = ALL_ON, TranspositionTable& tt = noTable) {
    Board b; if (!b.set_fen(fen)) { std::printf("FAIL bad fen %s\n", fen); ++failures; }
    SearchLimits l; l.depth = depth;
    return run(b, l, options, tt);
}
static Board after(const char* fen, const char* uciMoves) {
    Board b; b.set_fen(fen);
    const std::string s(uciMoves); std::size_t pos = 0;
    while (pos < s.size()) {
        std::size_t space = s.find(' ', pos); if (space == std::string::npos) space = s.size();
        const std::string text = s.substr(pos, space - pos); pos = space + 1;
        if (text.empty()) continue;
        const Move m = parse_uci(b, text);
        if (m.is_null()) { std::printf("FAIL bad move %s\n", text.c_str()); ++failures; return b; }
        b.make_move(m);
    }
    return b;
}

// Without the table, and without the two selective techniques, the search's score must be
// exactly what plain minimax says, and its move must really score that.
static long compared = 0, skipped = 0, byDepth[5] = {};
static void compare_with_minimax(const Board& b, int depth) {
    SearchLimits l; l.depth = depth;
    const Result r = run(b, l, EXACT);
    if (r.reports == 0) return;   // no legal moves
    Board copy = b; refNodes = 0;
    const int ref = ref_negamax(copy, r.last.depth, 0);
    if (refNodes > REF_BUDGET) { ++skipped; return; }
    ++compared; ++byDepth[std::min(r.last.depth, 4)];
    if (shown_score(ref, EXACT) != r.last.score) { std::printf("FAIL minimax %d vs search %d at depth %d: %s\n", ref, r.last.score, r.last.depth, b.fen().c_str()); ++failures; }
    Board next = b; next.make_move(r.best); refNodes = 0;
    const int moveScore = -ref_negamax(next, r.last.depth - 1 + (b.in_check() ? 1 : 0), 1);  // (the root's check extension)
    if (refNodes <= REF_BUDGET && shown_score(moveScore, EXACT) != r.last.score) { std::printf("FAIL best move %s scores %d, search said %d: %s\n", r.best.to_uci().c_str(), moveScore, r.last.score, b.fen().c_str()); ++failures; }
}

// Several lines: they must be the moves that plain minimax scores highest, with exactly those
// scores, best first. (Moves with equal scores can come in any order.)
static void compare_lines_with_minimax(const Board& b, int depth, int lineCount) {
    SearchOptions o = EXACT; o.multiPv = lineCount;
    SearchLimits l; l.depth = depth;
    const Result r = run(b, l, o);
    MoveList moves; generate_legal_moves(b, moves);
    if (moves.size() == 0) { CHECK(r.reports == 0); return; }
    std::vector<SearchLine> lines{ { r.last.score, r.last.pv } };
    lines.insert(lines.end(), r.last.others.begin(), r.last.others.end());
    CHECK(int(lines.size()) == std::min(lineCount, moves.size())); CHECK(r.best == lines[0].pv[0]);

    std::vector<std::pair<int, Move>> all;
    refNodes = 0;
    for (Move m : moves) { Board next = b; next.make_move(m); all.push_back({ -ref_negamax(next, r.last.depth - 1 + (b.in_check() ? 1 : 0), 1), m }); }
    if (refNodes > REF_BUDGET) { ++skipped; return; }
    ++compared;
    std::stable_sort(all.begin(), all.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const Move m = lines[i].pv[0];
        const auto it = std::find_if(all.begin(), all.end(), [&](const auto& x) { return x.second == m; });
        if (lines[i].score != shown_score(all[i].first, EXACT) || shown_score(it->first, EXACT) != lines[i].score) {
            std::printf("FAIL line %d is %s %d, should score %d (that move scores %d): depth %d, %s\n", int(i + 1), m.to_uci().c_str(),
                        lines[i].score, all[i].first, it->first, depth, b.fen().c_str()); ++failures; }
        for (std::size_t j = 0; j < i; ++j) CHECK(lines[j].pv[0] != m);
    }
}

int main(int argc, char* argv[]) {
    const bool quick = argc > 1 && std::string(argv[1]) == "quick";
    std::size_t part = 0, parts = 1;  // which comparisons are ours: every parts-th
    if (argc > 3 && std::string(argv[1]) == "part") { part = std::size_t(std::atoi(argv[2]) - 1); parts = std::size_t(std::atoi(argv[3])); }
    const auto mine = [&](std::size_t i) { return i % parts == part; };
    init_attack_tables();

    // ---- 1. Exactness: the same scores as plain minimax ----
    for (const PerftCase& c : PERFT_SUITE) { Board b; b.set_fen(c.fen); for (int d = 1; d <= 2; ++d) compare_with_minimax(b, d); }
    std::srand(99);
    std::vector<Board> positions;
    for (int game = 0; game < 60; ++game) {
        // Realistic positions: 4 random opening moves, then the engine plays itself at depth 2.
        // (Each keeps its game history, so repetitions are part of the comparison too.)
        Board b;
        for (int p = 0; p < 4; ++p) { MoveList l; generate_legal_moves(b, l); b.make_move(l.moves[std::rand() % l.size()]); }
        for (int p = 0; p < 48; ++p) {
            if (p % 6 == 0) positions.push_back(b);
            SearchLimits l; l.depth = 2;
            const Result r = run(b, l, EXACT);
            if (r.best.is_null()) break;
            b.make_move(r.best);
        }
    }
    if (!quick) for (std::size_t i = 0; i < positions.size(); ++i) if (mine(i)) compare_with_minimax(positions[i], 1);
    std::printf("unpruned minimax, depth 1: %ld positions compared (%ld too big)\n", compared, skipped);
    std::fflush(stdout);
    useAbLeaves = true; compared = skipped = 0; REF_BUDGET = 40'000'000;
    for (std::size_t i = 0; i < (quick ? 10 : 150) && i < positions.size() && failures < 5; ++i) if (mine(i / 3)) compare_with_minimax(positions[i], 2 + int(i % 3));
    std::printf("no pruning in the main search: %ld positions compared (depth 2: %ld, 3: %ld, 4: %ld; %ld too big)\n",
                compared, byDepth[2], byDepth[3], byDepth[4], skipped);
    std::fflush(stdout);

    // The same for several lines at once, and for every move (300 is more than there ever are).
    compared = skipped = 0;
    for (std::size_t i = 0; i < positions.size() && i < 120 && failures < 5; ++i)
        if (mine(i / 12)) compare_lines_with_minimax(positions[i], 1 + int(i % 3), i % 4 == 0 ? 300 : 3);
    std::printf("several lines: %ld positions compared (%ld too big)\n", compared, skipped); CHECK(compared * long(parts) > 60);
    std::fflush(stdout);

    if (part > 0) { std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures); return failures != 0; }

    // The captures-only generator gives exactly the noisy ones of all legal moves, in the same order.
    for (const Board& b : positions) {
        MoveList all, noisy; generate_legal_moves(b, all); generate_legal_noisy_moves(b, noisy);
        int n = 0; bool same = true;
        for (Move m : all) if (is_noisy(m)) { same = same && n < noisy.size() && noisy.moves[n] == m; ++n; }
        CHECK(same && n == noisy.size());
    }

    // ---- 2. The transposition table on its own ----
    { TranspositionTable t(1);  // 1 MB = 65536 slots of 16 bytes
      CHECK(t.slots() == 65536); CHECK(t.megabytes() == 1);
      CHECK(look(t, 0) == nullptr);                 // an empty slot doesn't match key 0
      t.new_search();
      const Move m(E2, E4, DOUBLE_PAWN_PUSH);
      const Key k = 12345, other = 12345 + 65536;    // the same slot
      t.store(k, 5, 77, Bound::EXACT, m);
      const TTEntry* e = look(t, k);
      CHECK(e && e->score == 77 && e->depth == 5 && e->bound == Bound::EXACT && e->move == m);
      CHECK(look(t, other) == nullptr);              // same slot, different position
      t.store(other, 3, 10, Bound::LOWER, Move());   // shallower, same search: the deeper result stays
      CHECK(look(t, k) != nullptr); CHECK(look(t, other) == nullptr);
      t.store(other, 6, 10, Bound::LOWER, Move());   // deeper: replaces it
      CHECK(look(t, k) == nullptr); CHECK(look(t, other) != nullptr);
      t.new_search();
      t.store(k, 1, -5, Bound::UPPER, Move());       // a new search: even a shallow result replaces an old one
      e = look(t, k); CHECK(e && e->depth == 1 && e->score == -5);
      t.store(k, 2, 30, Bound::EXACT, m);
      t.new_search(); t.store(k, 3, -40, Bound::UPPER, Move());   // fails low: keeps the move it had
      e = look(t, k); CHECK(e && e->move == m && e->bound == Bound::UPPER && e->score == -40);
      t.store(~Key(0), 4, -30997, Bound::EXACT, m); e = look(t, ~Key(0)); CHECK(e && e->score == -30997);   // the last slot
      CHECK(t.hashfull() >= 0 && t.hashfull() <= 1000);
      t.clear(); CHECK(look(t, k) == nullptr);
      TranspositionTable off(0); off.store(1, 1, 1, Bound::EXACT, m); CHECK(look(off, 1) == nullptr); CHECK(off.hashfull() == 0);
      t.resize(2); CHECK(t.slots() == 131072); }

    // ---- 3. Mates: with and without the table, exact and with everything on ----
    for (int setting = 0; setting < 4; ++setting) {
        const SearchOptions& o = (setting & 1) ? ALL_ON : EXACT;
        TranspositionTable t((setting & 2) ? 16 : 0);
        { const Result r = run_fen("r1bqkb1r/pppp1ppp/2n2n2/4p2Q/2B1P3/8/PPPP1PPP/RNB1K1NR w KQkq - 4 4", 4, o, t);
          CHECK(r.best.to_uci() == "h5f7"); CHECK(r.last.score == MATE_SCORE - 1); }
        t.clear();
        { const Result r = run_fen("6k1/5ppp/8/8/8/8/8/R5K1 w - - 0 1", 4, o, t); CHECK(r.best.to_uci() == "a1a8"); CHECK(mate_in_moves(r.last.score) == 1); }
        t.clear();
        { const Result r = run_fen("7k/8/8/8/8/8/1R6/R5K1 w - - 0 1", 6, o, t); CHECK(r.last.score == MATE_SCORE - 3);
          CHECK(r.last.depth == 3); }                                             // stops as soon as the mate is certain
        t.clear();
        { const Result r = run_fen("r5k1/1r6/8/8/8/8/8/7K b - - 0 1", 6, o, t); CHECK(mate_in_moves(r.last.score) == 2); }
        t.clear();
        { const Result r = run_fen("7k/p7/5KQ1/8/8/8/8/8 b - - 0 1", 4, o, t); CHECK(r.last.score == -MATE_SCORE + 2); }
        { const Result r = run_fen("7k/6Q1/6K1/8/8/8/8/8 b - - 0 1", 4, o, t); CHECK(r.best.is_null()); CHECK(r.reports == 0); }  // checkmated
        { const Result r = run_fen("7k/8/6QK/8/8/8/8/8 b - - 0 1", 4, o, t); CHECK(r.best.is_null()); }                            // stalemated
    }
    // Mate distances survive a trip through the table.
    { TranspositionTable t(16); Board b; b.set_fen("7k/8/8/8/8/8/1R6/R5K1 w - - 0 1");
      SearchLimits l; l.depth = 6;
      const Result r1 = run(b, l, ALL_ON, t); CHECK(r1.last.score == MATE_SCORE - 3);
      const Result again = run(b, l, ALL_ON, t); CHECK(again.last.score == MATE_SCORE - 3);
      b.make_move(r1.best); l.depth = 4;
      const Result r2 = run(b, l, ALL_ON, t); CHECK(r2.last.score == -MATE_SCORE + 2); }
    // A longer mate, with everything on: two rooks against a lone king.
    { const Result r = run_fen("6k1/8/8/8/8/8/8/RR4K1 w - - 0 1", 10); CHECK(r.last.score > 0); CHECK(is_mate_score(r.last.score)); }

    // ---- 4. Material, quiescence, draws ----
    { TranspositionTable t;
      { const Result r = run_fen("4k3/8/8/3q4/8/8/8/3QK3 w - - 0 1", 3, ALL_ON, t); CHECK(r.best.to_uci() == "d1d5"); }   // take the queen
      { const Result r = run_fen("4k3/8/2p5/3p4/8/8/8/3QK3 w - - 0 1", 1, ALL_ON, t); CHECK(r.best.to_uci() != "d1d5"); } // d5 is defended
      { const Result r = run_fen("k7/8/1Q6/8/8/8/8/7K w - - 0 1", 4, ALL_ON, t);                                          // don't stalemate
        Board b; b.set_fen("k7/8/1Q6/8/8/8/8/7K w - - 0 1"); b.make_move(r.best); MoveList l; generate_legal_moves(b, l);
        CHECK(l.size() > 0 || b.in_check()); CHECK(r.last.score > 500); }
      { const Result r = run_fen("4k3/8/8/8/8/8/8/3QK3 w - - 99 80", 3, ALL_ON, t); CHECK(r.last.score == 0); }       // 50-move rule
      // Black is lost (a bishop and a pawn down) unless the king takes d4: bishop against king can't mate.
      { const Result r = run_fen("8/8/8/4k3/3P4/8/8/1B5K b - - 0 1", 6, ALL_ON, t); CHECK(r.best.to_uci() == "e5d4"); CHECK(r.last.score == 0); }
      { const Result r = run_fen("8/8/8/4k3/8/8/8/1B5K w - - 0 1", 4, ALL_ON, t); CHECK(r.last.score == 0); } }      // dead draw

    // ---- 5. Repetition ----
    const char* PERPETUAL = "rr3b1k/6np/8/6N1/8/8/P3q3/K7 w - - 0 1";   // White is far behind but can check forever: Nf7+ / Nh6+
    for (int setting = 0; setting < 2; ++setting) {
        TranspositionTable t(setting ? 16 : 0);
        const Result r = run_fen(PERPETUAL, 8, ALL_ON, t);
        CHECK(r.last.score == 0); CHECK(r.best.to_uci() == "g5f7");
        const Result shallow = run_fen(PERPETUAL, 1); CHECK(shallow.last.score < -2000);   // too shallow to see the repeat...
        if (setting) { const Result remembered = run_fen(PERPETUAL, 1, ALL_ON, t); CHECK(remembered.last.score == 0); }  // ...unless the table remembers
    }
    // The game so far counts: after Nf7+ Kg8 Nh6+ Kh8 twice, Nf7+ is the third time, a draw even at
    // depth 1. Seen only once before, it isn't a draw yet at depth 1.
    { const Board twice = after(PERPETUAL, "g5f7 h8g8 f7h6 g8h8 h6f7 h8g8 f7h6 g8h8");
      const Board once = after(PERPETUAL, "g5f7 h8g8 f7h6 g8h8");
      SearchLimits l; l.depth = 1;
      const Result r = run(twice, l); CHECK(r.last.score == 0); CHECK(r.best.to_uci() == "h6f7");
      const Result r1 = run(once, l); CHECK(r1.last.score < -2000); }

    // ---- 6. The table in real searches ----
    // Fine #70: only an engine with a table gets deep enough to find Kb1. A pawn ending, where
    // passing would be wrong (zugzwang), so null-move pruning stays out until a pawn promotes.
    { TranspositionTable t; const Result r = run_fen("8/k7/3p4/p2P1p2/P2P1P2/8/8/K7 w - - 0 1", 26, ALL_ON, t);
      std::printf("Fine #70 at depth %d: %s, %+d, %llu positions\n", r.last.depth, r.best.to_uci().c_str(), r.last.score, (unsigned long long)r.last.nodes);
      CHECK(r.best.to_uci() == "a1b1"); CHECK(r.last.score > 50);
      const Result shallow = run_fen("8/k7/3p4/p2P1p2/P2P1P2/8/8/K7 w - - 0 1", 12);   // too shallow for anyone to promote
      CHECK(shallow.last.stats.nullMoveCutoffs == 0); }
    { TranspositionTable t; Board b; SearchLimits l; l.depth = 8;
      const Result with = run(b, l, EXACT, t); const Result without = run(b, l, EXACT);
      std::printf("start position, depth 8, exact search: %llu positions with the table, %llu without\n",
                  (unsigned long long)with.last.nodes, (unsigned long long)without.last.nodes);
      CHECK(with.last.nodes < without.last.nodes); CHECK(with.last.stats.ttCutoffs > 0); CHECK(without.last.stats.ttCutoffs == 0);
      CHECK(with.last.hashfull > 0); CHECK(without.last.hashfull == 0);
      const Result again = run(b, l, EXACT, t);   // the second time, the table already knows
      CHECK(again.last.nodes * 20 < with.last.nodes); CHECK(again.best == with.best); CHECK(again.last.score == with.last.score); }
    { int same = 0, total = 0; TranspositionTable t;
      for (std::size_t i = 0; i < positions.size() && i < 120; ++i) {
          SearchLimits l; l.depth = 5; t.clear();
          const Result a = run(positions[i], l, EXACT, t), b = run(positions[i], l, EXACT);
          if (a.reports == 0) continue;
          ++total; same += (a.last.score == b.last.score);
      }
      std::printf("depth 5, with vs without the table: same score in %d of %d positions\n", same, total);
      CHECK(same * 10 >= total * 7); }

    // ---- 7. The new techniques ----
    // Each one does something, and only when it's switched on.
    { TranspositionTable t; Board b; b.set_fen(PERFT_SUITE[6].fen); SearchLimits l; l.depth = 9;
      const Result r = run(b, l, EVERYTHING, t);
      const SearchStats& s = r.last.stats;
      std::printf("everything on, depth 9: %llu positions; null-move cutoffs %llu, reduced %llu (re-searched %llu), aspiration fails %llu, "
                  "first-move cutoffs %.0f%%\n", (unsigned long long)r.last.nodes, (unsigned long long)s.nullMoveCutoffs,
                  (unsigned long long)s.reducedMoves, (unsigned long long)s.reSearches, (unsigned long long)s.aspirationFails,
                  100.0 * double(s.firstMoveCutoffs) / double(std::max<std::uint64_t>(1, s.cutoffs)));
      CHECK(s.nullMoveCutoffs > 0); CHECK(s.reducedMoves > 0); CHECK(s.reSearches > 0); CHECK(s.reSearches < s.reducedMoves);
      std::printf("   reverse futility %llu, futility %llu, late move pruning %llu, SEE %llu, IIR %llu\n",
                  (unsigned long long)s.reverseFutilityCutoffs, (unsigned long long)s.futilityPruned, (unsigned long long)s.lateMovesPruned,
                  (unsigned long long)s.seePruned, (unsigned long long)s.iirReductions);
      CHECK(s.reverseFutilityCutoffs > 0); CHECK(s.futilityPruned > 0); CHECK(s.lateMovesPruned > 0); CHECK(s.seePruned > 0); CHECK(s.iirReductions > 0);
      CHECK(s.firstMoveCutoffs * 10 > s.cutoffs * 8);   // over 80% of cutoffs from the first move tried
      t.clear();
      const Result off = run(b, l, EXACT, t);
      CHECK(off.last.stats.nullMoveCutoffs == 0); CHECK(off.last.stats.reducedMoves == 0);
      CHECK(off.last.stats.reverseFutilityCutoffs + off.last.stats.futilityPruned + off.last.stats.lateMovesPruned
            + off.last.stats.seePruned + off.last.stats.iirReductions == 0);
      std::printf("exact search, depth 9: %llu positions\n", (unsigned long long)off.last.nodes);
      CHECK(r.last.nodes * 3 < off.last.nodes); }
    // History and PVS change the work done but never the answer: without the table (which can
    // change scores a little, depending on what it happens to remember), plain alpha-beta, with
    // history, and with PVS must all find exactly the same score. (Whether history *saves* work
    // in one position is a matter of luck: what it's worth shows in matches, not here.)
    { Board b; b.set_fen(PERFT_SUITE[1].fen); SearchLimits l; l.depth = 5;
      SearchOptions none{ false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false };
      const Result base = run(b, l, none);
      SearchOptions h = none; h.history = true; const Result withHistory = run(b, l, h);
      SearchOptions p = none; p.pvs = true; const Result withPvs = run(b, l, p);
      std::printf("kiwipete depth 5, no table: plain alpha-beta %llu positions, with history %llu, with PVS %llu\n",
                  (unsigned long long)base.last.nodes, (unsigned long long)withHistory.last.nodes,
                  (unsigned long long)withPvs.last.nodes);
      CHECK(withHistory.last.score == base.last.score); CHECK(withHistory.last.nodes != base.last.nodes);
      CHECK(withPvs.last.score == base.last.score); CHECK(withPvs.last.nodes != base.last.nodes); }

    // ---- 7b. Static exchange evaluation ----
    { const auto see = [](const char* fen, const char* move, int threshold) {
          Board b; b.set_fen(fen); MoveList moves; generate_legal_moves(b, moves);
          for (Move m : moves) if (m.to_uci() == move) return see_at_least(b, m, threshold);
          std::printf("FAIL no move %s in %s\n", move, fen); ++failures; return false; };
      const char* pawnTakesKnight = "4k3/8/4p3/3n4/4P3/8/8/4K3 w - - 0 1";   // exd5 exd5: 300 - 100
      CHECK(see(pawnTakesKnight, "e4d5", 200)); CHECK(!see(pawnTakesKnight, "e4d5", 201));
      const char* queenTakesPawn = "4k3/8/2p5/3p4/8/8/8/3QK3 w - - 0 1";    // Qxd5 cxd5: 100 - 900
      CHECK(!see(queenTakesPawn, "d1d5", 0)); CHECK(see(queenTakesPawn, "d1d5", -800)); CHECK(!see(queenTakesPawn, "d1d5", -799));
      const char* rooksInARow = "3rk3/8/8/3p4/8/8/3R4/3RK3 w - - 0 1";      // the rook behind joins in
      CHECK(see(rooksInARow, "d2d5", 100)); CHECK(!see(rooksInARow, "d2d5", 101));
      const char* enPassant = "4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1";
      CHECK(see(enPassant, "e5d6", 100)); CHECK(!see(enPassant, "e5d6", 101));
      const char* kingDefends = "8/8/4k3/3p4/8/8/8/3RK3 w - - 0 1";        // Rxd5 Kxd5
      CHECK(!see(kingDefends, "d1d5", 0)); CHECK(see(kingDefends, "d1d5", -400));
      const char* kingCantTake = "8/8/4k3/3p4/8/8/3Q4/3RK3 w - - 0 1";      // the king can't take back: the queen guards
      CHECK(see(kingCantTake, "d2d5", 100)); CHECK(see("4k3/8/8/8/8/8/8/R3K3 w Q - 0 1", "e1c1", 0)); }

    // ---- 8. Limits ----
    { TranspositionTable t; Board b; SearchLimits l; l.moveTime = 500; const auto t0 = std::chrono::steady_clock::now();
      const Result r = run(b, l, ALL_ON, t);
      const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
      std::printf("movetime 500 took %lld ms, reached depth %d\n", ms, r.last.depth); CHECK(ms >= 300 && ms <= 600); CHECK(legal_here(b, r.best)); }
    { Board b; SearchLimits l; l.nodes = 200000; const Result r = run(b, l); CHECK(r.last.nodes <= 200000); CHECK(legal_here(b, r.best)); }
    { TranspositionTable t; Board b; SearchLimits l; l.infinite = true; std::atomic<bool> stop{false}; Move best;
      std::thread th([&] { best = search(b, l, ALL_ON, t, stop, [](const SearchReport&) {}); });
      std::this_thread::sleep_for(std::chrono::milliseconds(300));
      const auto t0 = std::chrono::steady_clock::now(); stop = true; th.join();
      const long long lag = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
      std::printf("infinite search answered %lld ms after stop\n", lag); CHECK(lag < 50); CHECK(legal_here(b, best)); }

    // ---- 8b. Several threads ----
    // They must give sensible answers that follow the same rules, stop in time, and count
    // everybody's positions. (Which move they pick can vary from run to run.)
    { SearchOptions four = ALL_ON; four.threads = 4;
      TranspositionTable t; Board b; b.set_fen(PERFT_SUITE[1].fen); SearchLimits l; l.depth = 10;
      const Result one = run(b, l, ALL_ON, t); t.clear();
      const Result r = run(b, l, four, t);
      std::printf("4 threads, kiwipete depth 10: %llu positions (1 thread: %llu), score %+d (1 thread: %+d)\n",
                  (unsigned long long)r.last.nodes, (unsigned long long)one.last.nodes, r.last.score, one.last.score);
      CHECK(r.last.depth == 10); CHECK(legal_here(b, r.best)); CHECK(std::abs(r.last.score - one.last.score) < 150);
      CHECK(r.last.nodes > one.last.nodes / 2);   // the helpers' positions are counted too
      const Result mate = run_fen("7k/8/8/8/8/8/1R6/R5K1 w - - 0 1", 8, four, t); CHECK(mate.last.score == MATE_SCORE - 3);
      const Result mated = run_fen("7k/6Q1/6K1/8/8/8/8/8 b - - 0 1", 4, four, t); CHECK(mated.best.is_null());
      SearchLimits timed; timed.moveTime = 300; const auto t0 = std::chrono::steady_clock::now();
      const Result fast = run(Board(), timed, four, t);
      const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
      t.clear(); const Result slow = run(Board(), timed, ALL_ON, t);
      std::printf("4 threads, movetime 300 took %lld ms, reached depth %d, %llu positions (1 thread: depth %d, %llu)\n", ms, fast.last.depth,
                  (unsigned long long)fast.last.nodes, slow.last.depth, (unsigned long long)slow.last.nodes);
      CHECK(ms >= 200 && ms <= 400);
      if (std::thread::hardware_concurrency() >= 4) CHECK(fast.last.nodes > slow.last.nodes * 3 / 2);  // 4 threads, so far more positions
      SearchLimits forever; forever.infinite = true; std::atomic<bool> stop{false}; Move best; Board start;
      std::thread th([&] { best = search(start, forever, four, t, stop, [](const SearchReport&) {}); });
      std::this_thread::sleep_for(std::chrono::milliseconds(300));
      const auto t1 = std::chrono::steady_clock::now(); stop = true; th.join();
      const long long lag = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t1).count();
      CHECK(lag < 50); CHECK(legal_here(start, best));
      SearchOptions twoLines = four; twoLines.multiPv = 2;
      const Result lines = run(b, l, twoLines, t); CHECK(lines.last.others.size() == 1); CHECK(lines.last.others[0].pv[0] != lines.best); }

    // ---- 9. Several lines, with everything on ----
    { TranspositionTable t; Board b; SearchLimits l; l.depth = 9; SearchOptions o; o.multiPv = 4;
      std::atomic<bool> stop{false}; int reports = 0;
      const Move best = search(b, l, o, t, stop, [&](const SearchReport& r) {
          ++reports; CHECK(r.others.size() == 3);
          int last = r.score;
          for (const SearchLine& line : r.others) { CHECK(line.score <= last); last = line.score; } });
      CHECK(reports == 9); CHECK(legal_here(b, best)); }
    // The table must remember the best move and its score, not the second or third best's. (Here
    // taking the queen is the best move by far, at any depth.)
    { TranspositionTable t; Board b; b.set_fen("4k3/8/8/3q4/8/8/8/3QK3 w - - 0 1"); SearchLimits l; l.depth = 6;
      SearchOptions o; o.multiPv = 3; std::atomic<bool> stop{false};
      const Move best = search(b, l, o, t, stop, [&](const SearchReport& r) {
          const TTEntry* e = look(t, b.key());
          CHECK(e && e->move == r.pv[0] && shown_score(e->score, ALL_ON) == r.score && e->depth == r.depth && e->bound == Bound::EXACT); });
      CHECK(best.to_uci() == "d1d5"); }
    // It stops early only when every line is a certain mate, and has as many lines as there are moves.
    { SearchOptions o; o.multiPv = 2;
      const Result r = run_fen("6k1/5ppp/8/8/8/8/8/R5K1 w - - 0 1", 6, o); CHECK(r.best.to_uci() == "a1a8");
      CHECK(mate_in_moves(r.last.score) == 1); CHECK(r.last.depth == 6); CHECK(!is_mate_score(r.last.others[0].score));
      const Result one = run_fen("7k/5K2/8/8/8/8/P7/8 b - - 0 1", 4, o); CHECK(one.reports > 0); CHECK(one.last.others.empty());   // only Kh7
      const Result mated = run_fen("7k/6Q1/6K1/8/8/8/8/8 b - - 0 1", 4, o); CHECK(mated.best.is_null()); }
    { const Result r = run_fen(START_FEN, 0); CHECK(r.last.depth == 1); CHECK(!r.best.is_null()); }   // depth 0: at least one

    std::printf("%ld reported lines checked for legality\n", linesChecked);
    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}
