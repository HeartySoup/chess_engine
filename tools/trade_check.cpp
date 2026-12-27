// "Ahead in material, trade pieces": is that so, and by how much?
// Takes positions from games between people. Whoever is ahead, one piece of the
// same kind is taken off for both sides, and Stockfish says whether the lead
// counts for more then. And: how often do its own best lines trade pieces, for
// a side that is ahead, even, or behind?
//
// What it said (900 positions): for an engine it makes no difference. A pair of
// pieces less changed the leader's points by -0.01 to +0.002, and Stockfish's
// own lines trade no more often for the side that is ahead (37 to 50%, against
// 48% when it's even). For people it does: in 31000 games of the same players'
// month, whoever was 2 or 3 pawns up scored 64% (of 1090) if no pieces were
// traded in the next 6 moves, and 71% (of 1840) if some were, with the ratings
// taken into account and the lead still the same after it. 4 or more up: 77% and
// 80%. One pawn up: no difference. So the recap says it from 2 pawns on, as
// advice for people, and says what the engine's line does about it.
//
//   trade_check GAMES [--skip N] [--positions N] [--threads N]

#include <algorithm>
#include <atomic>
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
#include "line_words.h"
#include "move_facts.h"
#include "movegen.h"
#include "notation.h"
#include "play_out.h"
#include "recap.h"
#include "setup.h"
#include "stockfish.h"

namespace {
struct Mean {
    int n = 0, up = 0, down = 0;
    double sum = 0;
    void add(double d) { ++n, sum += d, up += d > 0.01, down += d < -0.01; }
};
// Only if nothing else hangs because of it: then it wouldn't be the trade that counts.
std::optional<Board> board_of(const Board& before, Setup s) {
    s.castling &= castling_possible(s);
    s.epSquare = NO_SQUARE;
    if (!setup_problem(s).empty()) return std::nullopt;
    Board b;
    if (!b.set_fen(setup_fen(s)) || b.in_check()) return std::nullopt;
    for (const Color c : {WHITE, BLACK}) if (loose_pieces(b, c) & ~loose_pieces(before, c)) return std::nullopt;
    return b;
}
// Pieces (not pawns) that both sides lose in the first `most` moves of a line.
int trades(const Board& b, const std::vector<Move>& line, std::size_t most) {
    Board at = b;
    int gone[2] = {0, 0};
    for (std::size_t i = 0; i < line.size() && i < most; ++i) {
        const Move m = line[i];
        if (m.is_capture() && m.flag() != EP_CAPTURE && type_of(at.piece_on(m.to())) != PAWN) ++gone[int(color_of(at.piece_on(m.to())))];
        at.make_move(m);
    }
    return std::min(gone[0], gone[1]);
}
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    std::size_t skip = 0, most = 100;
    int threads = 12;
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

    constexpr int LOOK = 300000;
    constexpr const char* KINDS[] = {"pawns", "knights", "bishops", "rooks", "queens"};
    constexpr const char* LEADS[] = {"even", "1 or 2 pawns", "3 or more"};
    Mean off[5][3];           // how the lead changes, by what is taken off and how big the lead is
    int lines[3][2] = {}, traded[3][2] = {};  // [lead][0: the side to move is ahead (or even), 1: behind]
    std::atomic<std::size_t> next{skip};
    std::mutex lock;
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back([&] {
        Stockfish sf;
        for (std::size_t g; (g = next++) < std::min(games.size(), skip + most);) {
            std::istringstream s(games[g]);
            std::vector<std::string> moves;
            std::string w, error;
            for (int i = 0; s >> w; ++i) if (i >= 3) moves.push_back(w);
            std::mt19937 r(unsigned(g) * 13 + 5);
            // Three positions of each game.
            Board b;
            std::vector<std::size_t> plies;
            for (int i = 0; i < 3; ++i) plies.push_back(14 + r() % 56);
            for (std::size_t i = 0; i + 4 < moves.size(); ++i) {
                const Move m = parse_san(b, moves[i], error);
                if (m.is_null()) break;
                b.make_move(m);
                if (std::find(plies.begin(), plies.end(), i) == plies.end() || over(b) || b.in_check() || m.is_capture()) continue;
                const Color us = b.side_to_move();
                const double lead = material_text(b, us).value;
                const int size = std::abs(lead) < 0.5 ? 0 : std::abs(lead) < 2.5 ? 1 : 2;
                const Color ahead = lead >= 0 ? us : opposite(us);
                sf.forget();
                const auto now = sf.look(b, 3 * LOOK);
                if (now.empty() || now[0].score.mateIn || now[0].moves.empty() || now[0].moves[0].is_capture()) continue;
                const auto worth = [&](const PlanLine& l) { const double p = points(l.score); return ahead == us ? p : 1 - p; };
                const double before = worth(now[0]);
                {
                    const std::lock_guard l(lock);
                    const int side = lead < -0.5;
                    ++lines[size][side], traded[size][side] += trades(b, now[0].moves, 12) > 0;
                }
                if (!size || before > 0.97 || before < 0.5) continue;  // decided already, or the lead isn't worth anything
                for (int k = 0; k < 5; ++k) {
                    std::vector<Square> own, other;
                    for (Bitboard p = b.pieces(ahead, PieceType(k)); p;) own.push_back(pop_lsb(p));
                    for (Bitboard p = b.pieces(opposite(ahead), PieceType(k)); p;) other.push_back(pop_lsb(p));
                    if (own.empty() || other.empty()) continue;
                    // (A few times, as it matters which ones.)
                    double sum = 0;
                    int tried = 0;
                    for (int pair = 0; pair < 2; ++pair) {
                        Setup set = setup_of(b);
                        set.squares[own[r() % own.size()]] = NO_PIECE;
                        set.squares[other[r() % other.size()]] = NO_PIECE;
                        const auto changed = board_of(b, set);
                        if (!changed || over(*changed)) continue;
                        const auto then = sf.look(*changed, LOOK);
                        if (!then.empty()) sum += worth(then[0]), ++tried;
                    }
                    if (tried) { const std::lock_guard l(lock); off[k][size].add(sum / tried - before); }
                }
            }
        }
    });
    for (std::thread& t : pool) t.join();
    std::printf("one of each side taken off: how the points of the side that is ahead change\n");
    for (int k = 0; k < 5; ++k) for (int z = 1; z < 3; ++z) {
        const Mean& m = off[k][z];
        if (m.n) std::printf("  %-8s lead %-13s %+.3f  (better in %d%%, worse in %d%% of %d)\n", KINDS[k], LEADS[z], m.sum / m.n, 100 * m.up / m.n, 100 * m.down / m.n, m.n);
    }
    std::printf("Stockfish's best line trades pieces within 6 moves\n");
    for (int z = 0; z < 3; ++z) for (int side = 0; side < (z ? 2 : 1); ++side)
        if (lines[z][side]) std::printf("  %-13s %-7s %d%% of %d\n", LEADS[z], z ? side ? "behind" : "ahead" : "", 100 * traded[z][side] / lines[z][side], lines[z][side]);
}
