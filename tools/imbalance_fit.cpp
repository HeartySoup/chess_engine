// What is each imbalance worth (src/imbalance.h)? Two steps:
//
//   imbalance_fit --score GAMES > SCORES   Stockfish's score for calm positions from the games (tools/human_games.py)
//   imbalance_fit SCORES                   fits the worths to them, prints how well they explain
//                                          the scores, and writes src/imbalance_worth.inc with --write
//
// Calm: no check, nothing can be won by simply taking, and the best move
// doesn't take anything. In other positions the score is about the next moves
// and not about what stands on the board.
//
// How well it explains is measured on games that weren't used for the fit:
// five times, each time another fifth of the games is left out.

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "imbalance.h"
#include "move_facts.h"
#include "notation.h"
#include "play_out.h"
#include "stockfish.h"

namespace {
constexpr int SF_NODES = 120000, MOST = 500, N = 2 * terms::COUNT, PARTS = 5;

void score(const char* file) {
    std::vector<std::string> games;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    std::atomic<std::size_t> next{0};
    std::mutex print;
    std::vector<std::thread> pool;
    for (int t = 0; t < 12; ++t) pool.emplace_back([&] {
        Stockfish sf;
        for (std::size_t g; (g = next++) < games.size();) {
            std::istringstream s(games[g]);
            std::vector<std::string> moves;
            std::string w;
            for (int i = 0; s >> w; ++i) if (i >= 3) moves.push_back(w);
            std::mt19937 r(unsigned(g) * 31 + 5);
            for (const bool late : {false, true}) {
                const std::size_t ply = late ? 40 + r() % 50 : 14 + r() % 22;
                if (ply + 3 > moves.size()) continue;
                Board b;
                std::string error;
                bool ok = true;
                for (std::size_t i = 0; i < ply && ok; ++i) {
                    const Move m = parse_san(b, moves[i], error);
                    ok = !m.is_null();
                    if (ok) b.make_move(m);
                }
                if (!ok || over(b) || b.in_check() || loose_pieces(b, WHITE) || loose_pieces(b, BLACK)) continue;
                sf.forget();
                const auto lines = sf.look(b, SF_NODES);
                if (lines.empty() || lines[0].score.mateIn || lines[0].moves[0].is_capture() || std::abs(lines[0].score.cp) > MOST) continue;
                const std::lock_guard lock(print);
                std::printf("%zu %d | %s\n", g, b.side_to_move() == WHITE ? lines[0].score.cp : -lines[0].score.cp, b.fen().c_str());
            }
        }
    });
    for (std::thread& t : pool) t.join();
}

struct Row { int game; double cp; std::array<double, N> x; };
using Weights = std::array<double, N>;

// Least squares, with a pull towards 0 so that what is rare gets no wild numbers.
Weights fit(const std::vector<Row>& rows, int without) {
    static thread_local double a[N][N + 1];
    std::memset(a, 0, sizeof a);
    for (const Row& r : rows) {
        if (r.game % PARTS == without) continue;
        const double weight = 1 / (1 + std::abs(r.cp) / 150);  // what decides between equal and better matters most
        for (int i = 0; i < N; ++i) {
            if (r.x[i] == 0) continue;
            for (int k = 0; k < N; ++k) a[i][k] += weight * r.x[i] * r.x[k];
            a[i][N] += weight * r.x[i] * r.cp;
        }
    }
    for (int i = 0; i < N; ++i) a[i][i] += i < 2 * terms::PAIR ? 1 : 100;
    for (int i = 0; i < N; ++i) {
        int best = i;
        for (int k = i + 1; k < N; ++k) if (std::abs(a[k][i]) > std::abs(a[best][i])) best = k;
        for (int c = 0; c <= N; ++c) std::swap(a[i][c], a[best][c]);
        for (int k = i + 1; k < N; ++k) {
            const double f = a[k][i] / a[i][i];
            for (int c = i; c <= N; ++c) a[k][c] -= f * a[i][c];
        }
    }
    Weights w{};
    for (int i = N; i-- > 0;) {
        w[i] = a[i][N];
        for (int c = i + 1; c < N; ++c) w[i] -= a[i][c] * w[c];
        w[i] /= a[i][i];
    }
    return w;
}
double guess(const Weights& w, const Row& r, int most = N) {
    double sum = 0;
    for (int i = 0; i < most; ++i) sum += w[i] * r.x[i];
    return sum;
}
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    if (argc > 2 && !std::strcmp(argv[1], "--score")) { score(argv[2]); return 0; }
    std::vector<Row> rows;
    bool write = false;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--write")) { write = true; continue; }
        std::ifstream in(argv[i]);
        for (std::string l; std::getline(in, l);) {
            const std::size_t bar = l.find(" | ");
            Board b;
            Row r{};
            if (bar == std::string::npos || !b.set_fen(l.substr(bar + 3))) continue;
            std::istringstream s(l);
            s >> r.game >> r.cp;
            const Terms white = terms_of(b, WHITE), black = terms_of(b, BLACK);
            const double mid = std::min(b.game_phase(), 24) / 24.0;
            for (int t = 0; t < terms::COUNT; ++t) r.x[2 * t] = (white[t] - black[t]) * mid, r.x[2 * t + 1] = (white[t] - black[t]) * (1 - mid);
            rows.push_back(r);
        }
    }
    std::vector<Weights> parts(PARTS);
    double off = 0, all = 0, offMaterial = 0;
    int clear = 0, right = 0, rightMaterial = 0;
    for (int p = 0; p < PARTS; ++p) {
        parts[p] = fit(rows, p);
        for (const Row& r : rows) {
            if (r.game % PARTS != p) continue;
            const double g = guess(parts[p], r), m = guess(parts[p], r, 2 * terms::PAIR);
            off += (g - r.cp) * (g - r.cp), offMaterial += (m - r.cp) * (m - r.cp), all += r.cp * r.cp;
            if (std::abs(r.cp) < 30) continue;
            ++clear, right += g * r.cp > 0, rightMaterial += m * r.cp > 0;
        }
    }
    std::printf("%zu positions. On games that weren't used: %.1f%% of the score explained (material alone %.1f%%), the right side %.1f%% of %d (material alone %.1f%%)\n", rows.size(),
                100 * (1 - off / all), 100 * (1 - offMaterial / all), 100.0 * right / clear, clear, 100.0 * rightMaterial / clear);
    const Weights w = fit(rows, -1);
    std::ofstream out;
    if (write) out.open("src/imbalance_worth.inc", std::ios::binary);
    if (out.is_open()) out << "// Written by tools/imbalance_fit.cpp, from " << rows.size() << " positions. In the order of terms::Term.\n";
    for (int t = 0; t < terms::COUNT; ++t) {
        double spread[2] = {};
        for (int h = 0; h < 2; ++h) {
            for (const Weights& p : parts) spread[h] += (p[2 * t + h] - w[2 * t + h]) * (p[2 * t + h] - w[2 * t + h]);
            spread[h] = std::sqrt(spread[h] * (PARTS - 1) / PARTS);
        }
        int with = 0;
        for (const Row& r : rows) with += r.x[2 * t] != 0 || r.x[2 * t + 1] != 0;
        std::printf("%-15s middlegame %7.1f (+-%.1f)  endgame %7.1f (+-%.1f)  in %d\n", term_name(t), w[2 * t], spread[0], w[2 * t + 1], spread[1], with);
        char text[80];
        std::snprintf(text, sizeof text, "{%.1f, %.1f},  // %s\n", w[2 * t], w[2 * t + 1], term_name(t));
        if (out.is_open()) out << text;
    }
}
