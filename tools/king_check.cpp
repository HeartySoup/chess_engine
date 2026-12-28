// Is it worth anything what src/king_view.h says about a king? Takes positions
// from games between people and asks Stockfish.
//
//   king_check GAMES [--skip N] [--games N] [--threads N] [--show]
//
//   spot      Stockfish plays on by itself, the attacker first. Does the attacker
//             put a piece on the named square more often than on the other
//             squares next to that king?
//   weight    is the side with the worse king worse off than the material says?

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
#include "king_view.h"
#include "line_words.h"
#include "notation.h"
#include "stockfish.h"

namespace {
int balance(const Board& b) {
    constexpr int VALUE[] = {100, 300, 300, 500, 900};
    int sum = 0;
    for (PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN}) sum += VALUE[int(t)] * (std::popcount(b.pieces(WHITE, t)) - std::popcount(b.pieces(BLACK, t)));
    return sum;
}
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    std::size_t skip = 0, most = 200;
    int threads = 11;
    bool show = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--skip") skip = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--games") most = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--threads") threads = std::atoi(argv[++i]);
        else if (a == "--show") show = true;
        else file = a;
    }
    std::vector<std::string> games;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    std::atomic<std::size_t> next{skip};
    std::mutex print;
    int spots = 0, went = 0, others = 0;
    double otherWent = 0;
    constexpr int STEPS = 7;
    int n[STEPS] = {}, better[STEPS] = {};
    double more[STEPS] = {};
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back([&] {
        Stockfish sf;
        for (std::size_t g; (g = next++) < std::min(games.size(), skip + most);) {
            std::istringstream s(games[g]);
            std::string w, error;
            std::mt19937 r(unsigned(g) * 13 + 1);
            Board b;
            bool told = false;
            for (int i = 0; s >> w; ++i) {
                if (i < 3) continue;
                const Move m = parse_san(b, w, error);
                if (m.is_null()) break;
                b.make_move(m);
                if (b.moves_made() < 14 || b.in_check() || is_over(b) || r() % 5) continue;
                const KingView v[2] = {king_view(b, WHITE), king_view(b, BLACK)};
                const Color us = b.side_to_move(), them = opposite(us);
                // ---- weight: the difference, in steps of 15, and what the score has beyond the material ----
                const double worse = v[them].weight - v[us].weight;
                if (std::abs(balance(b)) <= 100) {
                    const auto top = sf.look(b, 60000);
                    if (top.empty()) continue;
                    const double extra = 100 * (points(top[0].score) - points(LineScore{(us == WHITE ? 1 : -1) * balance(b), 0}));
                    const int step = std::clamp(int(std::floor((worse + 15 * STEPS / 2.0) / 15)), 0, STEPS - 1);
                    const std::lock_guard lock(print);
                    ++n[step], more[step] += extra, better[step] += extra > 0;
                }
                // ---- spot ----
                if (told || v[them].weight < KingView::ENOUGH || v[them].spot == NO_SQUARE) continue;
                told = true;
                const KingView& k = v[them];
                Board at = b;
                const Bitboard ring = king_attacks(k.king);
                Bitboard hit = 0;
                std::vector<Move> line;
                for (int ply = 0; ply < 10 && !is_over(at); ++ply) {
                    const auto l = sf.look(at, 60000);
                    if (l.empty()) break;
                    const Move x = l[0].moves[0];
                    line.push_back(x);
                    at.make_move(x);
                    if (ply % 2) continue;
                    if ((ring & square_bb(x.to())) && type_of(at.piece_on(x.to())) != KING) hit |= square_bb(x.to());
                }
                const std::lock_guard lock(print);
                const bool ok = (hit & square_bb(k.spot)) != 0;
                ++spots, went += ok;
                const Bitboard rest = ring & ~square_bb(k.spot) & ~b.pieces(us);
                if (rest) ++others, otherWent += double(std::popcount(hit & rest)) / std::popcount(rest);
                if (show) std::printf("\n%s  %s\n  %s (%s) %.0f\n  %s\n  %s\n", b.fen().c_str(), line_to_san(b, line).c_str(), k.name().c_str(), k.cover.c_str(), k.weight, attack_plan(b, k).c_str(), ok ? "went there" : "didn't");
            }
        }
    });
    for (std::thread& t : pool) t.join();
    std::printf("\nspot: Stockfish went for it in %d of %d (%.0f%%); for another square next to the king %.0f%%\n", went, spots, 100.0 * went / std::max(1, spots), 100 * otherWent / std::max(1, others));
    std::printf("how much worse the other king is, and what the score has beyond the material (in %% of a win):\n");
    for (int i = 0; i < STEPS; ++i) std::printf("  %4.0f to %4.0f: %4d positions, %+.1f, better in %.0f%%\n", 15 * (i - STEPS / 2.0), 15 * (i + 1 - STEPS / 2.0), n[i], more[i] / std::max(1, n[i]), 100.0 * better[i] / std::max(1, n[i]));
}
