#include "board.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <format>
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

// Which castling rights survive a move that starts or ends on square s.
// A king leaving its home square loses both of its rights; a rook leaving
// its corner, or being captured there, loses that side's right. Any other
// square keeps everything (~0 has every bit set).
int rights_kept(Square s) {
    switch (s) {
        case E1: return ~(WHITE_OO | WHITE_OOO);
        case H1: return ~WHITE_OO;
        case A1: return ~WHITE_OOO;
        case E8: return ~(BLACK_OO | BLACK_OOO);
        case H8: return ~BLACK_OO;
        case A8: return ~BLACK_OOO;
        default: return ~0;
    }
}

// Where the rook starts and ends when castling. The king's move tells us
// which side: kingside castling puts the king on the g-file, so the rook
// goes h-file -> f-file; queenside, a-file -> d-file. Same rank as the king.
void castling_rook_squares(Move m, Square& rookFrom, Square& rookTo) {
    int rank = rank_of(m.to());
    if (m.flag() == KING_CASTLE) {
        rookFrom = make_square(7, rank);
        rookTo = make_square(5, rank);
    } else {
        rookFrom = make_square(0, rank);
        rookTo = make_square(3, rank);
    }
}

// The square of the pawn taken by an en passant capture: not the square the
// capturing pawn lands on, but the one just behind it (where the enemy
// pawn stopped after its double push).
Square ep_victim_square(Square to, Color us) {
    return Square(us == WHITE ? to - 8 : to + 8);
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
    history.clear();
    psq = Score{};
    phase = 0;
    zobristKey = 0;
}

// put_piece and remove_piece are the only places pieces get added or taken
// away. Each updates all three views of the board together, so they always
// agree. They also keep the evaluation totals up to date: a piece arriving
// adds its value and square bonus, a piece leaving takes them away again.
// Because undo_move goes through these same two functions, taking a move
// back restores the totals automatically.
// The key's piece part works the same way: XOR the piece's number in when it
// arrives, XOR the same number again when it leaves (which cancels it out).
void Board::put_piece(Piece p, Square s) {
    Bitboard b = square_bb(s);
    byPiece[p] |= b;           // set bit s in this piece's bitboard
    byColor[color_of(p)] |= b; // ...and in its color's bitboard
    mailbox[s] = p;
    psq += PSQT[p][s];
    phase += PHASE_WEIGHT[type_of(p)];
    zobristKey ^= ZOBRIST.piece[p][s];
}

void Board::remove_piece(Square s) {
    Piece p = mailbox[s];
    Bitboard b = square_bb(s);
    byPiece[p] &= ~b;           // clear bit s: AND with everything except s
    byColor[color_of(p)] &= ~b;
    mailbox[s] = NO_PIECE;
    psq -= PSQT[p][s];
    phase -= PHASE_WEIGHT[type_of(p)];
    zobristKey ^= ZOBRIST.piece[p][s];
}

bool Board::en_passant_possible() const {
    // A pawn of the side to move that could capture onto the en passant
    // square stands exactly where a pawn of the *other* color on that square
    // would attack (the same trick as attackers_to).
    return epSquare != NO_SQUARE
        && (pawn_attacks(opposite(sideToMove), epSquare) & pieces(sideToMove, PAWN)) != 0;
}

Key Board::state_key() const {
    Key k = ZOBRIST.castling[castling];
    if (en_passant_possible())
        k ^= ZOBRIST.enPassantFile[file_of(epSquare)];
    if (sideToMove == BLACK)
        k ^= ZOBRIST.blackToMove;
    return k;
}

Key Board::key_from_scratch() const {
    Key k = 0;
    for (int s = 0; s < SQUARE_NB; ++s)
        if (mailbox[s] != NO_PIECE)
            k ^= ZOBRIST.piece[mailbox[s]][s];
    return k ^ state_key();
}

// Has this position occurred before? Each entry in `history` holds the key
// from before its move, so history[n - k].key is the position k plies ago.
//   - Only every second entry can match: the side to move must be the same.
//   - The nearest candidate is 4 plies back. (2 plies back would mean both
//     sides' moves cancelled out, which no move can do.)
//   - Pawn moves and captures can't be undone, so nothing before the last one
//     can repeat. The halfmove clock says how long ago that was.
int Board::repetitions() const {
    const int n = int(history.size());
    const int lookBack = std::min(halfmoveClock, n);
    int count = 0;
    for (int k = 4; k <= lookBack; k += 2)
        if (history[n - k].key == zobristKey)
            ++count;
    return count;
}

