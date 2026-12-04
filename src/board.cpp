#include "board.h"

#include <bit>
#include <charconv>
#include <sstream>

namespace {

// Parse a whole string as a non-negative integer ("12" ok, "12x" or "-1" not).
bool parse_non_negative_int(const std::string& s, int& out) {
    auto [end, err] = std::from_chars(s.data(), s.data() + s.size(), out);
    return err == std::errc() && end == s.data() + s.size() && out >= 0;
}

std::string castling_to_string(int rights) {
    std::string s;
    if (rights & WHITE_OO)  s += 'K';
    if (rights & WHITE_OOO) s += 'Q';
    if (rights & BLACK_OO)  s += 'k';
    if (rights & BLACK_OOO) s += 'q';
    return s.empty() ? "-" : s;
}

}  // namespace

Board::Board() {
    clear();
    set_fen(START_FEN);
}

void Board::clear() {
    for (Bitboard& bb : byPiece) bb = 0;
    for (Bitboard& bb : byColor) bb = 0;
    for (Piece& p : mailbox) p = NO_PIECE;
    sideToMove = WHITE;
    castling = NO_CASTLING;
    epSquare = NO_SQUARE;
    halfmoveClock = 0;
    fullmoveNumber = 1;
}

// The only place pieces get added. Updates all three views of the board
// together so they always agree.
void Board::put_piece(Piece p, Square s) {
    Bitboard b = square_bb(s);
    byPiece[p] |= b;           // set bit s in this piece's bitboard
    byColor[color_of(p)] |= b; // ...and in its color's bitboard
    mailbox[s] = p;
}

bool Board::set_fen(const std::string& fen) {
    Board backup = *this;
    clear();
    if (!parse_fen(fen)) {
        *this = backup;  // invalid FEN: put the old position back
        return false;
    }
    return true;
}

// A FEN has 6 fields separated by spaces, e.g. the starting position:
//
//   rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR  w  KQkq  -  0  1
//   |                                            |  |     |  |  |
//   1. pieces, rank 8 first, '/' between ranks   |  |     |  |  6. fullmove number
//                                 2. side to move   |     |  5. halfmove clock
//                                  3. castling rights     4. en passant square
//
// Fields 5 and 6 are optional here (many tools leave them out).
bool Board::parse_fen(const std::string& fen) {
    std::istringstream ss(fen);
    std::string placement, side, castlingStr, ep, halfmove, fullmove;
    if (!(ss >> placement >> side >> castlingStr >> ep)) return false;
    ss >> halfmove >> fullmove;

    // --- 1. Piece placement ---
    // Walk the string starting at a8 (top-left as white sees the board).
    // Letters are pieces, digits are runs of empty squares, '/' ends a rank.
    int file = 0, rank = 7;
    for (char c : placement) {
        if (c == '/') {
            if (file != 8 || rank == 0) return false;  // rank incomplete, or too many ranks
            --rank;
            file = 0;
        } else if (c >= '1' && c <= '8') {
            file += c - '0';
            if (file > 8) return false;
        } else {
            Piece p = piece_from_char(c);
            if (p == NO_PIECE || file > 7) return false;
            put_piece(p, make_square(file, rank));
            ++file;
        }
    }
    if (rank != 0 || file != 8) return false;  // must end exactly at h1

    // A position the engine can't work with: each side needs exactly one
    // king, and pawns can never stand on the first or last rank.
    if (std::popcount(byPiece[W_KING]) != 1 || std::popcount(byPiece[B_KING]) != 1) return false;
    if ((byPiece[W_PAWN] | byPiece[B_PAWN]) & (RANK_1_BB | RANK_8_BB)) return false;

    // --- 2. Side to move ---
    if (side == "w") sideToMove = WHITE;
    else if (side == "b") sideToMove = BLACK;
    else return false;

    // The side that just moved can't be in check: that would mean they left
    // their king attacked, and the side to move could capture it.
    Color justMoved = opposite(sideToMove);
    if (is_attacked(king_square(justMoved), sideToMove)) return false;

    // --- 3. Castling rights ---
    if (castlingStr != "-") {
        for (char c : castlingStr) {
            switch (c) {
                case 'K': castling |= WHITE_OO;  break;
                case 'Q': castling |= WHITE_OOO; break;
                case 'k': castling |= BLACK_OO;  break;
                case 'q': castling |= BLACK_OOO; break;
                default: return false;
            }
        }
    }
    // Drop rights that can't be real because the king or rook has left its
    // starting square. Move generation can then trust these flags blindly.
    if (mailbox[E1] != W_KING) castling &= ~(WHITE_OO | WHITE_OOO);
    if (mailbox[H1] != W_ROOK) castling &= ~WHITE_OO;
    if (mailbox[A1] != W_ROOK) castling &= ~WHITE_OOO;
    if (mailbox[E8] != B_KING) castling &= ~(BLACK_OO | BLACK_OOO);
    if (mailbox[H8] != B_ROOK) castling &= ~BLACK_OO;
    if (mailbox[A8] != B_ROOK) castling &= ~BLACK_OOO;

    // --- 4. En passant square ---
    // The square *behind* a pawn that just moved two squares, e.g. after
    // 1. e4 it is e3. So it is on rank 3 when black is to move, and on
    // rank 6 when white is to move.
    if (ep != "-") {
        epSquare = square_from_string(ep);
        if (epSquare == NO_SQUARE) return false;
        int expectedRank = (sideToMove == WHITE) ? 5 : 2;  // rank 6 or rank 3, counted from 0
        if (rank_of(epSquare) != expectedRank) return false;
    }

    // --- 5 and 6. Move counters (optional) ---
    if (!halfmove.empty() && !parse_non_negative_int(halfmove, halfmoveClock)) return false;
    if (!fullmove.empty() && !parse_non_negative_int(fullmove, fullmoveNumber)) return false;
    if (fullmoveNumber == 0) fullmoveNumber = 1;  // some tools write 0; treat it as 1

    return true;
}

