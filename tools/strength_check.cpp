// How to use what you have: does Stockfish say the same? One quiet position of each
// game, as in target_check. GAMES can also be a list of FENs.
//
//   strength_check GAMES FROM TO [file]
//
//   file   the open file that makes the difference (key_file.h): the same test
//   use    the pieces that a strength is about, and what they go for (use_strength.h):
//          do they go for one of those in Stockfish's best line as well?
//   trade  a rook against two pieces: is the pair of rooks what we say?
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "imbalance.h"
#include "key_file.h"
#include "line_words.h"
#include "movegen.h"
#include "notation.h"
#include "play_out.h"
#include "review.h"
#include "squares.h"
#include "stockfish.h"
#include "swaps.h"
#include "tt.h"
#include "use_strength.h"
#include "words.h"

namespace {
std::optional<Board> position_of(const std::string& game, std::size_t g) {
    if (game.find('/') != std::string::npos) { Board b; return b.set_fen(game) ? std::optional(b) : std::nullopt; }
    std::istringstream s(game);
    std::vector<std::string> moves;
    std::string w, error;
    for (int i = 0; s >> w; ++i) if (i >= 3) moves.push_back(w);
    std::mt19937 r(unsigned(g) * 31 + 7);
    const std::size_t ply = 16 + r() % 50;
    if (ply + 4 >= moves.size()) return std::nullopt;
    Board b;
    for (std::size_t i = 0; i < ply; ++i) { const Move m = parse_san(b, moves[i], error); if (m.is_null()) return std::nullopt; b.make_move(m); }
    if (over(b) || b.in_check()) return std::nullopt;
    return b;
}
int cp_of(const LineScore& s) { return s.mateIn ? (s.mateIn > 0 ? 3000 : -3000) : s.cp; }
int middle(std::vector<int> x) { std::sort(x.begin(), x.end()); return x[(x.size() - 1) / 2]; }
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    if (argc < 5) { std::printf("strength_check GAMES FROM TO file|use|trade\n"); return 1; }
    const std::string what = argv[4];
    std::vector<std::string> games;
    std::ifstream in(argv[1]);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    const std::size_t to = std::min<std::size_t>(games.size(), std::strtoul(argv[3], nullptr, 10));
    std::atomic<std::size_t> next{std::strtoul(argv[2], nullptr, 10)};
    std::mutex lock;
    int positions = 0, told = 0, same = 0, much = 0, strong = 0, most = 0;
    int by[int(Imbalance::COUNT) + 1][2] = {};
    std::vector<std::thread> pool;
    for (int t = 0; t < 11; ++t) pool.emplace_back([&] {
        Stockfish sf;
        TranspositionTable tt(64);
        for (std::size_t g; (g = next++) < to;) {
            const auto b = position_of(games[g], g);
            if (!b) continue;
            tt.clear();
            const Color us = b->side_to_move();
            const auto ask = [&](auto& finder) { while (!finder.done()) finder.answer(plan_lines(look(finder.position(), finder.nodes(), 1, tt))); };
            std::ostringstream out;
            if (what == "file") {
                FileFinder finder(*b);
                ask(finder);
                { const std::lock_guard hold(lock); ++positions; }
                if (!finder.result()) continue;
                const KeyFile k = *finder.result();
                const int sign = k.side == us ? 1 : -1;
                sf.forget();
                const auto real = sf.look(*b, 500000);
                if (real.empty()) continue;
                std::vector<int> each;
                for (const Board& o : closed(*b, k)) if (const auto l = sf.look(o, 200000); !l.empty()) each.push_back(sign * (cp_of(real[0].score) - cp_of(l[0].score)));
                if (each.empty()) continue;
                const int lead = sign * cp_of(real[0].score), gone = middle(each);
                out << (k.other >= 0 ? "BOTH " : "") << file_text(k.file) << " ours " << k.gain << " of " << k.lead << " | stockfish " << gone << " of " << lead << "  " << b->fen();
                const std::lock_guard hold(lock);
                ++told, same += gone >= 25, much += 2 * gone >= k.gain;
                if (k.most()) ++strong, most += 5 * gone >= 2 * lead;
            } else if (what == "use") {
                const auto line = plan_lines(look(*b, 600000, 1, tt));
                if (line.empty() || line[0].score.mateIn) continue;
                { const std::lock_guard hold(lock); ++positions; }
                std::vector<PlanLine> real;
                for (const Imbalance& i : balance_of(*b).all) {
                    const auto u = use_strength(*b, line[0].moves, i);
                    if (!u) continue;
                    if (real.empty()) { sf.forget(); real = sf.look(*b, 600000); }
                    if (real.empty()) break;
                    // One of those targets is attacked anew or taken by one of those pieces, in the next five own moves.
                    Bitboard targets = 0, pieces = 0;
                    for (const auto& s : u->steps) targets |= s.targets, pieces |= square_bb(s.move.from());
                    Board now = *b;
                    bool hit = false;
                    Bitboard met = 0;
                    for (std::size_t n = 0; n < real[0].moves.size() && n < 10; ++n) {
                        const Move m = real[0].moves[n];
                        now.make_move(m);
                        if (n % 2 == 0 && type_of(now.piece_on(m.to())) != PAWN) met |= (piece_attacks(now.piece_on(m.to()), m.to(), now.occupied()) | square_bb(m.to())) & targets;
                    }
                    hit = met != 0;
                    const bool every = std::all_of(u->steps.begin(), u->steps.end(), [&](const auto& s) { return (s.targets & met) != 0; });
                    const std::lock_guard hold(lock);
                    ++told, same += hit, much += every, ++by[int(i.kind)][0], by[int(i.kind)][1] += hit;
                    std::string kinds;
                    for (const auto& s2 : u->steps) { Board x = *b; for (int n = 0; n < s2.index; ++n) x.make_move(line[0].moves[std::size_t(n)]); kinds += std::to_string(s2.index) + ":"; for (Bitboard q = s2.targets; q;) kinds += "PNBRQK"[int(type_of(x.piece_on(pop_lsb(q))))]; kinds += " "; }
                    std::printf("U %d [%s] %s | %s | %s | sf %s\n", hit, kinds.c_str(), i.name.c_str(), u->text.c_str(), b->fen().c_str(), line_to_san(*b, {real[0].moves.begin(), real[0].moves.begin() + std::min<std::ptrdiff_t>(8, std::ssize(real[0].moves))}).c_str());
                }
                continue;
            } else {
                const auto r = rook_for_two(*b);
                if (!r) continue;
                { const std::lock_guard hold(lock); ++positions; }
                SwapStudent student(*b);
                ask(student);
                const auto line = plan_lines(look(*b, 600000, 1, tt));
                if (line.empty()) continue;
                const RookForTwoWords w = rook_for_two_words(*b, line[0].moves, *r, student.tried());
                if ((w.text.find("trade a pair") == std::string::npos && w.text.find("keep your rook") == std::string::npos) || !b->pieces(opposite(r->rook), ROOK)) continue;
                for (const Swap& s : swaps_of(*b)) if (s.own == ROOK) {
                    sf.forget();
                    const auto now = sf.look(*b, 400000), then = sf.look(s.after, 400000);
                    if (now.empty() || then.empty()) break;
                    const int gone = (r->rook == us ? 1 : -1) * (std::clamp(cp_of(then[0].score), -600, 600) - std::clamp(cp_of(now[0].score), -600, 600));
                    double ours = 0;
                    for (const auto& x : student.tried()) if (x.own == ROOK && x.theirs == ROOK) ours = (r->rook == us ? 1 : -1) * x.gain;
                    out << "gain for the rook " << gone << " ours " << int(std::lround(100 * ours)) << " pawns " << r->pawns << "  " << w.text << "  " << b->fen();
                    const std::lock_guard hold(lock);
                    ++told, same += gone >= 20, much += gone > -20;
                    break;
                }
            }
            if (!out.str().empty()) { const std::lock_guard hold(lock); std::printf("%zu %s\n", g, out.str().c_str()); }
        }
    });
    for (std::thread& t : pool) t.join();
    if (what == "file") std::printf("\n%d positions, %d told: Stockfish the same (25 or more) %d, at least half as much %d; 'most of the lead' %d, really 40%% or more %d\n", positions, told, same, much, strong, most);
    else if (what == "use") {
        std::printf("\n%d positions, %d told: Stockfish's line goes for one of the same %d, for both %d\n", positions, told, same, much);
        for (int k = 0; k < int(Imbalance::COUNT); ++k) if (by[k][0]) std::printf("  kind %d: %d of %d\n", k, by[k][1], by[k][0]);
    } else std::printf("\n%d positions with a rook for two pieces, %d told: the trade helps the rook %d, doesn't hurt %d\n", positions, told, same, much);
}
