// Tests for positions set up by hand (src/setup.h): reading them, writing
// them, and the reasons a position can't happen in a game.
// Prints "all checks passed", or each check that failed.

#include <cstdio>
#include <string>

#include "bitboard.h"
#include "setup.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

// What setup_problem says about this FEN ("unreadable" if read_setup can't read it).
static std::string problem(const char* fen) {
    const std::optional<Setup> setup = read_setup(fen);
    return setup ? setup_problem(*setup) : "unreadable";
}
static bool legal(const char* fen) { return problem(fen).empty(); }

// The FEN that comes out after reading this one.
static std::string again(const char* fen) { return setup_fen(*read_setup(fen)); }

int main() {
    init_attack_tables();

    // ---- Reading and writing ----
    CHECK(again(START_FEN) == START_FEN);
    CHECK(setup_fen(setup_of(Board())) == START_FEN);
    CHECK(again("8/8/4k3/8/8/4K3/8/8") == "8/8/4k3/8/8/4K3/8/8 w - - 0 1");  // the pieces alone are enough
    CHECK(again("8/8/8/8/8/8/8/8 b") == "8/8/8/8/8/8/8/8 b - - 0 1");        // even nothing at all
    CHECK(again("kkkk4/8/8/8/8/8/8/PPPPPPPP w") == "kkkk4/8/8/8/8/8/8/PPPPPPPP w - - 0 1");  // read, if not legal
    CHECK(!read_setup(""));
    CHECK(!read_setup("8/8/8/8/8/8/8 w"));           // a rank missing
    CHECK(!read_setup("9/8/8/8/8/8/8/8 w"));         // a rank too long
    CHECK(!read_setup("8/8/8/8/8/8/8/7x w"));        // no such piece
    CHECK(!read_setup("8/8/8/8/8/8/8/8 x"));         // no such side
    CHECK(!read_setup("8/8/8/8/8/8/8/8 w KX"));      // no such right
    CHECK(!read_setup("8/8/8/8/8/8/8/8 w - z9"));    // no such square

    // ---- Castling: only with the king and rook at home ----
    CHECK(castling_possible(*read_setup(START_FEN)) == (WHITE_OO | WHITE_OOO | BLACK_OO | BLACK_OOO));
    CHECK(castling_possible(*read_setup("r3k3/8/8/8/8/8/8/4K2R w")) == (WHITE_OO | BLACK_OOO));
    CHECK(castling_possible(*read_setup("r3k3/8/8/8/8/8/8/3K3R w")) == BLACK_OOO);  // the white king has moved
    CHECK(again("r3k3/8/8/8/8/8/8/4K2R w KQkq") == "r3k3/8/8/8/8/8/8/4K2R w Kq - 0 1");

    // ---- En passant: only right after a pawn's double step, and when a pawn can take ----
    {
        const Setup afterE4 = *read_setup("rnbqkbnr/pppp1ppp/8/8/3pP3/8/PPP2PPP/RNBQKBNR b KQkq");
        CHECK(en_passant_squares(afterE4) == std::vector<Square>{ E3 });
        CHECK(en_passant_squares(*read_setup("4k3/8/8/8/4P3/8/8/4K3 b")).empty());      // nobody to take it
        CHECK(en_passant_squares(*read_setup("4k3/8/8/8/3pP3/4N3/8/4K3 b")).empty());   // it can't have passed e3
        CHECK(en_passant_squares(*read_setup("4k3/8/8/3pP3/8/8/8/4K3 w")) == std::vector<Square>{ D6 });
        CHECK(en_passant_squares(*read_setup("4k3/8/8/2PpP3/8/8/8/4K3 w")) == std::vector<Square>{ D6 });  // two can take, one square
        CHECK(en_passant_squares(*read_setup("4k3/8/8/3pP3/8/8/8/4K3 b")).empty());     // White's turn would be needed
        CHECK(again("4k3/8/8/3pP3/8/8/8/4K3 w - d6") == "4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1");
        CHECK(again("4k3/8/8/3pP3/8/8/8/4K3 w - c6") == "4k3/8/8/3pP3/8/8/8/4K3 w - - 0 1");  // not possible: dropped
    }

    // ---- What's legal ----
    CHECK(legal(START_FEN));
    CHECK(legal("8/8/4k3/8/8/4K3/8/8"));
    CHECK(legal("4k3/8/8/8/8/8/8/4K2R b K"));
    CHECK(legal("3qk3/8/8/8/8/8/8/3QK3 w"));                      // queens can face each other
    CHECK(legal("rnb1kbnr/pppp1ppp/8/4p3/6Pq/5P2/PPPPP2P/RNBQKBNR w KQkq"));  // checkmate is a position too
    CHECK(legal("7k/5Q2/6K1/8/8/8/8/8 b"));                         // and stalemate
    CHECK(legal("4k3/8/8/8/8/QQQ5/QQQ5/QQQ1K3 w"));                // 8 promotions plus the queen: 9 queens
    CHECK(legal("4k3/8/8/8/8/8/2B1B3/2B1K3 w"));                    // three bishops, one of them promoted
    CHECK(legal("4k3/8/8/8/8/8/8/4K2R w - - 99 80"));              // the counters don't matter
    CHECK(legal("4k3/8/8/8/1b6/8/8/R3K3 w"));                       // in check, from one piece
    CHECK(legal("4k3/8/8/8/8/3n4/8/R3K2r w"));                      // double check: a knight and a rook
    CHECK(legal("4k3/8/8/8/1b6/8/8/4K2r w"));                       // double check: a bishop and a rook

    // ---- What isn't, and the reason ----
    CHECK(problem("8/8/4k3/8/8/8/8/8") == "White has no king");
    CHECK(problem("8/8/4K3/8/8/8/8/8") == "Black has no king");
    CHECK(problem("8/8/4k3/8/8/8/8/K6K") == "White has more than one king");
    CHECK(problem("8/8/8/3kK3/8/8/8/8") == "The kings can't stand next to each other");
    CHECK(problem("8/8/8/3kK3/8/8/8/8 b") == "The kings can't stand next to each other");
    CHECK(problem("P3k3/8/8/8/8/8/8/4K3 w") == "A pawn can't stand on the first or the last rank");
    CHECK(problem("4k3/8/8/8/8/8/8/p3K3 w") == "A pawn can't stand on the first or the last rank");
    CHECK(problem("4k3/8/8/8/8/P7/PPPPPPPP/4K3 w") == "White has more than 8 pawns");
    CHECK(problem("4k3/8/8/8/8/NNNNNNNN/PPPPPPPP/RNBQKBNR w") == "White has more than 16 pieces");
    CHECK(problem("4k3/8/8/8/8/8/PPPPPPPP/RNBQKBNR w") == "");            // 16 is fine
    CHECK(problem("4k3/8/8/8/8/8/PPPPPPPP/QNBQKBNR w")
          == "White has more queens, rooks, bishops or knights than its pawns could have promoted to");  // a second queen, no pawn missing
    CHECK(problem("4k3/8/8/8/8/8/PPPPPPP1/QNBQKBNR w") == "");            // ... with one pawn missing it's fine
    CHECK(problem("4k3/8/8/8/8/QQQ5/QQQ5/QQQQK3 w")
          == "White has more queens, rooks, bishops or knights than its pawns could have promoted to");  // 10 queens: one too many
    CHECK(problem("4k3/1ppppppp/8/8/8/8/8/b1b1K3 b") == "");              // two dark bishops, one pawn missing: fine
    CHECK(problem("4k3/pppppppp/8/8/8/8/8/b1b1K3 b")
          == "Black has more queens, rooks, bishops or knights than its pawns could have promoted to");  // two dark bishops, no pawn missing
    CHECK(problem("4k3/8/8/8/8/8/8/R3K3 w") == "");
    CHECK(problem("4k3/8/8/8/8/8/8/4K2R w") == "");
    CHECK(problem("4k3/8/8/8/8/8/8/4R1K1 w") == "Black is in check, so it must be Black's turn");
    CHECK(problem("4k3/8/8/8/8/8/8/4r1K1 b") == "White is in check, so it must be White's turn");
    CHECK(problem("4k3/8/8/8/1b6/3n4/8/4K2r w") == "White is in check from 3 pieces at once, which no move can do");
    CHECK(problem("4k3/8/8/8/8/3n1n2/8/4K3 w") == "White is in check from two pieces that no single move could have both given check with");
    CHECK(problem("4k3/8/8/8/8/3n4/3p4/4K3 w") == "White is in check from two pieces that no single move could have both given check with");
    CHECK(problem("unreadable") == "unreadable");

    // Whatever setup_problem lets through, the engine's own board takes.
    for (const char* fen : { START_FEN, "8/8/4k3/8/8/4K3/8/8", "4k3/8/8/8/8/3n4/8/R3K2r w", "4k3/8/8/3pP3/8/8/8/4K3 w - d6" }) {
        Board board;
        CHECK(board.set_fen(setup_fen(*read_setup(fen))));
    }

    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}