// Which pieces attack square s?
//
// The trick: instead of checking every piece on the board, stand on s and
// look outward with each kind of piece. If a knight standing on s would
// attack a square that holds a knight, then that knight attacks s, because
// knight moves work the same in both directions. The same goes for kings,
// bishops, rooks and queens.
//
// Pawns are the exception, because they only capture forward. A white pawn
// attacks s if it stands where a *black* pawn on s would capture, and the
// other way around.
Bitboard Board::attackers_to(Square s) const {
    Bitboard occ = occupied();
    return (pawn_attacks(BLACK, s) & pieces(W_PAWN))
         | (pawn_attacks(WHITE, s) & pieces(B_PAWN))
         | (knight_attacks(s) & pieces(KNIGHT))
         | (king_attacks(s) & pieces(KING))
         | (bishop_attacks(s, occ) & (pieces(BISHOP) | pieces(QUEEN)))
         | (rook_attacks(s, occ) & (pieces(ROOK) | pieces(QUEEN)));
}

bool Board::is_attacked(Square s, Color by) const {
    return (attackers_to(s) & pieces(by)) != 0;
}

Bitboard Board::checkers() const {
    return attackers_to(king_square(sideToMove)) & pieces(opposite(sideToMove));
}

std::string Board::fen() const {
    std::string s;

    // Same walk as parse_fen: rank 8 down to rank 1, a-file to h-file.
    for (int rank = 7; rank >= 0; --rank) {
        int empty = 0;
        for (int file = 0; file < 8; ++file) {
            Piece p = mailbox[make_square(file, rank)];
            if (p == NO_PIECE) {
                ++empty;
                continue;
            }
            if (empty > 0) {
                s += char('0' + empty);
                empty = 0;
            }
            s += piece_to_char(p);
        }
        if (empty > 0) s += char('0' + empty);
        if (rank > 0) s += '/';
    }

    s += (sideToMove == WHITE) ? " w " : " b ";
    s += castling_to_string(castling);
    s += ' ' + square_to_string(epSquare);
    s += ' ' + std::to_string(halfmoveClock);
    s += ' ' + std::to_string(fullmoveNumber);
    return s;
}

std::string Board::to_string() const {
    std::ostringstream out;
    const char* line = "  +---+---+---+---+---+---+---+---+\n";

    out << line;
    for (int rank = 7; rank >= 0; --rank) {
        out << (rank + 1) << ' ';
        for (int file = 0; file < 8; ++file)
            out << "| " << piece_to_char(mailbox[make_square(file, rank)]) << ' ';
        out << "|\n" << line;
    }
    out << "    a   b   c   d   e   f   g   h\n\n";

    out << "Side to move : " << (sideToMove == WHITE ? "white" : "black") << '\n'
        << "Castling     : " << castling_to_string(castling) << '\n'
        << "En passant   : " << square_to_string(epSquare) << '\n'
        << "Halfmove     : " << halfmoveClock << '\n'
        << "Fullmove     : " << fullmoveNumber << '\n'
        << "Checkers     :";
    Bitboard check = checkers();
    if (!check) out << " -";
    while (check) out << ' ' << square_to_string(pop_lsb(check));
    out << '\n'
        << "FEN          : " << fen() << '\n';
    return out.str();
}
