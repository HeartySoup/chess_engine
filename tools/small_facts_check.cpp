// Which small things that a quiet move does (small_facts in src/move_facts.h)
// are a reason for it? Takes positions from games between people in which
// Stockfish's best move is a quiet one. A fact is a reason if the best move has
// it more often than the other quiet moves of the same position, above all more
// often than other moves of the same piece.
//
//   small_facts_check GAMES [--skip N] [--games N] [--threads N]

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
#include "line_words.h"
#include "move_facts.h"
#include "movegen.h"
#include "notation.h"
#include "stockfish.h"

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    std::size_t skip = 0, most = 160;
    int threads = 11;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--skip") skip = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--games") most = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--threads") threads = std::atoi(argv[++i]);
        else file = a;
    }
    std::vector<std::string> games;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) games.push_back(l);

    constexpr const char* NAMES[] = {"center", "stakes", "presses", "faces", "frees", "at king", "room", "guards"};
    constexpr int KINDS = SmallFact::COUNT;
    // [fact]: positions in which some move has it but not all; the best move
    // has it; and how often that would happen by chance.
    double cases[KINDS] = {}, best[KINDS] = {}, chance[KINDS] = {}, same[KINDS] = {}, sameBest[KINDS] = {}, sameChance[KINDS] = {};
    int positions = 0, none = 0;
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
            std::mt19937 r(unsigned(g) * 7 + 3);
            Board b;
            for (std::size_t i = 0; i + 4 < moves.size(); ++i) {
                const Move m = parse_san(b, moves[i], error);
                if (m.is_null()) break;
                b.make_move(m);
                if (i < 12 || i > 70 || r() % 9 || b.in_check()) continue;
                const auto lines = sf.look(b, 250000);
                if (lines.empty() || lines[0].moves.empty() || lines[0].score.mateIn) continue;
                const Move top = lines[0].moves[0];
                const auto quiet = [&](Move x) { return !x.is_capture() && !x.is_promotion() && x.flag() != KING_CASTLE && x.flag() != QUEEN_CASTLE && !played(b, {x}).in_check() && exchange(played(b, {x}), x.to(), opposite(b.side_to_move())) == 0; };
                if (!quiet(top) || !is_legal(b, top)) continue;
                MoveList legal;
                generate_legal_moves(b, legal);
                double all = 0, piece = 0, has[KINDS] = {}, hasPiece[KINDS] = {};
                bool own[KINDS] = {};
                bool any = false;
                for (Move x : legal) {
                    if (!quiet(x)) continue;
                    const bool alike = b.piece_on(x.from()) == b.piece_on(top.from());
                    ++all, piece += alike;
                    for (const SmallFact& f : small_facts(b, x)) {
                        ++has[f.kind], hasPiece[f.kind] += alike;
                        if (x == top) own[f.kind] = true, any = true;
                    }
                }
                const std::lock_guard l(lock);
                ++positions, none += !any;
                for (int k = 0; k < KINDS; ++k) {
                    if (has[k] && has[k] < all) ++cases[k], best[k] += own[k], chance[k] += has[k] / all;
                    if (hasPiece[k] && hasPiece[k] < piece) ++same[k], sameBest[k] += own[k], sameChance[k] += hasPiece[k] / piece;
                }
            }
        }
    });
    for (std::thread& t : pool) t.join();
    std::printf("%d positions with a quiet best move; in %.0f%% it has none of these\n", positions, 100.0 * none / std::max(1, positions));
    std::printf("            the best move has it / a random quiet move       ... / a random one of the same kind of piece\n");
    for (int k = 0; k < KINDS; ++k)
        std::printf("  %-9s %5.0f / %5.0f = %.2f times (%.0f cases)      %5.0f / %5.0f = %.2f times (%.0f)\n", NAMES[k], best[k], chance[k], best[k] / std::max(1e-9, chance[k]), cases[k], sameBest[k], sameChance[k], sameBest[k] / std::max(1e-9, sameChance[k]), same[k]);
}
