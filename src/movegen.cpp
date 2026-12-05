#include "movegen.h"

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

void generate_pawn_moves(const Board& board, MoveList& list) {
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
    Bitboard singles = shift(others, up) & empty;
    // Double pushes: a pawn that just stepped onto the third rank must have
    // started on its home rank, so it may step once more.
    Bitboard doubles = shift(singles & thirdRank, up) & empty;
    add_pawn_moves(list, singles, up, QUIET);
    add_pawn_moves(list, doubles, 2 * up, DOUBLE_PAWN_PUSH);

    // Captures: shift diagonally, keep those that land on an enemy piece.
    add_pawn_moves(list, shift(others, upWest) & enemies, upWest, CAPTURE);
    add_pawn_moves(list, shift(others, upEast) & enemies, upEast, CAPTURE);

    // Promotions: the same three kinds of move, but each becomes four moves.
    add_promotions(list, shift(promoting, up) & empty, up, false);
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
void generate_piece_moves(const Board& board, MoveList& list) {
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
            add_moves(list, from, attacks & empty, QUIET);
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

void generate_legal_moves(Board& board, MoveList& list) {
    MoveList candidates;
    generate_pseudo_legal_moves(board, candidates);

    // Try each move: play it, check whether our own king is now attacked,
    // then take it back. This one check covers every way of leaving the king
    // in check: moving a pinned piece, walking into an attack, ignoring a
    // check, or the rare en passant capture that uncovers an attack along
    // the rank.
    const Color us = board.side_to_move();
    for (Move m : candidates) {
        board.make_move(m);
        if (!board.is_attacked(board.king_square(us), opposite(us)))
            list.add(m);
        board.undo_move();
    }
}
