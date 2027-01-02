// Which pieces matter most (key_pieces.h): does Stockfish say the same? One quiet
// position of each game.
//
//   key_check GAMES FROM TO
//   key_check GAMES FROM TO usual    what each kind of piece costs when it's taken off:
//                                    the table usual_worth, to measure again with a new engine
//
// Tried before with one piece at a time taken off (386 positions), and dropped:
// "when there's no hurry, bring in the piece that does least". The best lines move
// it LESS often when a wasted move costs little (25% against 45%).

#include <atomic>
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
#include "key_pieces.h"
#include "line_words.h"
#include "movegen.h"
#include "notation.h"
#include "words.h"
#include "play_out.h"
#include "review.h"
#include "setup.h"
#include "squares.h"
#include "stockfish.h"
#include "tt.h"

namespace {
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
int cp_of(const LineScore& s) { return s.mateIn ? (s.mateIn > 0 ? 3000 : -3000) : s.cp; }
// What Stockfish usually says a piece is worth (centipawns, median of 3,900).
int usual(PieceType t) { return t == PAWN ? 90 : t == KNIGHT ? 340 : t == BISHOP ? 356 : t == ROOK ? 385 : 463; }
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    if (argc < 4) { std::printf("key_check GAMES FROM TO\n"); return 1; }
    std::vector<std::string> games;
    std::ifstream in(argv[1]);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    const std::size_t to = std::min<std::size_t>(games.size(), std::strtoul(argv[3], nullptr, 10));
    std::atomic<std::size_t> next{std::strtoul(argv[2], nullptr, 10)};
    if (argc > 4 && std::string(argv[4]) == "usual") {
        std::vector<int> costs[6];
        std::mutex hold;
        std::vector<std::thread> workers;
        for (int t = 0; t < 11; ++t) workers.emplace_back([&] {
            TranspositionTable tt(64);
            for (std::size_t g; (g = next++) < to;) {
                const auto b = position_of(games[g], g);
                if (!b) continue;
                tt.clear();
                const auto at = [&](const Board& x) { const auto l = plan_lines(look(x, KeyFinder::LOOK, 1, tt)); return l.empty() ? 0 : cp_of(l[0].score); };
                const int now = at(*b);
                if (std::abs(now) > 300) continue;
                for (Bitboard p = b->occupied() & ~b->pieces(KING); p;) {
                    const Square s = pop_lsb(p);
                    Setup x = setup_of(*b);
                    x.squares[s] = NO_PIECE, x.castling &= castling_possible(x), x.epSquare = NO_SQUARE;
                    Board o;
                    if (!setup_problem(x).empty() || !o.set_fen(setup_fen(x)) || o.in_check()) continue;
                    const int lost = (color_of(b->piece_on(s)) == b->side_to_move() ? 1 : -1) * (now - at(o));
                    const std::lock_guard keep(hold);
                    costs[type_of(b->piece_on(s))].push_back(lost);
                    std::printf("%d %c %d %d\n", int(g), "PNBRQ"[type_of(b->piece_on(s))], int(s), lost);
                }
            }
        });
        for (std::thread& t : workers) t.join();
        for (int k = 0; k < 5; ++k) {
            std::sort(costs[k].begin(), costs[k].end());
            if (!costs[k].empty()) std::printf("%c: %d of them, middle %d, a tenth is below %d\n", "PNBRQ"[k], int(costs[k].size()), costs[k][costs[k].size() / 2], costs[k][costs[k].size() / 10]);
        }
        return 0;
    }
    std::mutex lock;
    struct Count { int n = 0, right = 0, clear = 0, reasons = 0, holds = 0, deed = 0; };
    std::map<std::string, Count> by;
    std::map<std::string, std::pair<int, int>> whys;
    int positions = 0, with = 0;
    std::vector<std::thread> pool;
    for (int t = 0; t < 11; ++t) pool.emplace_back([&] {
        constexpr const char* KINDS[] = {"key pawn", "pawn in the way", "passenger"};
        constexpr const char* WHYS[] = {"no reason", "stands there", "blocks", "keeps out", "protects", "shuts", "stops", "shut in"};
        Stockfish sf;
        TranspositionTable tt(64);
        for (std::size_t g; (g = next++) < to;) {
            const auto b = position_of(games[g], g);
            if (!b) continue;
            tt.clear();
            const auto line = plan_lines(look(*b, 400000, 1, tt));
            if (line.empty() || line[0].moves.empty() || line[0].moves[0].is_capture() || line[0].score.mateIn || std::abs(line[0].score.cp) > 300) continue;
            KeyFinder finder(*b);
            while (!finder.done()) finder.answer(plan_lines(look(finder.position(), finder.nodes(), 1, tt)));
            const auto& all = finder.result();
            if (all.empty()) { const std::lock_guard hold(lock); ++positions; continue; }
            sf.forget();
            const auto real = sf.look(*b, 1000000);
            if (real.empty()) continue;
            const Color us = b->side_to_move();
            std::ostringstream out;
            out << b->fen() << "  best " << move_text(*b, line[0].moves[0]) << " (" << line[0].score.cp << ")\n";
            for (const KeyPiece& k : all) {
                const Color c = k.own ? us : opposite(us);
                const PieceType type = type_of(b->piece_on(k.square));
                const auto gone = sf.look(k.without, 800000);
                if (gone.empty()) continue;
                const int lost = (k.own ? 1 : -1) * (cp_of(real[0].score) - cp_of(gone[0].score));
                bool right = false, clear = false;
                switch (k.kind) {
                    case KeyPiece::KEY_PAWN: right = lost >= 150, clear = lost >= 200; break;
                    case KeyPiece::IN_THE_WAY: right = lost < 20, clear = lost < 0; break;
                    case KeyPiece::PASSENGER: right = lost < 0.7 * usual(type), clear = lost < 0.5 * usual(type); break;
                }
                // The reason: without that piece Stockfish has to find it matters less, too.
                bool holds = true;
                int alone = 0;
                if (k.piece != NO_SQUARE) {
                    const auto less = [&](bool also) {
                        Setup x = setup_of(*b);
                        x.squares[k.piece] = NO_PIECE;
                        if (also) x.squares[k.square] = NO_PIECE;
                        x.castling &= castling_possible(x), x.epSquare = NO_SQUARE;
                        Board o;
                        o.set_fen(setup_fen(x));
                        const auto l = sf.look(o, 600000);
                        return l.empty() ? 0 : cp_of(l[0].score);
                    };
                    alone = (k.own ? 1 : -1) * (less(false) - less(true));
                    holds = k.kind == KeyPiece::KEY_PAWN ? alone < 0.8 * lost : alone > 0.8 * lost;
                }
                // And does Stockfish's line do something about it within three moves?
                bool deed = false;
                for (std::size_t i = 0; i < real[0].moves.size() && i < 6; ++i) deed |= real[0].moves[i].from() == k.square || real[0].moves[i].to() == k.square;
                const std::lock_guard hold(lock);
                Count& n = by[std::string(KINDS[k.kind]) + (k.own ? ", own" : ", theirs")];
                ++n.n, n.right += right, n.clear += clear, n.deed += deed;
                if (k.why != KeyPiece::NONE) ++n.reasons, n.holds += holds, ++whys[std::string(KINDS[k.kind]) + ": " + WHYS[k.why]].first, whys[std::string(KINDS[k.kind]) + ": " + WHYS[k.why]].second += holds && right;
                out << "  " << KINDS[k.kind] << (k.own ? " own " : " theirs ") << "PNBRQK"[int(type)] << square_to_string(k.square) << "  ours " << k.worth << ", stockfish " << lost
                    << "  " << WHYS[k.why] << (k.piece == NO_SQUARE ? "" : " " + square_to_string(k.piece)) << (k.about == NO_SQUARE ? "" : " to " + square_to_string(k.about)) << (k.then.is_null() ? "" : "  then " + move_text(k.without, k.then)) << "  (without the reason " << k.alone << ", " << alone << ")" << (holds ? "" : "  REASON WRONG") << (right ? "" : "  WRONG") << '\n';
                const KeyWords w = key_words(*b, k, line[0].moves);
                out << "    " << w.name << ": " << w.text << (w.does.empty() ? "" : "  [the best move " + w.does + "]") << '\n';
                (void)c;
            }
            const std::lock_guard hold(lock);
            ++positions, ++with;
            std::fputs(out.str().c_str(), stdout);
        }
    });
    for (std::thread& t : pool) t.join();
    std::printf("\n%d positions, %d with something\n", positions, with);
    for (const auto& [k, n] : by) std::printf("  %-26s %4d, Stockfish the same %3d%%, clearly %3d%%; with a reason %3d, that holds %3d%%; moved or taken within three moves %3d%%\n", k.c_str(), n.n, 100 * n.right / n.n, 100 * n.clear / n.n, n.reasons, n.reasons ? 100 * n.holds / n.reasons : 0, 100 * n.deed / n.n);
    for (const auto& [k, n] : whys) std::printf("  %-30s %3d, all of it right %3d\n", k.c_str(), n.first, n.second);
}
