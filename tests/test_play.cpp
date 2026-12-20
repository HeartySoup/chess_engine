// Tests for what a computer opponent needs besides the engine: the opening
// names (openings.h) and the levels (levels.h). Prints "all checks passed",
// or each check that failed.

#include <cstdio>
#include <random>
#include <set>
#include <sstream>
#include <string>

#include "bitboard.h"
#include "levels.h"
#include "movegen.h"
#include "notation.h"
#include "openings.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)
#define CHECK_NAME(moves, expected) do { const std::string name_ = opening_of_game(after(moves)); \
    if (name_ != (expected)) { std::printf("FAIL line %d: it's called \"%s\"\n", __LINE__, name_.c_str()); ++failures; } } while (0)

static Board after(const std::string& moves) {
    Board board;
    std::istringstream words(moves);
    for (std::string word; words >> word;) {
        std::string error;
        const Move move = parse_san(board, word, error);
        if (move.is_null()) { std::printf("FAIL: %s in %s\n", word.c_str(), moves.c_str()); ++failures; break; }
        board.make_move(move);
    }
    return board;
}

int main() {
    init_attack_tables();

    // ---- Names ----
    CHECK_NAME("", "");
    CHECK_NAME("e4", "King's Pawn Opening");
    CHECK_NAME("e4 c5 Nf3 d6 d4 cxd4 Nxd4 Nf6 Nc3 a6", "Sicilian Defence: Najdorf Variation");
    CHECK_NAME("e4 c5 Nf3 d6 d4 cxd4 Nxd4 Nf6 Nc3 a6 h4 h5", "Sicilian Defence: Najdorf Variation");  // the last one it knew
    CHECK_NAME("c4 e6 d4 d5", "Queen's Gambit Declined");       // another order
    CHECK_NAME("d4 d5 e4 e6", "French Defence");
    CHECK_NAME("d4 e6 e4 d5 Nc3 Bb4", "French Defence: Winawer Variation");
    CHECK_NAME("a3 a6 a4", "Anderssen's Opening");
    CHECK(opening_at(after("a3 a6 a4")).empty());
    Board middle; CHECK(middle.set_fen("4k3/8/8/8/8/8/8/4K3 w - - 0 1")); CHECK(opening_of_game(middle).empty());

    // ---- Moves from the list: always legal, not always the same, mostly the usual ones ----
    std::mt19937 random(1);
    std::set<std::string> firstMoves;
    int usual = 0;
    for (int game = 0; game < 2000; ++game) {
        Board board;
        while (true) {
            const Move move = opening_move(board, random);
            if (move.is_null()) break;
            MoveList legal;
            generate_legal_moves(board, legal);
            bool found = false;
            for (Move m : legal) found = found || m == move;
            CHECK(found);
            if (!found) break;
            if (board.moves_made() == 0) { firstMoves.insert(move.to_uci()); usual += move.to_uci() == "e2e4" || move.to_uci() == "d2d4"; }
            board.make_move(move);
        }
        CHECK(!opening_at(board).empty());  // it stops where an opening ends
    }
    CHECK(firstMoves.size() > 10); CHECK(usual > 1600);

    // ---- Levels ----
    CHECK(levels().size() >= 3);
    for (const Level& level : levels()) CHECK((level.depth > 0) != (level.milliseconds > 0));
    for (std::size_t i = 1; i < levels().size(); ++i) CHECK(levels()[i].mistake <= levels()[i - 1].mistake);
    for (int i = 0; i < 100; ++i) CHECK(choose({ 50, 49, -200 }, 0, random) == 0);  // no mistakes: the best
    int count[3] = {};
    for (int i = 0; i < 10000; ++i) ++count[choose({ 50, 0, -1000 }, 80, random)];
    CHECK(count[0] > count[1]); CHECK(count[1] > 2000); CHECK(count[2] == 0);       // but nothing absurd
    CHECK(choose({ -30000 }, 160, random) == 0);

    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}
