// The pawn that breaks the position (key_target.h): does Stockfish say the same, if a
// pawn guards it? One quiet position of each game. GAMES can also be a list of FENs.
//
//   target_check GAMES FROM TO
#include <atomic>
#include <algorithm>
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

#include "bitboard.h"
#include "key_target.h"
#include "line_words.h"
#include "movegen.h"
#include "notation.h"
#include "play_out.h"
#include "review.h"
#include "setup.h"
#include "squares.h"
#include "stockfish.h"
#include "tt.h"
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
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    if (argc < 4) { std::printf("target_check GAMES FROM TO\n"); return 1; }
    std::vector<std::string> games;
    std::ifstream in(argv[1]);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    const std::size_t to = std::min<std::size_t>(games.size(), std::strtoul(argv[3], nullptr, 10));
    std::atomic<std::size_t> next{std::strtoul(argv[2], nullptr, 10)};
    std::mutex lock;
    int positions = 0, told = 0, right = 0, half = 0, first = 0, deed = 0;
    std::vector<std::thread> pool;
    for (int t = 0; t < 12; ++t) pool.emplace_back([&] {
        Stockfish sf;
        TranspositionTable tt(64);
        for (std::size_t g; (g = next++) < to;) {
            const auto b = position_of(games[g], g);
            if (!b) continue;
            tt.clear();
            const auto line = plan_lines(look(*b, 600000, 1, tt));
            if (line.empty() || line[0].moves.empty() || line[0].score.mateIn || std::abs(line[0].score.cp) > 400) continue;
            TargetFinder finder(*b);
            while (!finder.done()) finder.answer(plan_lines(look(finder.position(), finder.nodes(), 1, tt)));
            { const std::lock_guard hold(lock); ++positions; }
            if (finder.result().empty()) continue;
            sf.forget();
            const auto real = sf.look(*b, 600000);
            if (real.empty()) continue;
            std::ostringstream out;
            const Color us = b->side_to_move();
            for (const KeyTarget& k : finder.result()) {
                // Stockfish does the same for all of that side's weak pawns.
                if (!is_told(*b, k, line[0].moves)) continue;
                const Color owner = opposite(k.side);
                const int sign = k.side == us ? 1 : -1;
                const auto costs = [&](Square q, int nodes) {
                    Setup x = setup_of(*b);
                    x.squares[q] = make_piece(owner, PAWN), x.castling &= castling_possible(x), x.epSquare = NO_SQUARE;
                    Board o;
                    if (!o.set_fen(setup_fen(x)) || o.in_check()) return -9999;
                    const auto l = sf.look(o, nodes);
                    return l.empty() ? -9999 : sign * (cp_of(real[0].score) - cp_of(l[0].score));
                };
                const auto all = targets_of(*b, k.side);  // (Stockfish can't stand nine pawns: the finder doesn't ask then)
                const auto guards = [&](const KeyTarget& t, Square q) { return std::abs(file_of(q) - file_of(t.square)) == 1 && int(rank_of(q)) - int(rank_of(t.square)) == (owner == WHITE ? -1 : 1); };
                std::vector<int> other;
                for (int f = 0; f < 8; ++f) for (const int r : {1, 2}) {
                    const Square q = Square(f + 8 * (owner == WHITE ? r : 7 - r));
                    if (b->piece_on(q) != NO_PIECE || std::any_of(all.begin(), all.end(), [&](const KeyTarget& t) { return guards(t, q); })) continue;
                    if (const int c = costs(q, 200000); c > -9999) other.push_back(c);
                    break;
                }
                if (other.size() < 3) continue;
                std::sort(other.begin(), other.end());
                int its = 0, best = -9999;
                for (const KeyTarget& t : all) {
                    int least = 9999;
                    for (int q = 8; q < 56; ++q) if (guards(t, Square(q)) && b->piece_on(Square(q)) == NO_PIECE) if (const int c = costs(Square(q), 200000); c > -9999) least = std::min(least, c);
                    if (least == 9999) continue;
                    least -= other[other.size() / 2];
                    if (t.square == k.square) its = least;
                    best = std::max(best, least);
                }
                const TargetWords w = target_words(*b, k, line[0].moves);
                const TargetInLine l = in_line(*b, k, real[0].moves);
                out << "T " << (sign > 0 ? "ours " : "theirs ") << square_to_string(k.square) << " gain " << k.gain << " lead " << k.lead << " | stockfish " << its << " its best " << best << " lead " << sign * cp_of(real[0].score) << (its >= 30 ? "" : "  WRONG") << "\n    " << w.name << ": " << w.why << " | " << w.proof << " | " << w.how << '\n';
                const std::lock_guard hold(lock);
                ++told, right += its >= 30, half += its * 2 >= k.gain, first += its >= best - 15, deed += l.taken >= 0 || !l.hits.empty();
            }
            const std::lock_guard hold(lock);
            std::printf("P %zu %s | %d | ", g, b->fen().c_str(), line[0].score.cp);
            Board y = *b;
            for (std::size_t i = 0; i < line[0].moves.size() && i < 12; ++i) { std::printf("%s ", move_text(y, line[0].moves[i]).c_str()); y.make_move(line[0].moves[i]); }
            std::printf("\n%s", out.str().c_str());
        }
    });
    for (std::thread& t : pool) t.join();
    std::printf("\n%d positions, %d told: Stockfish the same (30 or more) %d, at least half as much %d, no other pawn matters more %d; its line goes for it %d\n", positions, told, right, half, first, deed);
}
