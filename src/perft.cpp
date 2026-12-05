#include "perft.h"

#include "movegen.h"

std::uint64_t perft(Board& board, int depth) {
    if (depth == 0) return 1;

    MoveList moves;
    generate_legal_moves(board, moves);

    // "Bulk counting": one move before the end, there's no need to play each
    // move just to count the position it leads to. The length of the list is
    // already the answer. This makes perft several times faster.
    if (depth == 1) return moves.size();

    std::uint64_t nodes = 0;
    for (Move m : moves) {
        board.make_move(m);
        nodes += perft(board, depth - 1);
        board.undo_move();
    }
    return nodes;
}
