// The wishes of src/dream.h that are told: what does Stockfish say about them?
//
//   dream_check games.txt [--skip n] [--seconds n] [--threads n] [--show]
//
//   worth     the wish come true is better (0.01 points or more) than not having
//             it; for a trade: it goes the way that is said (0.02 or more)
//   no loss   the line that gets there costs no more than 0.05 points
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>

#include "bitboard.h"
#include "dream.h"
#include "line_words.h"
#include "movegen.h"
#include "notation.h"
#include "play_out.h"
#include "stockfish.h"
#include "vision.h"

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    std::size_t skip = 0;
    int seconds = 60, threads = 11;
    bool show = false, rows = false;  // rows: numbers of each, also of those without a reason, for choosing the limits
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--skip") skip = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--seconds") seconds = std::atoi(argv[++i]);
        else if (a == "--threads") threads = std::atoi(argv[++i]);
        else if (a == "--show") show = true;
        else if (a == "--rows") rows = true;
        else file = a;
    }
    std::vector<std::string> games;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    std::atomic<std::size_t> next{skip}, last{skip};
    std::mutex print;
    int positions = 0, calm = 0;
    // By kind: a piece or pawn, the same but only fair, a trade to look for, one
    // to avoid; and then: at once, or after forced moves.
    int all[4][2] = {}, worth[4][2] = {}, safe[4][2] = {};
    const auto began = std::chrono::steady_clock::now();
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back([&] {
        Stockfish sf;
        TranspositionTable tt(64);
        for (std::size_t g; std::chrono::steady_clock::now() - began < std::chrono::seconds(seconds) && (g = next++) < games.size();) {
            last = std::max<std::size_t>(last, g);
            std::istringstream s(games[g]);
            std::vector<std::string> moves;
            std::string w, error;
            for (int i = 0; s >> w; ++i) if (i >= 3) moves.push_back(w);
            if (moves.size() < 20) continue;
            Board b;
            std::mt19937 r(unsigned(g) * 7 + 3);
            const std::size_t ply = std::min<std::size_t>(12 + r() % 40, moves.size() - 5);
            for (std::size_t i = 0; i < ply; ++i) {
                const Move m = parse_san(b, moves[i], error);
                if (m.is_null()) break;
                b.make_move(m);
            }
            if (is_over(b)) continue;
            tt.clear();
            const auto best = plan_lines(look(b, 1000000, 1, tt));
            if (best.empty() || best[0].moves.empty() || best[0].score.mateIn) continue;
            Dreamer d(b, best[0].moves);
            while (!d.done()) d.answer(plan_lines(look(d.position(), d.nodes(), 1, tt)));
            const bool late = d.first() > 0;
            int count[4] = {}, good[4] = {}, kept[4] = {};
            std::string out;
            if (d.first() >= 0) {
                const Board& at = d.calm_board();
                const Color us = at.side_to_move();
                sf.forget();
                const auto view = [&](const Board& x, int nodes) { const double p = points(sf.look(x, nodes)[0].score); return x.side_to_move() == us ? p : 1 - p; };
                double base = -1, idle = -1;
                for (const Dream& x : d.result()) {
                    if (!is_fair(x) || (!rows && dream_words(at, x, us).goal.empty())) continue;
                    const auto dream = dreamed(at, x);
                    if (!dream) continue;
                    if (base < 0) base = view(at, 400000), idle = view(pass_from(at), 400000);
                    const bool trade = x.kind == Dream::TRADE;
                    const double gain = view(*dream, 400000) - (trade ? base : idle);
                    double loss = 0;
                    if (!trade) { const Board end = played(at, x.line); if (!is_over(end)) loss = base - view(end, 400000); }
                    const int kind = trade ? (x.gain > 0 ? 2 : 3) : is_sure(x) ? 0 : 1;
                    const bool ok = trade ? gain * x.gain > 0 && std::abs(gain) >= 0.02 : gain > 0.01, fine = loss <= 0.05;
                    if (rows) std::fprintf(stderr, "%d\t%.3f\t%.3f\t%.3f\t%.3f\t%d\t%.3f\t%.3f\n", int(x.kind), x.gain, x.confirmed, x.cost, points({x.before, 0}), int(!dream_words(at, x, us).goal.empty()), gain, loss);
                    ++count[kind], good[kind] += ok, kept[kind] += fine;
                    if (show && !(ok && fine)) {
                        const DreamWords words = dream_words(at, x, us);
                        out += "\n" + at.fen() + (ok ? "" : "  NOT WORTH IT") + (fine ? "" : "  COSTS") + "  (ours " + std::to_string(x.gain).substr(0, 5) + " " + std::to_string(x.before) + " to " + std::to_string(x.after) + ", Stockfish " + std::to_string(gain).substr(0, 6) + ", loss " + std::to_string(loss).substr(0, 5) + ")\n  " + words.goal + " " + words.why + " " + words.gain + "\n  " + line_to_san(at, x.line) + "\n";
                    }
                }
            }
            std::lock_guard lock(print);
            ++positions, calm += d.first() >= 0;
            for (int k = 0; k < 4; ++k) all[k][late] += count[k], worth[k][late] += good[k], safe[k][late] += kept[k];
            std::printf("%s", out.c_str());
        }
    });
    for (auto& t : pool) t.join();
    constexpr const char* KINDS[] = {"piece or pawn", "the same, fair", "trade to want", "trade to avoid"};
    std::printf("\ngames up to %zu; %d positions, %d settle down\n", std::size_t(last), positions, calm);
    for (int k = 0; k < 4; ++k) for (int l = 0; l < 2; ++l) std::printf("%-15s %-12s %3d told, worth it %3d, no loss %3d\n", KINDS[k], l ? "after forced" : "at once", all[k][l], worth[k][l], safe[k][l]);
}
