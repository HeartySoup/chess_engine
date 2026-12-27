// How long does the recap have to look for its best move? It needs four lines,
// for the other moves it tells about, and that leaves less time for the best
// one. Takes positions from games between people, one of each, and asks
// Stockfish how good the move is that comes out.
//
//   best_move_check GAMES [--skip N] [--positions N] [--threads N]
//
//   four 12     four lines, 12 million nodes (as it was)
//   + one 12    ... and then only the best line, 12 million more
//   + one 36    ... and 24 million more
//   four 36     four lines, but 36 million nodes

#include <algorithm>
#include <atomic>
#include <cmath>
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
#include "line_words.h"
#include "notation.h"
#include "play_out.h"
#include "stockfish.h"

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    std::size_t skip = 0, most = 24;
    int threads = 10;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--skip") skip = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--positions") most = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--threads") threads = std::atoi(argv[++i]);
        else file = a;
    }
    std::vector<std::string> games;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) games.push_back(l);

    constexpr int WAYS = 4;
    constexpr const char* NAMES[WAYS] = {"four 12", "+ one 12", "+ one 36", "four 36"};
    int positions = 0, bad[WAYS] = {}, differs[WAYS] = {};
    double lost[WAYS] = {};
    std::atomic<std::size_t> next{skip};
    std::mutex print;
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back([&] {
        Stockfish sf;
        TranspositionTable tt(256);
        for (std::size_t g; (g = next++) < std::min(games.size(), skip + most);) {
            Board b;
            std::istringstream s(games[g]);
            std::vector<std::string> moves;
            std::string w, error;
            for (int i = 0; s >> w; ++i) if (i >= 3) moves.push_back(w);
            if (moves.size() < 20) continue;
            std::mt19937 r(unsigned(g) * 7 + 3);
            const std::size_t ply = std::min<std::size_t>(12 + r() % 50, moves.size() - 5);
            bool ok = true;
            for (std::size_t i = 0; i < ply && ok; ++i) {
                const Move m = parse_san(b, moves[i], error);
                ok = !m.is_null();
                if (ok) b.make_move(m);
            }
            if (!ok || over(b)) continue;
            Move found[WAYS];
            const auto best = [&](int nodes, int lines) { return plan_lines(look(b, nodes, lines, tt))[0].moves[0]; };
            tt.clear();
            found[0] = best(12000000, 4);
            found[1] = best(12000000, 1);
            found[2] = best(24000000, 1);
            tt.clear();
            found[3] = best(36000000, 4);
            sf.forget();
            const std::vector<PlanLine> theirs = sf.look(b, 4000000, 1);
            if (theirs.empty()) continue;
            double value[WAYS], top = points(theirs[0].score);
            for (int i = 0; i < WAYS; ++i) {
                bool again = false;
                for (int j = 0; j < i && !again; ++j) if (found[j] == found[i]) value[i] = value[j], again = true;
                if (again) continue;
                Board after = b;
                after.make_move(found[i]);
                if (over(after)) { value[i] = after.in_check() ? 1 : 0.5; }
                else value[i] = points(flipped(sf.look(after, 3000000, 1)[0].score));
                top = std::max(top, value[i]);
            }
            const std::lock_guard lock(print);
            ++positions;
            std::string text;
            for (int i = 0; i < WAYS; ++i) {
                lost[i] += top - value[i], bad[i] += top - value[i] > 0.04, differs[i] += found[i] != found[0];
                char piece[60];
                std::snprintf(piece, sizeof piece, "  %-7s %.3f", to_san(b, found[i]).c_str(), top - value[i]);
                text += piece;
            }
            if (std::any_of(found, found + WAYS, [&](Move m) { return m != found[0]; })) std::printf("%s %s\n", b.fen().c_str(), text.c_str()), std::fflush(stdout);
        }
    });
    for (std::thread& t : pool) t.join();
    std::printf("\n%d positions\n", positions);
    for (int i = 0; i < WAYS; ++i) std::printf("  %-9s not good %5.1f%%   lost on average %.4f points   another move than the first in %d\n", NAMES[i], 100.0 * bad[i] / std::max(1, positions), lost[i] / std::max(1, positions), differs[i]);
}
