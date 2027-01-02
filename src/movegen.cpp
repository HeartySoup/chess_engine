#include "movegen.h"

#include <bit>
#include <initializer_list>

namespace {

// Adds a move from `from` to every square in `targets`.
void add_moves(MoveList& list, Square from, Bitboard targets, MoveFlag flag) {
    while (targets)
        list.add(Move(from, pop_lsb(targets), flag));
}

// Pawn moves are made for all pawns at once, by shifting the whole pawn
// bitboard. That tells us where each move lands but not where it started.
// But every pawn in that shift moved by the same offset, so the starting
// square is simply  to - offset.
void add_pawn_moves(MoveList& list, Bitboard targets, int offset, MoveFlag flag) {
    while (targets) {
        Square to = pop_lsb(targets);
        list.add(Move(Square(to - offset), to, flag));
    }
}

// The same, but each landing square becomes four moves, one per piece the
// pawn can promote to.
void add_promotions(MoveList& list, Bitboard targets, int offset, bool capture) {
    // The promotion flags come in order knight, bishop, rook, queen, so
    // adding 0..3 to the knight flag gives each piece.
    int knightFlag = capture ? KNIGHT_PROMO_CAPTURE : KNIGHT_PROMO;
    while (targets) {
        Square to = pop_lsb(targets);
        Square from = Square(to - offset);
        for (int piece = 3; piece >= 0; --piece)  // queen first: almost always the best choice
            list.add(Move(from, to, MoveFlag(knightFlag + piece)));
    }
}

// noisyOnly: just the captures and queen promotions.
void generate_pawn_moves(const Board& board, MoveList& list, bool noisyOnly = false) {
    const Color us = board.side_to_move();
    const Color them = opposite(us);

    // Written from white's point of view; for black, "up" is down the board.
    const Direction up     = (us == WHITE) ? NORTH : SOUTH;
    const Direction upWest = (us == WHITE) ? NORTH_WEST : SOUTH_WEST;
    const Direction upEast = (us == WHITE) ? NORTH_EAST : SOUTH_EAST;
    const Bitboard thirdRank   = (us == WHITE) ? RANK_3_BB : RANK_6_BB;  // where a first step from the start lands
    const Bitboard seventhRank = (us == WHITE) ? RANK_7_BB : RANK_2_BB;  // pawns here promote next move

    const Bitboard empty = ~board.occupied();
    const Bitboard enemies = board.pieces(them);
    const Bitboard pawns = board.pieces(us, PAWN);
    const Bitboard promoting = pawns & seventhRank;
    const Bitboard others = pawns & ~seventhRank;

    // Pushes: move every pawn up one square at once, keep those that land on
    // an empty square.
    if (!noisyOnly) {
        Bitboard singles = shift(others, up) & empty;
        // Double pushes: a pawn that just stepped onto the third rank must have
        // started on its home rank, so it may step once more.
        Bitboard doubles = shift(singles & thirdRank, up) & empty;
        add_pawn_moves(list, singles, up, QUIET);
        add_pawn_moves(list, doubles, 2 * up, DOUBLE_PAWN_PUSH);
    }

    // Captures: shift diagonally, keep those that land on an enemy piece.
    add_pawn_moves(list, shift(others, upWest) & enemies, upWest, CAPTURE);
    add_pawn_moves(list, shift(others, upEast) & enemies, upEast, CAPTURE);

    // Promotions: the same three kinds of move, but each becomes four moves.
    if (noisyOnly) add_pawn_moves(list, shift(promoting, up) & empty, up, QUEEN_PROMO);
    else add_promotions(list, shift(promoting, up) & empty, up, false);
    add_promotions(list, shift(promoting, upWest) & enemies, upWest, true);
    add_promotions(list, shift(promoting, upEast) & enemies, upEast, true);

    // En passant, using the same reverse trick as attackers_to: our pawns
    // that can capture onto the en passant square are exactly the squares an
    // enemy pawn standing there would attack.
    Square ep = board.ep_square();
    if (ep != NO_SQUARE) {
        Bitboard capturers = pawn_attacks(them, ep) & pawns;
        while (capturers)
            list.add(Move(pop_lsb(capturers), ep, EP_CAPTURE));
    }
}

// Knights, bishops, rooks, queens and the king all work the same way: the
// squares the piece attacks, minus squares holding our own pieces. Attacked
// enemy pieces become captures, attacked empty squares become quiet moves.
void generate_piece_moves(const Board& board, MoveList& list, bool noisyOnly = false) {
    const Color us = board.side_to_move();
    const Bitboard occupied = board.occupied();
    const Bitboard enemies = board.pieces(opposite(us));
    const Bitboard empty = ~occupied;

    for (PieceType pt : { KNIGHT, BISHOP, ROOK, QUEEN, KING }) {
        Bitboard ours = board.pieces(us, pt);
        while (ours) {
            Square from = pop_lsb(ours);
            Bitboard attacks = piece_attacks(make_piece(us, pt), from, occupied);
            add_moves(list, from, attacks & enemies, CAPTURE);
            if (!noisyOnly) add_moves(list, from, attacks & empty, QUIET);
        }
    }
}

// The squares involved in each of the four castling moves.
struct CastlingMove {
    CastlingRight right;
    Square kingFrom, kingTo;
    Bitboard mustBeEmpty;  // every square between king and rook
    Bitboard kingPath;     // where the king starts, crosses and lands: none may be attacked
    MoveFlag flag;
};

constexpr CastlingMove CASTLING_MOVES[4] = {
    { WHITE_OO,  E1, G1, square_bb(F1) | square_bb(G1),
                         square_bb(E1) | square_bb(F1) | square_bb(G1), KING_CASTLE },
    { WHITE_OOO, E1, C1, square_bb(B1) | square_bb(C1) | square_bb(D1),
                         square_bb(E1) | square_bb(D1) | square_bb(C1), QUEEN_CASTLE },
    { BLACK_OO,  E8, G8, square_bb(F8) | square_bb(G8),
                         square_bb(E8) | square_bb(F8) | square_bb(G8), KING_CASTLE },
    { BLACK_OOO, E8, C8, square_bb(B8) | square_bb(C8) | square_bb(D8),
                         square_bb(E8) | square_bb(D8) | square_bb(C8), QUEEN_CASTLE },
};
// Note for queenside: b1 (or b8) must be empty, but it may be attacked,
// because the king never crosses it. Only the rook does.

void generate_castling(const Board& board, MoveList& list) {
    const Color us = board.side_to_move();
    const int ourRights = (us == WHITE) ? (WHITE_OO | WHITE_OOO) : (BLACK_OO | BLACK_OOO);

    for (const CastlingMove& c : CASTLING_MOVES) {
        if (!(c.right & ourRights)) continue;                  // the other side's castling
        if (!(board.castling_rights() & c.right)) continue;    // right already lost
        if (board.occupied() & c.mustBeEmpty) continue;        // something in the way

        bool safe = true;
        for (Bitboard path = c.kingPath; path && safe; )
            if (board.is_attacked(pop_lsb(path), opposite(us)))
                safe = false;
        if (safe)
            list.add(Move(c.kingFrom, c.kingTo, c.flag));
    }
}

}  // namespace