// The rules only make the *third* occurrence a draw. But inside the search,
// a single repeat is scored as a draw: if a position comes back, whoever
// steered it back could do the same again, and again, so it's a draw if
// that side wants one. Scoring it 0 straight away also stops the search
// going round in circles.
// Positions from the real game, before the search began, are different: the
// players may not want to repeat them. Those only count as a draw when this
// would be the third time.
bool Board::is_repetition(int searchPly) const {
    const int n = int(history.size());
    const int lookBack = std::min(halfmoveClock, n);
    int earlierInGame = 0;
    for (int k = 4; k <= lookBack; k += 2) {
        if (history[n - k].key != zobristKey)
            continue;
        if (k <= searchPly)
            return true;  // repeats a position from inside the search
        if (++earlierInGame == 2)
            return true;  // third time, counting the real game
    }
    return false;
}

void Board::move_piece(Square from, Square to) {
    Piece p = mailbox[from];
    remove_piece(from);
    put_piece(p, to);
}

void Board::make_move(Move m) {
    const Color us = sideToMove;
    const Square from = m.from();
    const Square to = m.to();
    const MoveFlag flag = m.flag();
    const Piece moving = mailbox[from];

    // Save what undo_move will need, before anything changes.
    UndoInfo undo{ m, NO_PIECE, castling, epSquare, halfmoveClock, zobristKey };

    // The key: the pieces' part is kept by put_piece/remove_piece below. The
    // rest (castling, en passant, side to move) is taken out now, and the
    // new version is put back in at the end, once everything has changed.
    zobristKey ^= state_key();

    // 1. Take the captured piece off the board. For en passant it isn't on
    //    the target square but just behind it.
    if (flag == EP_CAPTURE) {
        Square victim = ep_victim_square(to, us);
        undo.captured = mailbox[victim];
        remove_piece(victim);
    } else if (m.is_capture()) {
        undo.captured = mailbox[to];
        remove_piece(to);
    }

    // 2. Move the piece. A promoting pawn is replaced by its new piece.
    remove_piece(from);
    put_piece(m.is_promotion() ? make_piece(us, m.promotion_type()) : moving, to);

    // 3. Castling also moves the rook.
    if (flag == KING_CASTLE || flag == QUEEN_CASTLE) {
        Square rookFrom, rookTo;
        castling_rook_squares(m, rookFrom, rookTo);
        move_piece(rookFrom, rookTo);
    }

    // 4. Castling rights: anything touching a king or rook home square
    //    removes the rights tied to it (see rights_kept).
    castling &= rights_kept(from) & rights_kept(to);

    // 5. En passant is only possible right after a double push, onto the
    //    square the pawn skipped over: halfway between from and to.
    epSquare = (flag == DOUBLE_PAWN_PUSH) ? Square((from + to) / 2) : NO_SQUARE;

    // 6. Move counters.
    if (type_of(moving) == PAWN || undo.captured != NO_PIECE)
        halfmoveClock = 0;
    else
        ++halfmoveClock;
    if (us == BLACK)
        ++fullmoveNumber;

    sideToMove = opposite(us);
    zobristKey ^= state_key();
    history.push_back(undo);
}

// Exactly the steps of make_move, done backwards.
void Board::undo_move() {
    const UndoInfo undo = history.back();
    history.pop_back();

    sideToMove = opposite(sideToMove);  // back to the side that made the move
    const Color us = sideToMove;
    const Move m = undo.move;
    const Square from = m.from();
    const Square to = m.to();

    // Counters, castling rights and en passant square come straight back
    // from what was saved.
    if (us == BLACK)
        --fullmoveNumber;
    halfmoveClock = undo.halfmoveClock;
    epSquare = undo.epSquare;
    castling = undo.castling;

    // Put the castling rook back.
    if (m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE) {
        Square rookFrom, rookTo;
        castling_rook_squares(m, rookFrom, rookTo);
        move_piece(rookTo, rookFrom);
    }

    // Move the piece back. A promoted piece turns back into a pawn.
    Piece moved = mailbox[to];
    remove_piece(to);
    put_piece(m.is_promotion() ? make_piece(us, PAWN) : moved, from);

    // Return the captured piece to where it was taken.
    if (undo.captured != NO_PIECE) {
        Square where = (m.flag() == EP_CAPTURE) ? ep_victim_square(to, us) : to;
        put_piece(undo.captured, where);
    }

    // The pieces moving back changed the key, but simply putting back the
    // saved one is quicker than working out the rest.
    zobristKey = undo.key;
}

