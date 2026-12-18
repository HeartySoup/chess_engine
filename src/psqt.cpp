#include "psqt.h"

namespace {

// Builds PSQT from the piece values and square tables in eval_values.h. It's
// constexpr, so the compiler runs it while compiling and bakes the finished
// table into the program.
constexpr PieceSquareTable build_psqt() {
    PieceSquareTable table{};
    for (int pt = PAWN; pt <= KING; ++pt) {
        for (int s = 0; s < SQUARE_NB; ++s) {
            // Our squares count from a1 (a1 = 0, h8 = 63, see types.h), but
            // the tables are drawn from rank 8 down. Flipping the rank turns
            // one into the other, and s ^ 56 flips the rank: 56 is binary
            // 111000, the three bits that hold the rank. e2 (12) <-> e7 (52).
            //
            //   White piece on s: look up s ^ 56 (e.g. a1 is the bottom-left
            //                     entry of the drawing).
            //   Black piece on s: Black sees the board upside down, so a black
            //                     piece on e7 is "on e2" from its own side.
            //                     The two flips cancel out: look up s itself.
            const Score white = EVAL_VALUES.psq[pt][s ^ 56];
            const Score black = EVAL_VALUES.psq[pt][s];

            table[make_piece(WHITE, PieceType(pt))][s] = PIECE_VALUE[pt] + white;
            table[make_piece(BLACK, PieceType(pt))][s] = -(PIECE_VALUE[pt] + black);  // minus: White's view
        }
    }
    return table;
}

}  // namespace

// constinit makes the compiler promise the table is finished at compile
// time. If build_psqt() ever couldn't run while compiling, the build would
// fail instead of quietly running it when the program starts.
constinit const PieceSquareTable PSQT = build_psqt();
