// Which facts about a wish (src/dream.h) make it a good one? Puts every piece
// everywhere in positions from games between people, lets the engine say what
// each is worth, and writes down what can be seen on the board of it. Then
// tools/dream_fit.py finds what each fact is worth on average.
//
//   dream_fit positions.txt > rows.tsv [--skip n] [--seconds n] [--threads n]
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "dream.h"
#include "line_words.h"
#include "play_out.h"

int main(int argc, char** argv) {
    init_attack_tables();
    std::string file;
    std::size_t skip = 0;
    int seconds = 60, threads = 11;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--skip") skip = std::strtoul(argv[++i], nullptr, 10);
        else if (a == "--seconds") seconds = std::atoi(argv[++i]);
        else if (a == "--threads") threads = std::atoi(argv[++i]);
        else file = a;
    }
    std::vector<std::string> fens;
    std::ifstream in(file);
    for (std::string l; std::getline(in, l);) fens.push_back(l);
    std::atomic<std::size_t> next{skip};
    std::mutex print;
    const auto began = std::chrono::steady_clock::now();
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) pool.emplace_back([&] {
        TranspositionTable tt(32);
        for (std::size_t g; (g = next++) < fens.size() && std::chrono::steady_clock::now() - began < std::chrono::seconds(seconds);) {
            Board b;
            if (!b.set_fen(fens[g])) continue;
            tt.clear();
            const auto first = plan_lines(look(b, 200000, 1, tt));
            if (first.empty() || first[0].moves.empty()) continue;
            Dreamer d(b, first[0].moves);
            while (!d.done() && d.first() < 0) d.answer(plan_lines(look(d.position(), 60000, 1, tt)));
            if (d.first() < 0) continue;
            b = d.calm_board();
            const auto score = [&](const Board& at, int nodes) {
                const auto l = plan_lines(look(at, nodes, 1, tt));
                const int cp = l.empty() ? 0 : l[0].score.mateIn ? (l[0].score.mateIn > 0 ? 1500 : -1500) : l[0].score.cp;
                return at.side_to_move() == b.side_to_move() ? cp : -cp;
            };
            const int idle = score(pass_from(b), 100000), now = score(b, 100000);
            if (std::abs(now) > 500) continue;
            std::string out;
            for (const Dream& w : d.wishes_made()) {
                const auto then = dreamed(b, w);
                if (!then || is_over(*then)) continue;
                double amount[DreamFact::COUNT] = {};
                for (const DreamFact& f : dream_facts(b, w)) amount[f.kind] += f.amount;
                out += std::to_string(g) + "\t" + std::to_string(int(w.kind)) + "\t" + std::to_string(int(w.piece)) + "\t" + std::to_string(int(w.from)) + "\t" + std::to_string(w.steps) + "\t" +
                       std::to_string(b.game_phase()) + "\t" + std::to_string(score(*then, 20000) - (w.kind == Dream::TRADE ? now : idle));
                for (const double a : amount) out += "\t" + std::to_string(int(a));
                out += "\n";
            }
            std::lock_guard lock(print);
            std::printf("%s", out.c_str());
        }
    });
    for (auto& t : pool) t.join();
}
