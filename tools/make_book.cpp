// make_book: writes a list of varied, balanced openings for the match tool.
//
//   make_book [count] [file]      default: 1000 openings, into openings.txt
//
// Why: a match is only as good as its openings. With few of them, games
// repeat each other, so a thousand games hold much less information than a
// thousand really different ones, and the error margins come out too small.
//
// How each opening is made:
//   1. 8 plies (4 moves for each side), one at a time. At each step, every
//      legal move is scored with a short search, and one is picked at random
//      among those within 30 centipawns of the best. So: real-looking moves,
//      some unusual ones, but no blunders.
//   2. The final position is searched deeper, and kept only if neither side
//      is clearly better (within 50 centipawns): no game should be decided
//      by its opening.
//   3. Each position is kept once (two move orders can reach the same one).
//
// Opening number i always uses random seed 2026 + i, so the same program
// always writes the same book, however many threads share the work.

#include <algorithm>
#include <atomic>
#include <format>
#include <fstream>
#include <iostream>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "movegen.h"
#include "search.h"

namespace {

constexpr int PLIES = 8;
constexpr int SENSIBLE_MARGIN = 30;  // centipawns below the best move that still count as sensible
constexpr int QUICK_DEPTH = 4;       // the search that scores each candidate move
constexpr int CHECK_DEPTH = 8;       // the search that checks the final position is balanced
constexpr int BALANCED = 50;         // how far from 0 the final score may be
constexpr unsigned SEED = 2026;

// The score of the position for the side to move, from a search to `depth`.
int search_score(const Board& board, int depth, TranspositionTable& tt) {
    MoveList legal;
    generate_legal_moves(board, legal);
    if (legal.size() == 0)
        return board.in_check() ? -MATE_SCORE : 0;  // checkmated, or stalemate
    SearchLimits limits;
    limits.depth = depth;
    std::atomic<bool> neverStop{false};
    int score = 0;
    search(board, limits, SearchOptions{}, tt, neverStop, [&](const SearchReport& r) { score = r.score; });
    return score;
}

// One attempt at an opening.
struct Attempt {
    enum Outcome { GOOD, MATED, UNBALANCED } outcome = GOOD;
    std::string moves;  // UCI, separated by spaces
    Key key = 0;        // of the final position
};

Attempt make_opening(unsigned number) {
    std::mt19937 random(SEED + number);
    TranspositionTable noTable(0);  // the quick searches: without a table, each gives the same answer every time
    Attempt a;
    Board board;
    for (int ply = 0; ply < PLIES; ++ply) {
        MoveList legal;
        generate_legal_moves(board, legal);
        if (legal.size() == 0) {
            a.outcome = Attempt::MATED;  // a quick mate (it can happen after odd moves): no use as an opening
            return a;
        }
        // Score every move, from the mover's view: minus the opponent's score after it.
        std::vector<std::pair<Move, int>> scored;
        int best = -INFINITE_SCORE;
        for (Move m : legal) {
            board.make_move(m);
            const int score = -search_score(board, QUICK_DEPTH, noTable);
            board.undo_move();
            scored.push_back({ m, score });
            best = std::max(best, score);
        }
        std::vector<Move> sensible;
        for (auto [m, score] : scored)
            if (score >= best - SENSIBLE_MARGIN)
                sensible.push_back(m);
        const Move pick = sensible[std::uniform_int_distribution<std::size_t>(0, sensible.size() - 1)(random)];
        a.moves += (a.moves.empty() ? "" : " ") + pick.to_uci();
        board.make_move(pick);
    }
    a.key = board.key();
    TranspositionTable table(16);
    if (std::abs(search_score(board, CHECK_DEPTH, table)) > BALANCED)
        a.outcome = Attempt::UNBALANCED;
    return a;
}

}  // namespace

int main(int argc, char* argv[]) {
    init_attack_tables();
    const int count = argc > 1 ? std::max(1, std::atoi(argv[1])) : 1000;
    const std::string path = argc > 2 ? argv[2] : "openings.txt";
    const int threads = std::max(1, int(std::thread::hardware_concurrency()) - 2);

    std::set<Key> seen;
    std::vector<std::string> book;
    int tried = 0, duplicates = 0, unbalanced = 0, mated = 0;

    // Work in batches: make a batch of attempts at the same time, then go
    // through them in order, keeping the good ones, until there are enough.
    while (int(book.size()) < count) {
        std::vector<Attempt> batch(threads * 4);
        std::atomic<int> next{0};
        std::vector<std::thread> pool;
        for (int t = 0; t < threads; ++t)
            pool.emplace_back([&] {
                for (int i; (i = next++) < int(batch.size());)
                    batch[i] = make_opening(unsigned(tried + i));
            });
        for (std::thread& t : pool)
            t.join();
        tried += int(batch.size());

        for (const Attempt& a : batch) {
            if (int(book.size()) == count)
                break;
            if (a.outcome == Attempt::MATED) ++mated;
            else if (a.outcome == Attempt::UNBALANCED) ++unbalanced;
            else if (!seen.insert(a.key).second) ++duplicates;
            else book.push_back(a.moves);
        }
        std::cout << book.size() << " of " << count << " openings\n" << std::flush;
    }

    std::ofstream out(path);
    if (!out) {
        std::cout << "could not write " << path << '\n';
        return 1;
    }
    out << "# Openings for the match tool (tools/match.cpp), made by make_book (tools/make_book.cpp).\n"
        << "# " << count << " openings of " << PLIES << " plies: each move picked at random among those within "
        << SENSIBLE_MARGIN << " centipawns\n"
        << "# of the best (depth-" << QUICK_DEPTH << " search), each final position balanced to within "
        << BALANCED << " centipawns\n"
        << "# (depth-" << CHECK_DEPTH << " search) and different from all the others.\n";
    for (const std::string& line : book)
        out << line << '\n';
    std::cout << std::format("wrote {} openings to {} (of the attempts used, {} were unbalanced, {} repeated an "
                             "earlier position, {} ended in a quick mate)\n",
                             book.size(), path, unbalanced, duplicates, mated);
    return 0;
}
