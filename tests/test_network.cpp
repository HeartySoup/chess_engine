// Tests for the neural network (src/network.h). Prints "all checks passed", or each check that failed.
//
//   test_network                 uses the built-in network
//   test_network <file.nnue>     another one. Then also prints the evaluation of every FEN on its
//                                input, to compare with what the trainer calculates.

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "movegen.h"
#include "network.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

int main(int argc, char* argv[]) {
    init_attack_tables();
    if (argc > 1) {
        CHECK(network::load(argv[1]));
        CHECK(!network::load("no such file"));
        CHECK(network::ready());  // and the one before stays
        std::string fen;
        while (failures == 0 && std::getline(std::cin, fen)) { Board b; if (b.set_fen(fen)) std::printf("%d\n", network::evaluate(b)); }
        std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
        return failures != 0;
    }
    if (!network::ready()) { std::printf("no built-in network, nothing to test\nall checks passed\n"); return 0; }

    // Step by step or all at once: the same number, in random games with castling, captures,
    // promotions, kings crossing the middle, and looking at only some of the positions.
    std::srand(7);
    std::vector<network::Accumulator> line(300);
    long compared = 0, castled = 0, promoted = 0, enPassant = 0;
    for (int game = 0; game < 400; ++game) {
        Board b;
        for (auto& a : line) a = {};
        for (int ply = 0; ply < 250; ++ply) {
            if (std::rand() % 3) { CHECK(network::evaluate(b, line.data(), ply) == network::evaluate(b)); ++compared; }
            MoveList moves; generate_legal_moves(b, moves);
            if (moves.size() == 0 || b.is_insufficient_material() || failures > 5) break;
            Move m = moves.moves[std::rand() % moves.size()];
            for (Move other : moves) if (other.is_promotion() || other.flag() == KING_CASTLE || other.flag() == QUEEN_CASTLE || other.flag() == EP_CAPTURE) if (std::rand() % 4 == 0) m = other;
            castled += m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE; promoted += m.is_promotion(); enPassant += m.flag() == EP_CAPTURE;
            line[ply + 1].changes = network::changes_of(b, m); line[ply + 1].known[WHITE] = line[ply + 1].known[BLACK] = false;
            b.make_move(m);
        }
    }
    std::printf("%ld positions compared, %ld castlings, %ld promotions, %ld en passant\n", compared, castled, promoted, enPassant);
    CHECK(castled > 20); CHECK(promoted > 20); CHECK(enPassant > 20);

    // The same position with colors swapped (and turned over) is worth the same to the side to move.
    const char* pairs[][2] = {
        { "r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3", "rnbqkb1r/pppp1ppp/5n2/4p3/4P3/2N5/PPPP1PPP/R1BQKBNR b KQkq - 2 3" },
        { "8/5k2/8/3P4/8/8/2K5/8 w - - 0 1", "8/2k5/8/8/3p4/8/5K2/8 b - - 0 1" },
    };
    for (auto& pair : pairs) { Board a, b; a.set_fen(pair[0]); b.set_fen(pair[1]); CHECK(network::evaluate(a) == network::evaluate(b)); }
    // It knows what matters most.
    { Board b; b.set_fen("rnb1kbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"); CHECK(network::evaluate(b) > 400);
      b.set_fen("rnb1kbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR b KQkq - 0 1"); CHECK(network::evaluate(b) < -400);
      b.set_fen(START_FEN); CHECK(std::abs(network::evaluate(b)) < 80); }

    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}
