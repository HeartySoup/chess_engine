// Which of the things on the board (sights.h) matter? Counted in Stockfish's
// lines: how often does the side to move do something about such a thing within
// its next moves, and how often would it by chance, playing any legal moves?
//
//   sights_check POSITIONS [FIRST LAST [LINES]]
//
// POSITIONS: "game <tab> score <tab> fen <tab> moves" (finder_check collect).
// FIRST, LAST: only games with these numbers. LINES: so many positions are
// also looked at by our own engine. Then: of what its line uses, how much does
// Stockfish's use, and of what it doesn't use?
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>

#include "bitboard.h"
#include "movegen.h"
#include "notation.h"
#include "search.h"
#include "sights.h"
#include "tt.h"

int main(int argc, char** argv) {
    if (argc < 2) { std::printf("sights_check POSITIONS [FIRST LAST [LINES]]\n"); return 1; }
    init_attack_tables();
    const int first = argc > 3 ? std::atoi(argv[2]) : 0, last = argc > 3 ? std::atoi(argv[3]) : 1 << 30;
    const std::size_t looks = argc > 4 ? std::atoi(argv[4]) : 0;
    struct Case { Board b; std::vector<Move> line; };
    std::vector<Case> all;
    std::ifstream in(argv[1]);
    for (std::string l; std::getline(in, l);) {
        std::istringstream words(l);
        std::string game, cp, fen, m;
        std::getline(words, game, '\t'), std::getline(words, cp, '\t'), std::getline(words, fen, '\t');
        const int g = std::atoi(game.c_str());
        Case c;
        if (g < first || g > last || std::abs(std::atoi(cp.c_str())) > 400 || !c.b.set_fen(fen) || c.b.in_check()) continue;
        Board at = c.b;
        while (words >> m) { const Move x = parse_uci(at, m); if (x.is_null()) break; c.line.push_back(x), at.make_move(x); }
        if (c.line.size() >= 7) all.push_back(std::move(c));
    }
    std::shuffle(all.begin(), all.end(), std::mt19937(7));
    struct Count { double n = 0, line = 0, chance = 0, now = 0, any = 0; };
    std::map<int, Count> counts;  // by kind, twice: for "you" and against
    double seen = 0;
    int agree[2][2] = {};  // [our line uses it][Stockfish's does]
    std::map<int, std::pair<int, int>> by_kind;
    std::mutex lock;
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 11; ++t) threads.emplace_back([&] {
        TranspositionTable tt(16);
        for (std::size_t i; (i = next++) < all.size();) {
            const Case& c = all[i];
            const Color us = c.b.side_to_move();
            std::vector<Sight> sights = sights_of(c.b, us), ours;
            MoveList legal;
            generate_legal_moves(c.b, legal);
            std::vector<Count> added;
            std::vector<Sight> linked = sights;
            for (Sight& s : linked) {
                std::vector<Sight> one{s};
                link_sights(c.b, c.line, one);
                s = one[0];
                Count n;
                double p = 0;
                for (const Move m : legal) p += uses(c.b, m, s);
                p /= double(legal.size());
                n.n = 1, n.line = s.when >= 0, n.now = s.when == 0, n.any = p, n.chance = 1 - std::pow(1 - p, SIGHT_MOVES);
                added.push_back(n);
            }
            if (i < looks) {
                tt.clear();
                SearchLimits limits;
                limits.nodes = 1000000;
                std::atomic<bool> stop{false};
                SearchReport r{};
                search(c.b, limits, SearchOptions{}, tt, stop, [&](const SearchReport& x) { r = x; });
                for (const Sight& s : sights) { ours.push_back(s); std::vector<Sight> one{s}; link_sights(c.b, r.pv, one); ours.back() = one[0]; }
            }
            const std::lock_guard guard(lock);
            seen += double(sights.size());
            for (std::size_t k = 0; k < linked.size(); ++k) {
                Count& to = counts[int(linked[k].kind) * 2 + (linked[k].good != us)];
                to.n += 1, to.line += added[k].line, to.now += added[k].now, to.any += added[k].any, to.chance += added[k].chance;
            }
            for (std::size_t k = 0; k < ours.size(); ++k) {
                ++agree[ours[k].when >= 0][linked[k].when >= 0];
                if (ours[k].when >= 0) ++by_kind[int(ours[k].kind)].first, by_kind[int(ours[k].kind)].second += linked[k].when >= 0;
            }
        }
    });
    for (std::thread& t : threads) t.join();
    std::printf("%zu positions, %.1f things on each\n", all.size(), seen / double(all.size()));
    std::printf("%-16s %-7s %7s %7s | %6s %6s %5s | %6s %6s %5s\n", "", "helps", "n", "each", "line", "chance", "x", "now", "any", "x");
    for (const auto& [k, c] : counts)
        std::printf("%-16s %-7s %7.0f %7.2f | %5.1f%% %5.1f%% %5.2f | %5.1f%% %5.1f%% %5.2f\n", sight_name(Sight::Kind(k / 2)), k % 2 ? "them" : "you", c.n, c.n / double(all.size()), 100 * c.line / c.n, 100 * c.chance / c.n, c.line / std::max(1e-9, c.chance), 100 * c.now / c.n, 100 * c.any / c.n, c.now / std::max(1e-9, c.any));
    if (looks) {
        std::printf("used by our line: Stockfish's uses it, too, in %.1f%% of %d; not used by ours: %.1f%% of %d\n", 100.0 * agree[1][1] / (agree[1][0] + agree[1][1]), agree[1][0] + agree[1][1], 100.0 * agree[0][1] / (agree[0][0] + agree[0][1]), agree[0][0] + agree[0][1]);
        for (const auto& [k, n] : by_kind) std::printf("  %-16s %4d of %4d (%.0f%%)\n", sight_name(Sight::Kind(k)), n.second, n.first, 100.0 * n.second / n.first);
    }
}
