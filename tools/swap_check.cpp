// Which trades help whom, and why? For positions from games between people, one
// pair of pieces is taken off the board at a time, and Stockfish (and our engine)
// say who gains by it. Next to it stands what each side has and the other hasn't
// (imbalance.h), so that rules like "with the better development, keep the
// pieces on" can be tested instead of believed. tools/swap_rules.py reads it.
//
//   swap_check GAMES FROM TO NODES > OUT     one position of each game
//   swap_check GAMES FROM TO judge           what the app would say (swaps.h), and is it so?
//   swap_check GAMES FROM TO strengths       does Stockfish use the same strengths as our line?
//                                            Also (judge): is material the reason, if it's told? With
//                                            the extra piece gone the trade should matter less.
//
// A line: game, fen, the pair ("QQ", "BN"), its squares, moves until they meet,
// points before and after (Stockfish), the same (ours), then name=worth for all
// that is seen, positive if the side to move has it.

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "balance_story.h"
#include "bitboard.h"
#include "dream.h"
#include "king_view.h"
#include "line_words.h"
#include "movegen.h"
#include "notation.h"
#include "patterns.h"
#include "play_out.h"
#include "recap.h"
#include "review.h"
#include "squares.h"
#include "stockfish.h"
#include "swaps.h"
#include "tt.h"
#include "words.h"

