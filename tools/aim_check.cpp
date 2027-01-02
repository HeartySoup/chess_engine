// Is the target that a plan is told with (shared_theme, src/theme.h) the one that
// Stockfish goes for, too? In at least 2 of its 4 games: then it's right.
//
//   aim_lines GAMES FROM TO FILE    plays the games and writes them down (takes long)
//   aim_check FILE                  judges the rule, as it is now, with them
//
// With the neural network in the engine: 207 of 228 right in 499 positions, and 82 of
// 89 in 219 others. (A second network that had learned from Stockfish's lines what
// usually becomes of each piece made it no better.)

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "movegen.h"
#include "notation.h"
#include "theme.h"

int main(int argc, char** argv) {
    init_attack_tables();
    if (argc < 2) { std::printf("aim_check FILE\n"); return 1; }
    int positions = 0, told = 0, right = 0;
    std::ifstream in(argv[1]);
    std::string game, puzzle, text;
    Board start;
    std::vector<Move> line;
    std::vector<std::vector<Move>> games, longer, real;
    const auto finish = [&] {
        if (game.empty() || games.empty() || longer.empty() || real.size() < 4 || line.empty()) return;
        const Color us = start.side_to_move();
        if (puzzle == "1") return;  // one move stands out: there the tactic is told
        ++positions;
        const auto t = shared_theme(start, us, games, longer, line);
        if (!t) return;
        ++told, right += std::count_if(real.begin(), real.end(), [&](const auto& g) { return goes_for(*t, start, g); }) >= 2;
    };
    while (std::getline(in, text)) {
        std::istringstream words(text);
        std::string what, kind, w;
        words >> what >> kind;
        if (what == "P") {
            finish();
            std::string score, fen;
            game = kind; words >> puzzle >> score; std::getline(words >> std::ws, fen);
            start.set_fen(fen);
            line.clear(); games.clear(); longer.clear(); real.clear();
            continue;
        }
        Board b = start;
        std::vector<Move> moves;
        while (words >> w) { const Move m = parse_uci(b, w); if (m.is_null()) break; moves.push_back(m); b.make_move(m); }
        if (kind == "line") line = moves; else (kind == "game" ? games : kind == "long" ? longer : real).push_back(moves);
    }
    finish();
    std::printf("%d positions, a target told in %d (%.0f%%), right in %d (%.0f%%)\n", positions, told, 100.0 * told / std::max(1, positions), right, 100.0 * right / std::max(1, told));
}
