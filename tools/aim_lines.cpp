// Which target does Stockfish go for (theme.h), and could we have known? Writes down all the
// games this needs, as playing them takes long and comparing doesn't: aim_check reads them.
//
//   aim_lines GAMES FROM TO OUT     one quiet position of each game (as in whole_check)
//
// For each position, where the plan starts:
//   P <game> <1 if one move stands out> <score> <fen>
//   L line <moves>   the best line, which is told
//   L game <moves>   the plan builder's games after the best move (plan.h)
//   L long <moves>   the long games (whole_plan.h)
//   L real <moves>   four games of Stockfish against itself

#include <atomic>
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
#include "movegen.h"
#include "notation.h"
#include "plan.h"
#include "play_out.h"
#include "stockfish.h"
#include "tt.h"
#include "whole_plan.h"

namespace {
constexpr int GAMES = 4, NODES = 400000;  // Stockfish's own games, and nodes for each move

std::optional<Board> position_of(const std::string& game, std::size_t g) {
    std::istringstream s(game);
    std::vector<std::string> moves;
    std::string w, error;
    for (int i = 0; s >> w; ++i) if (i >= 3) moves.push_back(w);
    std::mt19937 r(unsigned(g) * 31 + 7);
    const std::size_t ply = 8 + r() % 70;
    if (ply + 2 >= moves.size()) return std::nullopt;
    Board b;
    for (std::size_t i = 0; i < ply; ++i) { const Move m = parse_san(b, moves[i], error); if (m.is_null()) return std::nullopt; b.make_move(m); }
    return over(b) ? std::nullopt : std::optional(b);
}

// Not always the same game: early on it may also play a move that is nearly as good.
std::vector<Move> stockfish_game(Stockfish& sf, const Board& start, unsigned seed) {
    sf.forget();
    std::mt19937 r(seed);
    Board b = start;
    std::vector<Move> game;
    for (int i = 0; i < WholePlanner::PLIES && !over(b); ++i) {
        const auto lines = sf.look(b, NODES, seed % GAMES && i < 10 ? 3 : 1);
        if (lines.empty() || lines[0].moves.empty()) break;
        std::size_t k = 0;
        for (std::size_t j = 1; j < lines.size(); ++j)
            if (!lines[j].moves.empty() && !lines[j].score.mateIn && !lines[0].score.mateIn && lines[0].score.cp - lines[j].score.cp <= 15 && r() % 2) k = j;
        game.push_back(lines[k].moves[0]);
        b.make_move(game.back());
    }
    return game;
}
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    if (argc < 5) { std::printf("aim_lines GAMES FROM TO OUT\n"); return 1; }
    std::vector<std::string> games;
    std::ifstream in(argv[1]);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    const std::size_t to = std::min<std::size_t>(games.size(), std::strtoul(argv[3], nullptr, 10));
    std::atomic<std::size_t> next{std::strtoul(argv[2], nullptr, 10)};
    std::ofstream out(argv[4]);
    std::mutex lock;
    int positions = 0;
    std::vector<std::thread> pool;
    for (int t = 0; t < 13; ++t) pool.emplace_back([&] {
        Stockfish sf;
        TranspositionTable tt(64);
        for (std::size_t g; (g = next++) < to;) {
            const auto b = position_of(games[g], g);
            if (!b) continue;
            tt.clear();
            const auto best = plan_lines(look(*b, 2000000, 1, tt));
            if (best.empty() || best[0].moves.empty() || best[0].score.mateIn || std::abs(best[0].score.cp) > 450) continue;
            WholePlanner planner(*b, best[0].moves, best[0].score.cp);
            while (!planner.done()) {
                if (planner.fresh()) tt.clear();
                planner.answer(plan_lines(look(planner.position(), planner.nodes(), planner.line_count(), tt)));
            }
            if (!planner.result() || planner.result()->games.empty()) continue;
            const WholePlan& w = *planner.result();
            const std::vector<Move> line(best[0].moves.begin() + std::min<std::ptrdiff_t>(w.first, std::ptrdiff_t(best[0].moves.size())), best[0].moves.end());
            if (line.empty() || over(w.start)) continue;
            tt.clear();
            PlanBuilder builder(w.start, w.start.side_to_move());
            while (!builder.done()) builder.answer(plan_lines(look(builder.position(), builder.nodes(), builder.line_count(), tt)));
            if (builder.plan().over || builder.plan().played.empty()) continue;
            std::string text = "P " + std::to_string(g) + (builder.plan().puzzle ? " 1 " : " 0 ") + std::to_string(best[0].score.cp) + " " + w.start.fen() + "\nL line" + moves_text(line) + "\n";
            for (const auto& game : builder.plan().played) text += "L game" + moves_text(game) + "\n";
            for (const auto& game : w.games) text += "L long" + moves_text(game) + "\n";
            for (int i = 0; i < GAMES; ++i) text += "L real" + moves_text(stockfish_game(sf, w.start, unsigned(g) * GAMES + unsigned(i))) + "\n";
            const std::lock_guard hold(lock);
            out << text << std::flush;
            ++positions;
        }
    });
    for (std::thread& t : pool) t.join();
    std::printf("%d positions\n", positions);
}
