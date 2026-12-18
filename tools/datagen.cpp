// datagen: plays the engine against itself and saves positions from the
// games, each with the game's final result, for the tuner (tools/tune.cpp).
//
//   datagen [games] [file] [nodes] [first]
//        default: 20000 games, into positions.txt, 8000 positions searched per
//        move, starting at game number 0. To add to an earlier run of 30000
//        games, start the next one at 30000: the same numbers would give the
//        same openings again.
//
// Each line of the file is a position and how its game ended, for White:
//   rnbqkbnr/pppp1ppp/8/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R b KQkq - 1 2 [0.5]
// 1.0 = White won, 0.5 = draw, 0.0 = Black won.
//
// How a game goes:
//   1. A random opening: 8 plies, each picked at random among the moves a
//      short search scores within 50 centipawns of the best. Game number i
//      always uses random seed 2026 + i, so every game is different and the
//      same command always writes the same file.
//   2. Then the engine plays both sides, searching a fixed number of
//      positions per move (fast, and the same on any computer). The game
//      ends by the rules, or early when the score has said "won" (or "dead
//      drawn") for a while, as in the match tool.
//   3. Only quiet positions are saved: not in check, and the engine's move
//      isn't a capture or a promotion. The tuner looks at the evaluation
//      alone, without search, and in a position where a piece is about to be
//      taken, the evaluation can't know that. Of those, 1 in 4 is kept at
//      random: positions next to each other in a game are nearly the same,
//      so keeping all of them adds little and fills the file.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "movegen.h"
#include "search.h"

namespace {

constexpr int OPENING_PLIES = 8;
constexpr int OPENING_DEPTH = 3;      // the search that scores each opening move
constexpr int OPENING_MARGIN = 50;    // centipawns below the best that still count as sensible
constexpr int KEEP_ONE_IN = 4;
constexpr unsigned SEED = 2026;

// Searches the position and returns the best move, with its score (the side to move's view).
std::pair<Move, int> search_move(const Board& board, const SearchLimits& limits, TranspositionTable& tt) {
    std::atomic<bool> neverStop{ false };
    int score = 0;
    const Move best = search(board, limits, SearchOptions{}, tt, neverStop, [&](const SearchReport& r) { score = r.score; });
    return { best, score };
}

struct Game {
    std::vector<std::string> fens;  // the positions kept
    double result = 0.5;            // for White
};

Game play_game(unsigned number, std::uint64_t nodes, TranspositionTable& tt) {
    std::mt19937 random(SEED + number);
    Game game;
    Board board;
    tt.clear();

    // 1. The opening.
    TranspositionTable noTable(0);
    SearchLimits quick;
    quick.depth = OPENING_DEPTH;
    for (int ply = 0; ply < OPENING_PLIES; ++ply) {
        MoveList legal;
        generate_legal_moves(board, legal);
        if (legal.size() == 0)
            return game;  // a quick mate: nothing to keep
        std::vector<std::pair<Move, int>> scored;
        int best = -INFINITE_SCORE;
        for (Move m : legal) {
            board.make_move(m);
            MoveList replies;
            generate_legal_moves(board, replies);
            const int score = replies.size() == 0 ? (board.in_check() ? MATE_SCORE : 0)
                                                  : -search_move(board, quick, noTable).second;
            board.undo_move();
            scored.push_back({ m, score });
            best = std::max(best, score);
        }
        std::vector<Move> sensible;
        for (const auto& [m, score] : scored)
            if (score >= best - OPENING_MARGIN)
                sensible.push_back(m);
        board.make_move(sensible[std::uniform_int_distribution<std::size_t>(0, sensible.size() - 1)(random)]);
    }

    // 2. The game.
    SearchLimits limits;
    limits.nodes = nodes;
    int winStreak = 0, winningSide = 0, drawStreak = 0;
    while (true) {
        MoveList legal;
        generate_legal_moves(board, legal);
        const double whiteWins = 1.0, blackWins = 0.0;
        if (legal.size() == 0) {
            game.result = !board.in_check() ? 0.5 : (board.side_to_move() == WHITE ? blackWins : whiteWins);
            return game;
        }
        if (board.repetitions() >= 2 || board.halfmove_clock() >= 100 || board.is_insufficient_material()
            || board.fullmove_number() > 200)
            return game;  // a draw (the result is already 0.5)

        const std::pair<Move, int> found = search_move(board, limits, tt);
        const Move move = found.first;
        const int score = found.second;
        const int whiteView = board.side_to_move() == WHITE ? score : -score;

        // 3. Keep this position?
        const bool quiet = !board.in_check() && !move.is_capture() && !move.is_promotion() && !is_mate_score(score);
        if (quiet && random() % KEEP_ONE_IN == 0)
            game.fens.push_back(board.fen());

        // Stop early when the game is decided: a big advantage for the same
        // side 6 times in a row, or a score near 0 for 12 moves late in the game.
        if (std::abs(whiteView) >= 1000) {
            const int side = whiteView > 0 ? 1 : -1;
            winStreak = (side == winningSide) ? winStreak + 1 : 1;
            winningSide = side;
            if (winStreak >= 6) {
                game.result = side > 0 ? whiteWins : blackWins;
                return game;
            }
        } else {
            winStreak = 0;
        }
        drawStreak = (board.fullmove_number() >= 40 && std::abs(score) <= 10) ? drawStreak + 1 : 0;
        if (drawStreak >= 12)
            return game;

        board.make_move(move);
    }
}

}  // namespace

int main(int argc, char* argv[]) {
    init_attack_tables();
    const int games = argc > 1 ? std::max(1, std::atoi(argv[1])) : 20000;
    const std::string path = argc > 2 ? argv[2] : "positions.txt";
    const std::uint64_t nodes = argc > 3 ? std::uint64_t(std::max(100ll, std::atoll(argv[3]))) : 8000;
    const int first = argc > 4 ? std::max(0, std::atoi(argv[4])) : 0;
    const int threads = std::max(1, int(std::thread::hardware_concurrency()) - 2);

    std::ofstream out(path);
    if (!out) {
        std::cout << "could not write " << path << '\n';
        return 1;
    }
    std::cout << "playing " << games << " games (from number " << first << "), " << nodes << " positions per move, " << threads
              << " at a time, into " << path << '\n' << std::flush;

    std::atomic<int> next{ 0 };
    std::mutex lock;  // for the file, the counts and the progress line
    long saved = 0;
    int finished = 0, whiteWins = 0, draws = 0, blackWins = 0;
    const auto start = std::chrono::steady_clock::now();
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            TranspositionTable tt(16);
            for (int number; (number = next++) < games;) {
                const Game game = play_game(unsigned(first + number), nodes, tt);
                const char* result = game.result == 1.0 ? "1.0" : game.result == 0.0 ? "0.0" : "0.5";
                std::lock_guard<std::mutex> guard(lock);
                for (const std::string& fen : game.fens)
                    out << fen << " [" << result << "]\n";
                saved += long(game.fens.size());
                (game.result == 1.0 ? whiteWins : game.result == 0.0 ? blackWins : draws)++;
                if (++finished % 500 == 0 || finished == games) {
                    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start).count();
                    std::cout << finished << " games (White won " << whiteWins << ", drawn " << draws << ", Black won "
                              << blackWins << "), " << saved << " positions, " << seconds << " s\n" << std::flush;
                }
            }
        });
    for (std::thread& t : pool)
        t.join();
    return 0;
}
