#pragma once

#include <cstdint>

#include "board.h"

// Perft ("performance test") counts every position reached after exactly
// `depth` moves, by playing out every possible sequence of moves.
//
// It's the standard way to prove a move generator correct: the totals for
// well-known positions have been worked out by many engines and published,
// so a single missing or extra move anywhere in the tree (a wrong castling
// rule, a missed en passant, a promotion bug) shows up as a wrong number.
std::uint64_t perft(Board& board, int depth);

// Positions with published perft totals, used by the "test" command.
struct PerftCase {
    const char* name;
    const char* fen;
    int depth;
    std::uint64_t expected;
};

inline constexpr PerftCase PERFT_SUITE[] = {
    { "start",       "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 5, 4865609 },
    { "kiwipete",    "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 4, 4085603 },
    { "position 3",  "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 5, 674624 },
    { "position 4",  "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1", 4, 422333 },
    { "position 4b", "r2q1rk1/pP1p2pp/Q4n2/bbp1p3/Np6/1B3NBn/pPPP1PPP/R3K2R b KQ - 0 1", 4, 422333 },
    { "position 5",  "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 4, 2103487 },
    { "position 6",  "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10", 4, 3894594 },
};