void Board::make_null_move() {
    history.push_back({ Move(), NO_PIECE, castling, epSquare, halfmoveClock, zobristKey });
    zobristKey ^= state_key();
    epSquare = NO_SQUARE;  // a pass gives up any en passant chance
    // Counting from 0 again means repetition never looks back past a pass:
    // a position from before it isn't really repeated by one after it.
    halfmoveClock = 0;
    sideToMove = opposite(sideToMove);
    zobristKey ^= state_key();
}

void Board::undo_null_move() {
    const UndoInfo undo = history.back();
    history.pop_back();
    sideToMove = opposite(sideToMove);
    epSquare = undo.epSquare;
    halfmoveClock = undo.halfmoveClock;
    zobristKey = undo.key;
}

bool Board::is_insufficient_material() const {
    // A pawn can still promote, and a rook or queen can mate on its own.
    if (pieces(PAWN) | pieces(ROOK) | pieces(QUEEN))
        return false;
    // One knight or bishop (or nothing) can't mate.
    const Bitboard minors = pieces(KNIGHT) | pieces(BISHOP);
    if (std::popcount(minors) <= 1)
        return true;
    // Several minor pieces: mate is possible (with help from the losing
    // side, which is enough to keep the game going), unless they're all
    // bishops on one color of square, which can never cover the other color.
    if (pieces(KNIGHT))
        return false;
    constexpr Bitboard DARK_SQUARES = 0xAA55AA55AA55AA55ULL;  // a1, c1, ..., b2, d2, ...
    const Bitboard bishops = pieces(BISHOP);
    return (bishops & DARK_SQUARES) == 0 || (bishops & ~DARK_SQUARES) == 0;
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

    // The pieces are in the key already (put_piece); add the rest.
    zobristKey ^= state_key();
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
Bitboard Board::attackers_to(Square s, Bitboard occ) const {
    return (pawn_attacks(BLACK, s) & pieces(W_PAWN))
         | (pawn_attacks(WHITE, s) & pieces(B_PAWN))
         | (knight_attacks(s) & pieces(KNIGHT))
         | (king_attacks(s) & pieces(KING))
         | (bishop_attacks(s, occ) & (pieces(BISHOP) | pieces(QUEEN)))
         | (rook_attacks(s, occ) & (pieces(ROOK) | pieces(QUEEN)));
}

// Finding pins, in two steps:
//   1. Pretend the board is empty and look outward from the king like a
//      rook and like a bishop. Any enemy rook/queen (or bishop/queen) seen
//      that way is lined up with the king. These are "snipers".
//   2. For each sniper, look at the squares between it and the king. If
//      exactly one piece is there and it's ours, it's pinned. (None means
//      the king is in check; two or more means nothing is pinned.)
Bitboard Board::pinned_pieces(Color c) const {
    const Square king = king_square(c);
    const Color them = opposite(c);

    Bitboard snipers = (rook_attacks(king, 0) & (pieces(them, ROOK) | pieces(them, QUEEN)))
                     | (bishop_attacks(king, 0) & (pieces(them, BISHOP) | pieces(them, QUEEN)));

    Bitboard pinned = 0;
    while (snipers) {
        Square sniper = pop_lsb(snipers);
        Bitboard inBetween = between_bb(king, sniper) & occupied();
        if (std::popcount(inBetween) == 1 && (inBetween & pieces(c)))
            pinned |= inBetween;
    }
    return pinned;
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
        << "FEN          : " << fen() << '\n'
        << std::format("Key          : {:016X}\n", zobristKey);
    const int seen = repetitions();
    if (seen > 0) {
        const int time = seen + 1;
        out << "Repetition   : " << time << (time == 2 ? "nd" : time == 3 ? "rd" : "th")
            << " time this position has appeared" << (time >= 3 ? " (a draw by threefold repetition)" : "") << '\n';
    }
    return out.str();
}
