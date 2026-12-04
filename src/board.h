#pragma once

#include <string>

#include "bitboard.h"
#include "types.h"

inline constexpr char START_FEN[] = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

// A complete chess position.
//
// The pieces are stored twice, in two different shapes, because each shape
// answers a different question quickly:
//   - bitboards ("where are all the white knights?")  -> fast move generation
//   - mailbox, a 64-entry array ("what is on e4?")    -> fast lookups
// Because the same information lives in two places, every change to the
// pieces must go through put_piece() so the two can never disagree.
class Board {
public:
    Board();  // sets up the standard starting position

    // Load a position from FEN. If the FEN is invalid, returns false and
    // leaves the board exactly as it was.
    bool set_fen(const std::string& fen);

    // Write the position back out as FEN.
    std::string fen() const;

    // ASCII diagram plus the rest of the position, for debugging.
    std::string to_string() const;

    // --- Questions you can ask the board ---
    Piece piece_on(Square s) const { return mailbox[s]; }
    Bitboard pieces(Piece p) const { return byPiece[p]; }
    Bitboard pieces(Color c, PieceType pt) const { return byPiece[make_piece(c, pt)]; }
    Bitboard pieces(Color c) const { return byColor[c]; }
    Bitboard pieces(PieceType pt) const {  // both colors, e.g. pieces(ROOK) = all rooks
        return byPiece[make_piece(WHITE, pt)] | byPiece[make_piece(BLACK, pt)];
    }
    Bitboard occupied() const { return byColor[WHITE] | byColor[BLACK]; }
    Square king_square(Color c) const { return lsb(pieces(c, KING)); }

    // --- Attacks ---
    // Every piece, of either color, that attacks square s.
    Bitboard attackers_to(Square s) const;
    // Does any piece of color `by` attack square s?
    bool is_attacked(Square s, Color by) const;
    // The enemy pieces giving check to the side to move (empty if not in check).
    Bitboard checkers() const;
    bool in_check() const { return checkers() != 0; }

    Color side_to_move() const { return sideToMove; }
    int castling_rights() const { return castling; }
    Square ep_square() const { return epSquare; }
    int halfmove_clock() const { return halfmoveClock; }
    int fullmove_number() const { return fullmoveNumber; }

private:
    void clear();
    void put_piece(Piece p, Square s);
    bool parse_fen(const std::string& fen);

    // Piece placement
    Bitboard byPiece[PIECE_NB];   // one bitboard per piece, e.g. byPiece[W_KNIGHT]
    Bitboard byColor[COLOR_NB];   // all white pieces / all black pieces
    Piece mailbox[SQUARE_NB];     // what is on each square (NO_PIECE if empty)

    // The rest of the position
    Color sideToMove;
    int castling;        // CastlingRight flags OR'd together
    Square epSquare;     // square a pawn can capture onto en passant, or NO_SQUARE
    int halfmoveClock;   // moves since the last capture or pawn move (50-move rule)
    int fullmoveNumber;  // starts at 1, goes up after each black move 
};
