// Studies many games the way the app does for the Habits tab (game_study.h),
// and saves what it finds. This is the slow part: habit_check then looks at
// the file.
//
//   study_games GAMES.pgn OUT [--games N] [--skip N] [--threads N]
//
// GAMES is from player_games.py: the player to study is the one whose name
// starts with "P". Games that OUT has already are left out, so it can be
// stopped and go on later.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "game_study.h"
#include "pgn.h"
#include "play_out.h"

namespace {
std::string whole(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}
}  // namespace

int main(int argc, char** argv) {
    init_attack_tables();
    std::vector<std::string> files;
    int threads = std::max(1, int(std::thread::hardware_concurrency()) - 3);
    std::size_t most = 1000000, skip = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--threads" && i + 1 < argc) threads = std::atoi(argv[++i]);
        else if (a == "--games" && i + 1 < argc) most = std::strtoull(argv[++i], nullptr, 10);
        else if (a == "--skip" && i + 1 < argc) skip = std::strtoull(argv[++i], nullptr, 10);
        else files.push_back(a);
    }
    if (files.size() != 2) { std::puts("study_games GAMES.pgn OUT [--games N] [--skip N] [--threads N]"); return 1; }
    const std::vector<std::string> games = split_pgn(whole(files[0]));
    std::set<std::string> known;
    for (const StudiedGame& g : read_studies(whole(files[1]))) known.insert(g.key());
    std::ofstream out(files[1], std::ios::binary | std::ios::app);

    const auto began = std::chrono::steady_clock::now();
    const std::size_t end = std::min(games.size(), skip + most);
    std::atomic<std::size_t> next{skip};
    std::mutex writing;
    int done = 0, mistakes = 0;
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            TranspositionTable tt(32);
            for (std::size_t k; (k = next++) < end;) {
                const Game game = read_pgn(games[k]).game;
                const bool white = game.tag("White")[0] == 'P';
                if (known.count(study_key(game, white))) continue;
                GameStudy study(game, white);
                while (!study.done()) {
                    if (study.fresh()) tt.clear();
                    study.answer(plan_lines(look(study.position(), study.nodes(), study.line_count(), tt)));
                }
                const std::lock_guard lock(writing);
                out << write_study(study.result()) << std::flush;
                mistakes += int(study.result().mistakes.size());
                if (++done % 50 == 0) {
                    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
                    std::printf("%d games, %.1f s per game and thread, %.2f mistakes per game\n", done, s * threads / done, double(mistakes) / done);
                    std::fflush(stdout);
                }
            }
        });
    for (std::thread& t : pool) t.join();
    std::printf("%d games studied, %d mistakes\n", done, mistakes);
}
