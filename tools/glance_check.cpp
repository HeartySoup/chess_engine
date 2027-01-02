// The board is changed in one place, and the best move may no longer be the best
// (clues.h). Most of these changes do nothing, so there's a short look first. How
// short can it be, now that the neural network judges the positions?
//
//   glance_check GAMES FROM TO     one position of each game
//
// For each change, one line: game, and how far the best move is ahead of the others
// (points) after looks of these sizes, 0 being the network's opinion alone:
//   0 500 2000 8000 40000 600000
// The last one is the truth here. It's only asked (or else it says 9) if one of the
// others leaves less than 0.04 of the lead.

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "clues.h"
#include "line_words.h"
#include "movegen.h"
#include "network.h"
#include "notation.h"
#include "play_out.h"
#include "review.h"
#include "search.h"
#include "tt.h"

int main(int argc, char** argv) {
    init_attack_tables();
    if (argc < 4) { std::printf("glance_check GAMES FROM TO\n"); return 1; }
    std::vector<std::string> games;
    std::ifstream in(argv[1]);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    const std::size_t to = std::min<std::size_t>(games.size(), std::strtoul(argv[3], nullptr, 10));
    std::atomic<std::size_t> next{std::strtoul(argv[2], nullptr, 10)};
    std::mutex print;
    std::vector<std::thread> pool;
    for (int t = 0; t < 13; ++t) pool.emplace_back([&] {
        TranspositionTable tt(64), small(1);
        for (std::size_t g; (g = next++) < to;) {
            std::istringstream s(games[g]);
            std::vector<std::string> moves;
            std::string w, error;
            for (int i = 0; s >> w; ++i) if (i >= 3) moves.push_back(w);
            Board b;
            std::mt19937 r(unsigned(g) * 11 + 5);
            const int at = 12 + int(r() % 40);
            for (int i = 0; i < at && i < int(moves.size()); ++i) { const Move m = parse_san(b, moves[i], error); if (m.is_null()) break; b.make_move(m); }
            if (over(b)) continue;
            tt.clear();
            const auto lines = plan_lines(look(b, 4000000, 5, tt));
            if (lines.size() < 2 || lines[0].score.mateIn || std::abs(lines[0].score.cp) > 600) continue;
            // What a move is worth, in points for the side that plays it.
            const auto value = [&](const Board& on, Move m, int nodes) {
                Board a = on;
                a.make_move(m);
                if (over(a)) return a.in_check() ? 1.0 : 0.5;
                if (!nodes) return 1 - points_for_score(shown_score(network::evaluate(a) * 3 / 2, SearchOptions()));
                if (nodes < 40000) small.clear();
                const auto l = plan_lines(look(a, std::uint64_t(nodes), 1, nodes < 40000 ? small : tt));
                return l.empty() ? 0.5 : 1 - points(l[0].score);
            };
            // The two best moves that are clearly worse, as in ClueFinder.
            std::vector<Move> tried{lines[0].moves[0]};
            const double top = value(b, tried[0], 600000);
            bool best = true;
            for (std::size_t i = 1; i < lines.size() && tried.size() < 3 && best; ++i) {
                const double less = top - value(b, lines[i].moves[0], 600000);
                best = less > -ClueFinder::AHEAD;
                if (less >= ClueFinder::AHEAD) tried.push_back(lines[i].moves[0]);
            }
            if (!best || tried.size() < 2) continue;
            std::string out;
            for (const Change& c : board_changes(b, tried[0])) {
                const auto lead = [&](int nodes) {
                    double other = -1;
                    for (std::size_t i = 1; i < tried.size(); ++i) if (is_legal(c.b, tried[i])) other = std::max(other, value(c.b, tried[i], nodes));
                    return other < 0 ? 1.0 : value(c.b, tried[0], nodes) - other;
                };
                double least = 9;
                std::string row = std::to_string(g);
                char text[40];
                for (int nodes : { 0, 500, 2000, 8000, 40000 }) { const double l = lead(nodes); least = std::min(least, l); std::snprintf(text, sizeof text, "\t%.3f", l); row += text; }
                std::snprintf(text, sizeof text, "\t%.3f\n", least < 0.04 ? lead(600000) : 9.0);
                out += row + text;
            }
            const std::lock_guard hold(print);
            std::fputs(out.c_str(), stdout);
            std::fflush(stdout);
        }
    });
    for (std::thread& t : pool) t.join();
}
