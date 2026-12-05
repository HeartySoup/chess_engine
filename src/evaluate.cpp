#include "evaluate.h"

#include <algorithm>
#include <bit>
#include <format>

int taper(Score s, int phase) {
    const int p = std::min(phase, PHASE_MAX);  // promotions can push it past 24
    return (s.mg * p + s.eg * (PHASE_MAX - p)) / PHASE_MAX;
}

int evaluate(const Board& board) {
    // The board's running total is from White's view. Search wants "good for
    // the side to move", so flip the sign when it's Black's turn.
    const int score = taper(board.psq_score(), board.game_phase());
    return board.side_to_move() == WHITE ? score : -score;
}

Score psq_from_scratch(const Board& board) {
    Score total;
    for (int s = 0; s < SQUARE_NB; ++s) {
        const Piece p = board.piece_on(Square(s));
        if (p != NO_PIECE)
            total += PSQT[p][s];
    }
    return total;
}

int phase_from_scratch(const Board& board) {
    int phase = 0;
    for (int pt = PAWN; pt <= KING; ++pt)
        phase += PHASE_WEIGHT[pt] * std::popcount(board.pieces(PieceType(pt)));
    return phase;
}

namespace {

// Material alone (piece values, no squares), White's view.
Score material(const Board& board) {
    Score total;
    for (int pt = PAWN; pt <= KING; ++pt) {
        const int diff = std::popcount(board.pieces(WHITE, PieceType(pt)))
                       - std::popcount(board.pieces(BLACK, PieceType(pt)));
        total += Score{PIECE_VALUE[pt].mg * diff, PIECE_VALUE[pt].eg * diff};
    }
    return total;
}

// The square bonus of the piece on s, without its value, from its own
// side's view: positive means it's a good square for that piece.
Score square_bonus(Piece p, Square s) {
    const Score whiteView = PSQT[p][s];
    const Score ownView = (color_of(p) == WHITE) ? whiteView : -whiteView;
    return ownView - PIECE_VALUE[type_of(p)];
}

// A score in centipawns written as pawns: 35 -> "+0.35".
std::string as_pawns(int cp) {
    return std::format("{:+.2f}", cp / 100.0);
}

}  // namespace

std::string eval_breakdown(const Board& board) {
    const Score total = board.psq_score();
    const Score mat = material(board);
    const Score squares = total - mat;
    const int phase = std::min(board.game_phase(), PHASE_MAX);
    const int blended = taper(total, board.game_phase());
    const int mgPercent = (phase * 100 + PHASE_MAX / 2) / PHASE_MAX;

    std::string out = "Scores are from White's view: plus is good for White.\n\n";
    out += std::format("{:<10}{:>12}{:>10}\n", "", "Middlegame", "Endgame");
    out += std::format("{:<10}{:>+12}{:>+10}\n", "Material", mat.mg, mat.eg);
    out += std::format("{:<10}{:>+12}{:>+10}\n", "Squares", squares.mg, squares.eg);
    out += std::format("{:<10}{:>+12}{:>+10}\n\n", "Total", total.mg, total.eg);

    out += std::format("Phase    : {} of {}  ->  {}% middlegame, {}% endgame\n",
                       phase, PHASE_MAX, mgPercent, 100 - mgPercent);
    out += std::format("Blended  : {:+} centipawns\n", blended);

    std::string verdict = (blended > 0) ? "White is better" : (blended < 0) ? "Black is better" : "equal";
    out += std::format("Score    : {} ({})\n", as_pawns(blended), verdict);
    out += std::format("Search   : {:+} (the same score from the side to move's view, {} to move)\n",
                       evaluate(board), board.side_to_move() == WHITE ? "White" : "Black");
    return out;
}

std::string eval_board(const Board& board) {
    const std::string line = "  +-----+-----+-----+-----+-----+-----+-----+-----+\n";
    int whiteSum = 0, blackSum = 0;

    std::string out = "Each piece's square bonus, blended for this phase.\n"
                      "Plus means a good square for that piece, whichever side it's on.\n\n";
    out += "     a     b     c     d     e     f     g     h\n" + line;
    for (int rank = 7; rank >= 0; --rank) {
        out += std::to_string(rank + 1) + " |";
        for (int file = 0; file < 8; ++file) {
            const Square s = make_square(file, rank);
            const Piece p = board.piece_on(s);
            if (p == NO_PIECE) {
                out += "     |";
                continue;
            }
            const int bonus = taper(square_bonus(p, s), board.game_phase());
            (color_of(p) == WHITE ? whiteSum : blackSum) += bonus;
            out += std::format("{}{:>+4}|", piece_to_char(p), bonus);
        }
        out += '\n' + line;
    }
    out += std::format("\nSquare bonuses: White {:+}, Black {:+}, difference {:+} (White's view)\n",
                       whiteSum, blackSum, whiteSum - blackSum);
    return out;
}