void generate_pseudo_legal_moves(const Board& board, MoveList& list) {
    generate_pawn_moves(board, list);
    generate_piece_moves(board, list);
    generate_castling(board, list);
}

// Adds the candidates that don't leave their own king in check.
static void add_legal(const Board& board, const MoveList& candidates, MoveList& list) {
    const Color us = board.side_to_move();
    const Color them = opposite(us);
    const Square king = board.king_square(us);
    const Bitboard checkers = board.checkers();
    const Bitboard pinned = board.pinned_pieces(us);

    // When in check, where may a piece other than the king move?
    //   - not in check:   anywhere (every bit set)
    //   - one checker:    onto the checker (capture it) or onto a square
    //                     between it and the king (block it). For a knight
    //                     or pawn check, "between" is empty: capture only.
    //   - two checkers:   nowhere. Only the king can escape a double check.
    Bitboard allowed = ~Bitboard{0};
    if (std::popcount(checkers) == 1)
        allowed = checkers | between_bb(king, lsb(checkers));
    else if (checkers)
        allowed = 0;

    for (Move m : candidates) {
        const Square from = m.from();
        const Square to = m.to();
        bool legal;

        if (from == king) {
            // Castling was fully checked when it was generated. For other king
            // moves, the target square must not be attacked, judged with the
            // king lifted off the board: a king fleeing along a rook's line
            // would otherwise "block" the rook's view of the square behind it.
            legal = m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE
                 || !(board.attackers_to(to, board.occupied() ^ square_bb(king)) & board.pieces(them));
        } else if (m.flag() == EP_CAPTURE) {
            // En passant removes two pawns at once, which can uncover an attack
            // no pin test catches (e.g. king and enemy rook on the same rank as
            // both pawns). It's rare, so just check directly: build the
            // occupied squares as they'd be after the capture and look for any
            // attack on the king, ignoring the pawn that gets captured.
            Square victim = Square(us == WHITE ? to - 8 : to + 8);
            Bitboard occAfter = (board.occupied() ^ square_bb(from) ^ square_bb(victim)) | square_bb(to);
            legal = !(board.attackers_to(king, occAfter) & board.pieces(them) & ~square_bb(victim));
        } else {
            // Everything else: it must deal with any check, and a pinned piece
            // may only slide along the line between its king and the pinner.
            legal = (allowed & square_bb(to))
                 && (!(pinned & square_bb(from)) || (line_bb(king, from) & square_bb(to)));
        }

        if (legal)
            list.add(m);
    }
}

void generate_legal_moves(const Board& board, MoveList& list) {
    MoveList candidates;
    generate_pseudo_legal_moves(board, candidates);
    add_legal(board, candidates, list);
}

void generate_legal_noisy_moves(const Board& board, MoveList& list) {
    MoveList candidates;
    generate_pawn_moves(board, candidates, true);
    generate_piece_moves(board, candidates, true);
    add_legal(board, candidates, list);
}
