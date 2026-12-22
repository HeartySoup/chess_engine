#include "squares.h"

#include "bitboard.h"

Bitboard file_bb(int file) { return file < 0 || file > 7 ? 0 : FILE_A_BB << file; }

Bitboard ahead_of(Color c, Square s) {
    const int r = rank_of(s);
    if (c == WHITE) return r == 7 ? 0 : ~Bitboard{0} << (8 * (r + 1));
    return r == 0 ? 0 : ~Bitboard{0} >> (8 * (8 - r));
}

Bitboard neighbour_files(Square s) { return file_bb(file_of(s) - 1) | file_bb(file_of(s) + 1); }

Bitboard pawn_attacks_of(const Board& b, Color c) {
    const Bitboard p = b.pieces(c, PAWN);
    return c == WHITE ? shift(p, NORTH_EAST) | shift(p, NORTH_WEST) : shift(p, SOUTH_EAST) | shift(p, SOUTH_WEST);
}

bool is_passed(const Board& b, Color c, Square s) {
    const Bitboard ahead = ahead_of(c, s);
    return !(b.pieces(opposite(c), PAWN) & ahead & (file_bb(file_of(s)) | neighbour_files(s)))
        && !(b.pieces(c, PAWN) & ahead & file_bb(file_of(s)));
}

bool is_isolated(const Board& b, Color c, Square s) { return !(b.pieces(c, PAWN) & neighbour_files(s)); }

bool is_backward(const Board& b, Color c, Square s) {
    const Bitboard ahead = ahead_of(c, s);
    if (b.pieces(c, PAWN) & neighbour_files(s) & ~ahead) return false;
    const Square next = Square(c == WHITE ? s + 8 : s - 8);
    return (pawn_attacks_of(b, opposite(c)) & square_bb(next)) != 0;
}

namespace {
bool is_weak(const Board& b, Color c, Square s) {
    if (is_passed(b, c, s)) return false;
    if (b.pieces(opposite(c), PAWN) & ahead_of(c, s) & file_bb(file_of(s))) return false;
    return is_isolated(b, c, s) || is_backward(b, c, s);
}

Bitboard pawns_that(bool (*fits)(const Board&, Color, Square), const Board& b, Color c) {
    Bitboard found = 0;
    for (Bitboard p = b.pieces(c, PAWN); p;) {
        const Square s = pop_lsb(p);
        if (fits(b, c, s)) found |= square_bb(s);
    }
    return found;
}
}  // namespace

Bitboard passed_pawns(const Board& b, Color c) { return pawns_that(is_passed, b, c); }
Bitboard weak_pawns(const Board& b, Color c) { return pawns_that(is_weak, b, c); }

Bitboard never_guarded(const Board& b, Color c) {
    Bitboard guarded = 0;
    for (Bitboard p = b.pieces(c, PAWN); p;) {
        const Square s = pop_lsb(p);
        guarded |= ahead_of(c, s) & neighbour_files(s);
    }
    return ~guarded;
}

Bitboard holes(const Board& b, Color c) {
    const Bitboard camp = c == WHITE ? RANK_3_BB | RANK_4_BB : RANK_6_BB | RANK_5_BB;
    return never_guarded(b, c) & camp & ~b.pieces(c, PAWN);
}

bool is_outpost(const Board& b, Color c, Square s) {
    const int r = relative_rank(c, s);
    if (r < 3 || r > 5) return false;
    return (pawn_attacks_of(b, c) & never_guarded(b, opposite(c)) & square_bb(s)) != 0;
}
