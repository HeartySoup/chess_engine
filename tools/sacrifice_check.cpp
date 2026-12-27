// Is it true what is said about a sacrifice (src/sacrifice.h)? Looks for them
// in games between people, keeps the ones that Stockfish finds good, and asks
// it whether the reason that is read off the board is the real one.
//
//   sacrifice_check GAMES [--skip N] [--games N] [--threads N] [--show] [--fens]
//
//   mate    does Stockfish find a mate, too, or at least a won game?
//   back    does the material come back in Stockfish's line as well?
//   king    the same position with the king on a safe square far away: is the
//           sacrifice worth much less then? (Also for the other kinds: that is
//           what it has to be better than.)
//
//   king, again   the pawns are back in front of the king, and others are gone
//           for them. This changes less than moving the king, so it's the better test.
//
// --king looks only at sacrifices near the king. --fens prints only the positions before the sacrifices, for recap_check.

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
#include "movegen.h"
#include "notation.h"
#include "plan.h"
#include "sacrifice.h"
#include "setup.h"
#include "squares.h"
#include "stockfish.h"

namespace {
int balance(const Board& b, Color us) {
    constexpr int VALUE[] = {100, 300, 300, 500, 900};
    int sum = 0;
    for (PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN}) sum += VALUE[int(t)] * (std::popcount(b.pieces(us, t)) - std::popcount(b.pieces(opposite(us), t)));
    return sum;
}
// The king of `c` on the empty square farthest from where it is that nobody
// attacks, on its own two first ranks.
std::string king_away(const Board& b, Color c) {
    const Square k = b.king_square(c);
    Square best = NO_SQUARE;
    int distance = 2;
    for (int i = 0; i < 64; ++i) {
        const Square s = Square(i);
        if (relative_rank(c, s) > 1 || b.piece_on(s) != NO_PIECE) continue;
        if (b.attackers_to(s, b.occupied() & ~square_bb(k)) & b.pieces(opposite(c))) continue;
        const int d = std::abs(file_of(s) - file_of(k));
        if (d > distance) distance = d, best = s;
    }
    if (best == NO_SQUARE) return "";
    Setup setup = setup_of(b);
    setup.squares[best] = setup.squares[k];
    setup.squares[k] = NO_PIECE;
    return setup_fen(setup);
}
// The same material, but with the pawns back in front of the king of `c`, and
// the king back behind them: as many others are gone for it, the farthest first.
std::string covered_again(const Board& before, const Board& b, Color c) {
    const Square home = before.king_square(c), k = b.king_square(c);
    Setup setup = setup_of(b);
    if (home != k) {
        if (b.piece_on(home) != NO_PIECE) return "";
        setup.squares[home] = setup.squares[k], setup.squares[k] = NO_PIECE;
    }
    int back = 0;
    Bitboard cover = 0;
    for (int i = 0; i < 64; ++i) {
        const Square s = Square(i);
        const int up = relative_rank(c, s) - relative_rank(c, home);
        if (std::abs(file_of(s) - file_of(home)) > 1 || up < 1 || up > 2 || !(before.pieces(c, PAWN) & square_bb(s))) continue;
        cover |= square_bb(s);
        if (setup.squares[s] == before.piece_on(s)) continue;
        if (setup.squares[s] != NO_PIECE) return "";
        setup.squares[s] = before.piece_on(s), ++back;
    }
    while (back > 0) {
        Square most = NO_SQUARE;
        for (Bitboard p = b.pieces(c, PAWN) & ~cover; p;) {
            const Square s = pop_lsb(p);
            if (setup.squares[s] != NO_PIECE && (most == NO_SQUARE || std::abs(file_of(s) - file_of(home)) > std::abs(file_of(most) - file_of(home)))) most = s;
        }
        if (most == NO_SQUARE) return "";
        setup.squares[most] = NO_PIECE, --back;
    }
    return setup_fen(setup);
}
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    std::size_t skip = 0, most = 300;
    int threads = 11;
    bool show = false, fens = false, kings = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--skip") skip = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--games") most = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--threads") threads = std::atoi(argv[++i]);
        else if (a == "--show") show = true;
        else if (a == "--fens") fens = true;
        else if (a == "--king") kings = true;
        else file = a;
    }
    std::vector<std::string> games;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    std::atomic<std::size_t> next{skip};
    std::mutex print;
    constexpr const char* NAMES[] = {"mate", "back", "king", "other"};
    int all[4] = {}, right[4] = {}, moved[4] = {}, less[4] = {}, silent = 0;
    double drop[4] = {}, byCover = 0;
    int covers = 0, matters = 0;
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back([&] {
        Stockfish sf;
        for (std::size_t g; (g = next++) < std::min(games.size(), skip + most);) {
            Board b;
            std::istringstream s(games[g]);
            std::string w, error;
            for (int i = 0; s >> w; ++i) {
                if (i < 3) continue;
                const Move m = parse_san(b, w, error);
                if (m.is_null()) break;
                const Board at = b;
                b.make_move(m);
                if (at.moves_made() < 10 || at.in_check() || !gives_up(at, m)) continue;
                if (const Square k = b.king_square(b.side_to_move()); kings && std::max(std::abs(file_of(k) - file_of(m.to())), std::abs(rank_of(k) - rank_of(m.to()))) > 2) continue;
                const std::vector<Move> takes = takers(b, m.to());
                if (takes.empty()) continue;
                const auto top = sf.look(at, 300000);
                const auto then = sf.look(b, 300000);
                if (top.empty() || then.empty() || points(flipped(then[0].score)) < points(top[0].score) - 0.03 || points(top[0].score) < 0.4) continue;
                if (fens) { const std::lock_guard lock(print); std::printf("%s\n", at.fen().c_str()); break; }
                // The best way to take it.
                PlanLine line;
                Board after;
                for (Move take : takes) {
                    const Board taken = played(b, {take});
                    if (is_over(taken)) continue;
                    const auto l = sf.look(taken, 1000000);
                    if (l.empty() || (!line.moves.empty() && points(l[0].score) >= points(line.score))) continue;
                    line.score = l[0].score, line.moves = joined(m, joined(take, l[0].moves)), after = taken;
                }
                if (line.moves.size() < 3) continue;
                const Sacrifice sac = sacrifice_of(at, line.moves, line.score);
                // Another look, with its own line.
                sf.forget();
                const auto again = sf.look(after, 4000000);
                if (again.empty()) continue;
                bool ok = true;
                const Color us = at.side_to_move();
                if (sac.why == Sacrifice::MATE) ok = again[0].score.mateIn > 0 || again[0].score.cp >= 300;
                if (sac.why == Sacrifice::BACK) {
                    std::vector<Move> l = joined(m, joined(line.moves[1], again[0].moves));
                    if (l.size() > 11) l.resize(11);
                    ok = again[0].score.mateIn > 0 || balance(played(at, to_quiet_end(at, l)), us) - balance(at, us) >= -50;
                }
                double lost = -1;
                if (const std::string fen = king_away(after, opposite(us)); !fen.empty())
                    if (Board safe; safe.set_fen(fen) && !is_over(safe) && !(safe.attackers_to(safe.king_square(opposite(us))) & safe.pieces(us)))
                        if (const auto l = sf.look(safe, 1000000); !l.empty()) lost = points(again[0].score) - points(l[0].score);
                double hidden = -1;
                if (const std::string fen = covered_again(at, after, opposite(us)); sac.why == Sacrifice::KING && !fen.empty())
                    if (Board safe; safe.set_fen(fen) && !is_over(safe) && !(safe.attackers_to(safe.king_square(opposite(us))) & safe.pieces(us)))
                        if (const auto l = sf.look(safe, 1000000); !l.empty()) hidden = points(again[0].score) - points(l[0].score);
                const std::lock_guard lock(print);
                if (hidden > -1) ++covers, matters += hidden >= 0.1, byCover += hidden;
                if (show && sac.why == Sacrifice::KING) std::printf("\nwith the pawns back it loses %.2f", hidden);
                ++all[sac.why], right[sac.why] += ok, silent += sac.reason.empty();
                if (lost > -1) ++moved[sac.why], less[sac.why] += lost >= 0.1, drop[sac.why] += lost;
                if (show) std::printf("\n%s  %s  (%d/#%d)\n  %s: %s.%s\n  %s, with the king away it loses %.2f\n", at.fen().c_str(), line_to_san(at, {line.moves.begin(), line.moves.begin() + std::min<std::size_t>(8, line.moves.size())}).c_str(), again[0].score.cp, again[0].score.mateIn,
                    NAMES[sac.why], sac.price.c_str(), sac.reason.c_str(), ok ? "ok" : "WRONG", lost);
                break;  // one of each game
            }
        }
    });
    for (std::thread& t : pool) t.join();
    if (fens) return 0;
    std::printf("\n%d without a reason\n", silent);
    std::printf("king: with the pawns back in front of it, %d of %d are worth much less (%.2f on average)\n", matters, covers, covers ? byCover / covers : 0.0);
    for (int k = 0; k < 4; ++k) std::printf("  %-6s %d, right %d; with the king away %d of %d are worth much less (%.2f on average)\n", NAMES[k], all[k], right[k], less[k], moved[k], moved[k] ? drop[k] / moved[k] : 0.0);
}