namespace {
int count_of(Bitboard b) { return std::popcount(b); }
bool is_light(Square s) { return (file_of(s) + rank_of(s)) % 2 != 0; }

// A position of that game, or none.
std::optional<Board> position_of(const std::string& game, std::size_t g) {
    std::istringstream s(game);
    std::vector<std::string> moves;
    std::string w, error;
    for (int i = 0; s >> w; ++i) if (i >= 3) moves.push_back(w);
    std::mt19937 r(unsigned(g) * 31 + 7);
    const std::size_t ply = 14 + r() % 60;
    if (ply + 4 >= moves.size()) return std::nullopt;
    Board b;
    for (std::size_t i = 0; i < ply; ++i) { const Move m = parse_san(b, moves[i], error); if (m.is_null()) return std::nullopt; b.make_move(m); }
    if (over(b) || b.in_check()) return std::nullopt;
    return b;
}
// The strengths of both sides: does our line do something with one of them, or
// against it, and when? And does Stockfish's line then, too?
void strengths(const std::vector<std::string>& games, std::size_t from, std::size_t to) {
    constexpr int LATEST = 4;
    int n[2][LATEST + 1] = {}, is[2][LATEST + 1] = {};
    std::atomic<std::size_t> next{from};
    std::mutex lock;
    std::vector<std::thread> pool;
    // The own move that does it first (0: the best move), or LATEST.
    const auto when = [](const Board& b, const std::vector<Move>& line, const Imbalance& i) {
        for (int k = 0; k < LATEST && 2 * std::size_t(k) < line.size(); ++k) {
            const Board at = played(b, {line.begin(), line.begin() + 2 * k});
            if (k) {
                const Balance now = balance_of(at);
                if (std::none_of(now.all.begin(), now.all.end(), [&](const Imbalance& o) { return o.kind == i.kind && o.good == i.good; })) return LATEST;
            }
            if (!use_of(at, {line.begin() + 2 * k, line.end()}, i).use.empty()) return std::min(LATEST - 1, k + use_of(at, {line.begin() + 2 * k, line.end()}, i).when);
        }
        return LATEST;
    };
    for (int t = 0; t < 11; ++t) pool.emplace_back([&] {
        Stockfish sf;
        TranspositionTable tt(64);
        for (std::size_t g; (g = next++) < to;) {
            const auto b = position_of(games[g], g);
            if (!b) continue;
            tt.clear();
            const auto line = plan_lines(look(*b, 2000000, 1, tt));
            if (line.empty() || line[0].moves.size() < 7 || line[0].score.mateIn || std::abs(line[0].score.cp) > 500) continue;
            BalanceStudent student(*b, line[0].moves, line[0].score);
            while (!student.done()) student.answer(plan_lines(look(student.position(), student.nodes() / 2, 1, tt)));
            if (!student.result().first.empty()) continue;
            sf.forget();
            const auto theirs = sf.look(*b, 1000000);
            if (theirs.empty() || theirs[0].moves.size() < 7) continue;
            for (const BalanceStory::Reason& r : student.result().reasons) {
                const int own = r.what.good == b->side_to_move(), k = when(*b, line[0].moves, r.what);
                const bool also = when(*b, theirs[0].moves, r.what) < LATEST;
                const std::lock_guard hold(lock);
                ++n[own][k], is[own][k] += also;
            }
        }
    });
    for (std::thread& t : pool) t.join();
    for (const int own : {1, 0}) for (int k = 0; k <= LATEST; ++k)
        std::printf("%-22s %s: %4d, Stockfish's line within four moves, too, in %3d%%\n", own ? "an own strength" : "one of the other side", k == LATEST ? "our line does nothing  " : ("our own move number " + std::to_string(k + 1) + "  ").c_str(), n[own][k], 100 * is[own][k] / std::max(1, n[own][k]));
}

void judge(const std::vector<std::string>& games, std::size_t from, std::size_t to) {
    struct Count { int n = 0, same = 0, much = 0; };
    std::map<std::string, Count> by;
    int positions = 0, with = 0, tried = 0, less = 0;
    std::atomic<std::size_t> next{from};
    std::mutex lock;
    std::vector<std::thread> pool;
    for (int t = 0; t < 11; ++t) pool.emplace_back([&] {
        Stockfish sf;
        TranspositionTable tt(64);
        for (std::size_t g; (g = next++) < to;) {
            const auto b = position_of(games[g], g);
            if (!b) continue;
            tt.clear();
            const auto line = plan_lines(look(*b, 1000000, 1, tt));
            if (line.empty() || line[0].moves.empty() || line[0].score.mateIn || std::abs(line[0].score.cp) > 500) continue;
            const Move best = line[0].moves[0];
            const bool takes = best.is_capture();
            SwapStudent student(*b);
            while (!student.done()) student.answer(plan_lines(look(student.position(), student.nodes(), 1, tt)));
            sf.forget();
            double now = -1;
            std::string out;
            bool any = false;
            for (const Swap& s : student.result()) {
                const SwapWords w = swap_words(*b, s);
                if (now < 0) now = points(sf.look(*b, 600000)[0].score);
                const double gain = points(sf.look(s.after, 600000)[0].score) - now;
                const bool same = gain * s.gain > 0, much = (s.gain > 0 ? gain : -gain) >= 0.03;
                const std::lock_guard hold(lock);
                const auto count = [&](const std::string& k) { Count& c = by[k]; ++c.n, c.same += same, c.much += much; };
                count(w.name.empty() ? "no reason" : takes ? "told, the best move takes something" : "told, quiet move");
                if (w.name.empty()) continue;
                any = true;
                constexpr const char* KINDS[] = {"king", "queen", "rooks", "room", "space", "material", "development", "pair", "post", "bad", "color", "aimed", "passer"};
                count(std::string("because of ") + KINDS[w.because[0].kind] + (s.gain > 0 ? ", trade" : ", keep"));
                out += "  " + w.name + ": " + w.text + "   [ours " + std::to_string(int(100 * s.gain)) + ", Stockfish " + std::to_string(int(100 * gain)) + "]\n";
            }
            for (const Swap& s : student.result()) {
                const SwapWords w = swap_words(*b, s);
                if (w.because.empty() || w.because[0].kind != SwapReason::MATERIAL) continue;
                const auto o = evened(*b, s);
                if (!o) continue;
                for (const Swap& x : swaps_of(*o)) {
                    if (x.own != s.own || x.theirs != s.theirs) continue;
                    const double gain = points(sf.look(x.after, 400000)[0].score) - points(sf.look(*o, 400000)[0].score);
                    const std::lock_guard hold(lock);
                    ++tried, less += (s.gain > 0 ? gain : -gain) < std::abs(s.gain) / 2;
                }
            }
            const std::lock_guard hold(lock);
            ++positions, with += any;
            if (any) std::printf("%s  best %s (%d)\n%s", b->fen().c_str(), move_text(*b, best).c_str(), line[0].score.cp, out.c_str());
        }
    });
    for (std::thread& t : pool) t.join();
    std::printf("\n%d positions, %d with a trade to talk about (%d%%)\n", positions, with, 100 * with / std::max(1, positions));
    for (const auto& [k, c] : by) std::printf("  %-42s %4d, Stockfish the same way %3d%%, by 0.03 or more %3d%%\n", k.c_str(), c.n, 100 * c.same / c.n, 100 * c.much / c.n);
    std::printf("  material is told as the reason: with even material the trade counts less than half in %d of %d\n", less, tried);
}
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    if (argc < 5) { std::printf("swap_check GAMES FROM TO NODES\n"); return 1; }
    std::vector<std::string> games;
    std::ifstream in(argv[1]);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    const std::size_t to = std::min<std::size_t>(games.size(), std::strtoul(argv[3], nullptr, 10));
    if (argv[4] == std::string("judge")) return judge(games, std::strtoul(argv[2], nullptr, 10), to), 0;
    if (argv[4] == std::string("strengths")) return strengths(games, std::strtoul(argv[2], nullptr, 10), to), 0;
    const int nodes = std::atoi(argv[4]);
    std::atomic<std::size_t> next{std::strtoul(argv[2], nullptr, 10)};
    std::mutex lock;
    std::vector<std::thread> pool;
    for (int t = 0; t < 11; ++t) pool.emplace_back([&] {
        Stockfish sf;
        TranspositionTable tt(32);
        for (std::size_t g; (g = next++) < to;) {
            const auto position = position_of(games[g], g);
            if (!position) continue;
            const Board& b = *position;
            const Color us = b.side_to_move(), them = opposite(us);
            sf.forget();
            const auto now = sf.look(b, std::uint64_t(nodes) * 2);
            // (An exchange that is under way says nothing about the pieces.)
            if (now.empty() || now[0].score.mateIn || now[0].moves.empty() || now[0].moves[0].is_capture()) continue;
            const double before = points(now[0].score);
            if (before < 0.06 || before > 0.94) continue;
            tt.clear();
            const auto ours = plan_lines(look(b, nodes * 2, 1, tt));
            if (ours.empty()) continue;
            std::ostringstream seen;
            for (const Imbalance& i : balance_of(b).all) seen << ' ' << imbalance_name(i.kind) << '=' << (i.good == us ? "" : "-") << int(i.worth + 0.5);
            const auto more = [&](const char* name, int n) { if (n) seen << ' ' << name << '=' << n; };
            const auto sum = [&](Color c) { return count_of(b.pieces(c, PAWN)) + 3 * count_of(b.pieces(c, KNIGHT) | b.pieces(c, BISHOP)) + 5 * count_of(b.pieces(c, ROOK)) + 9 * count_of(b.pieces(c, QUEEN)); };
            const auto big = [&](Color c) { return count_of(b.pieces(c) & ~b.pieces(PAWN)); };
            more("lead", sum(us) - sum(them));
            more("pieces", big(us) - big(them));
            more("aimed", count_of(aimed_at(b, them)) - count_of(aimed_at(b, us)));
            more("exposed", int(king_view(b, them).weight - king_view(b, us).weight));
            const Terms a = terms_of(b, us), o = terms_of(b, them);
            more("room", int(a[terms::ROOK_ROOM] + a[terms::MINOR_ROOM] + a[terms::QUEEN_ROOM] - o[terms::ROOK_ROOM] - o[terms::MINOR_ROOM] - o[terms::QUEEN_ROOM]));
            more("out", int(a[terms::DEVELOPED] - o[terms::DEVELOPED]));
            more("passers", count_of(passed_pawns(b, us)) - count_of(passed_pawns(b, them)));
            more("weakpawns", count_of(weak_pawns(b, them)) - count_of(weak_pawns(b, us)));
            more("score", now[0].score.cp);
            more("phase", b.game_phase());
            std::ostringstream out;
            // Of each kind the pair that is closest to being traded.
            for (const PieceType x : {QUEEN, ROOK, BISHOP, KNIGHT}) for (const PieceType y : {QUEEN, ROOK, BISHOP, KNIGHT}) {
                if (x != y && !((x == BISHOP || x == KNIGHT) && (y == BISHOP || y == KNIGHT))) continue;
                Dream d;
                d.kind = Dream::TRADE, d.piece = x, d.steps = 99;
                for (Bitboard p = b.pieces(us, x); p;) {
                    const Square from = pop_lsb(p);
                    for (Bitboard q = b.pieces(them, y); q;) {
                        const Square at = pop_lsb(q);
                        // (Bishops of different colors never meet.)
                        if (x == BISHOP && y == BISHOP && is_light(from) != is_light(at)) continue;
                        if (const int n = meet_in(b, from, at); n < d.steps) d.from = from, d.to = at, d.steps = n;
                    }
                }
                if (d.from == NO_SQUARE) continue;
                const auto then = dreamed(b, d);
                if (!then || then->in_check() || over(*then)) continue;
                bool hangs = false;
                for (const Color c : {WHITE, BLACK}) if (loose_pieces(*then, c) & ~loose_pieces(b, c)) hangs = true;
                const auto after = sf.look(*then, nodes);
                tt.clear();
                const auto mine = plan_lines(look(*then, nodes, 1, tt));
                if (after.empty() || mine.empty()) continue;
                char text[300];
                std::snprintf(text, sizeof text, "%zu\t%s\t%c%c\t%s%s\t%d\t%.4f\t%.4f\t%.4f\t%.4f\t", g, b.fen().c_str(), "PNBRQK"[int(x)], "PNBRQK"[int(y)], square_to_string(d.from).c_str(), square_to_string(d.to).c_str(), d.steps, before, points(after[0].score), points(ours[0].score), points(mine[0].score));
                out << text << (hangs ? "hangs=1" : "calm=1") << seen.str();
                for (const DreamFact& f : dream_facts(b, d)) out << " f" << int(f.kind) << '=' << int(f.amount);
                out << '\n';
            }
            const std::lock_guard hold(lock);
            std::fputs(out.str().c_str(), stdout);
        }
    });
    for (std::thread& t : pool) t.join();
}
