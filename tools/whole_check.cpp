// The whole plan (whole_plan.h): does what it says also happen when Stockfish plays the
// position against itself? One quiet position of each game. GAMES can also be a list of
// FENs. Each claim counts as right if it comes true in half of Stockfish's games.
//
//   whole_check GAMES FROM TO [text]
#include <algorithm>
#include <atomic>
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
#include "movegen.h"
#include "notation.h"
#include "play_out.h"
#include "review.h"
#include "squares.h"
#include "stockfish.h"
#include "tt.h"
#include "whole_plan.h"

namespace {
constexpr int GAMES = 4, NODES = 400000;  // Stockfish's own games, and nodes for each move

std::optional<Board> position_of(const std::string& game, std::size_t g) {
    if (game.find('/') != std::string::npos) { Board b; return b.set_fen(game) ? std::optional(b) : std::nullopt; }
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

// Stockfish against itself. Not always the same game: early on it may also play a move
// that is nearly as good.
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

struct Count { int all = 0, half = 0; };
std::map<std::string, Count> counts;
std::mutex lock;
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    if (argc < 4) { std::printf("whole_check GAMES FROM TO [text]\n"); return 1; }
    std::vector<std::string> games;
    std::ifstream in(argv[1]);
    for (std::string l; std::getline(in, l);) games.push_back(l);
    const std::size_t to = std::min<std::size_t>(games.size(), std::strtoul(argv[3], nullptr, 10));
    std::atomic<std::size_t> next{std::strtoul(argv[2], nullptr, 10)};
    int positions = 0, told = 0;
    std::vector<std::thread> pool;
    for (int t = 0; t < 12; ++t) pool.emplace_back([&] {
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
            { const std::lock_guard hold(lock); ++positions; }
            if (!planner.result()) continue;
            const WholePlan& w = *planner.result();
            const std::vector<Move> line(best[0].moves.begin() + std::min<std::ptrdiff_t>(w.first, std::ptrdiff_t(best[0].moves.size())), best[0].moves.end());
            const PlanText text = plan_text(w, line);
            if (text.rows.empty()) continue;
            std::vector<WholePlan> real;
            for (int i = 0; i < GAMES; ++i) real.push_back(read_games(w.start, {stockfish_game(sf, w.start, unsigned(g) * GAMES + unsigned(i))}));

            const std::lock_guard hold(lock);
            ++told;
            const Color us = w.start.side_to_move(), them = opposite(us);
            std::string marks;
            const auto claim = [&](const std::string& name, const auto& comes_true) {
                const auto n = std::count_if(real.begin(), real.end(), comes_true);
                Count& c = counts[name];
                ++c.all, c.half += 2 * n >= GAMES;
                marks += " [" + name + " " + std::to_string(n) + "/" + std::to_string(GAMES) + "]";
            };
            const auto lasts = [&](const Asset& a, int times) { return [&a, times](const WholePlan& e) { const Asset* x = e.asset(a.what.kind, a.what.good); return x && x->now && x->times == times; }; };
            const auto happens = [](Happening::Kind kind, Square about = NO_SQUARE) { return [kind, about](const WholePlan& e) { return e.find(kind, about) != nullptr; }; };
            if (text.kind == PlanText::KING) {
                claim("king: a fifth of the moves at it", [](const WholePlan& e) { return e.atKing >= 0.2; });
                for (const Happening& h : w.yours) if (h.kind == Happening::JOINS) claim("king: who takes part", happens(h.kind, h.about));
            }
            if (text.kind == PlanText::KING || text.kind == PlanText::TARGETS)
                if (const Bitboard pawns = text.rows[0].squares & w.start.pieces(them, PAWN)) claim("one of the pawns falls", [pawns](const WholePlan& e) { return (e.falls & pawns) != 0; });
            for (const PlanRow& r : text.rows) if (r.name == "Where it leads") {
                if (r.text.find("won") != std::string::npos || r.text.find("ahead in m") != std::string::npos) claim("it wins material", [](const WholePlan& e) { return e.net >= 1; });
                if (r.text.find("has lost pawns") != std::string::npos) claim("the king loses pawns", happens(Happening::COVER));
                if (r.text.find("queens are still") != std::string::npos) claim("the queens stay", happens(Happening::QUEENS_STAY));
            }
            if (text.kind == PlanText::OPEN_UP)
                for (const Happening& h : w.yours) if (h.kind == Happening::OPENS && text.rows[0].text.find(std::string(1, char('a' + int(h.about))) + "-file") != std::string::npos) claim("the file opens", happens(h.kind, h.about));
            if (text.kind == PlanText::CATCH_UP)
                for (Bitboard p = text.rows[0].squares & w.start.pieces(us); p;) claim("the piece comes out", happens(Happening::MOVES, pop_lsb(p)));
            for (const Asset& a : w.assets) {
                if (!a.now || (a.what.kind == Imbalance::PAWNS)) continue;
                const bool material = a.what.kind == Imbalance::MATERIAL || a.what.kind == Imbalance::PASSED_PAWN;
                if (w.fades(a)) claim(material ? "material goes" : "what fades is gone", lasts(a, 0));
                else if (material && w.stays(a)) claim("material stays", lasts(a, 1));
            }
            if (argc > 4) {
                std::printf("P %zu %s | %d |%s\n", g, w.start.fen().c_str(), w.now, marks.c_str());
                for (const PlanRow& r : text.rows) std::printf("   <%s> %s\n", r.name.c_str(), r.text.c_str());
            }
        }
    });
    for (std::thread& t : pool) t.join();
    std::printf("\n%d positions, %d with a plan. Comes true in half of Stockfish's games:\n", positions, told);
    for (const auto& [name, c] : counts) std::printf("  %-34s %3d of %3d\n", name.c_str(), c.half, c.all);
}
