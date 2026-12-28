#include "king_view.h"

#include <algorithm>
#include <bit>

#include "bitboard.h"
#include "board_labels.h"
#include "move_facts.h"
#include "movegen.h"
#include "search.h"
#include "squares.h"
#include "words.h"

namespace {

constexpr double LANDS = -1;  // from here on the named square is the right one often enough

int count_of(Bitboard b) { return std::popcount(b); }
Bitboard attacks_from(const Board& b, Square s) { return piece_attacks(b.piece_on(s), s, b.occupied()); }
Bitboard heavy_of(const Board& b, Color c) { return b.pieces(c, ROOK) | b.pieces(c, QUEEN); }
std::vector<std::string> names_of(const Board& b, Bitboard pieces) {
    std::vector<std::string> all;
    while (pieces) all.push_back("the " + piece_on_text(b, pop_lsb(pieces)));
    return all;
}
std::string pawns_on(Bitboard squares) { return std::string(count_of(squares) > 1 ? "the pawns on " : "the pawn on ") + squares_text(squares); }

// Is there a way for it to castle, and what is still in the way?
std::string castling_text(const Board& b, Color c, Bitboard* inWay) {
    const int rights = b.castling_rights() & (c == WHITE ? WHITE_OO | WHITE_OOO : BLACK_OO | BLACK_OOO);
    if (!rights) return "";
    const Square k = b.king_square(c);
    std::string best;
    int least = 99;
    for (const bool shortSide : {true, false}) {
        if (!(rights & (c == WHITE ? shortSide ? WHITE_OO : WHITE_OOO : shortSide ? BLACK_OO : BLACK_OOO))) continue;
        const Square rook = shortSide ? Square(k + 3) : Square(k - 4), one = shortSide ? Square(k + 1) : Square(k - 1), two = shortSide ? Square(k + 2) : Square(k - 2);
        const Bitboard way = between_bb(k, rook) & b.occupied();
        std::string text;
        int n = count_of(way);
        if (way) text = listed(names_of(b, way)) + (n > 1 ? " are" : " is") + " still in the way of castling" + (shortSide ? "" : " long");
        else
            for (const Square s : {one, two}) {
                const Bitboard by = b.attackers_to(s) & b.pieces(opposite(c));
                if (!by) continue;
                n = 1;
                text = "the " + piece_on_text(b, lsb(by)) + " covers " + square_to_string(s) + ", so it can't castle " + (shortSide ? "short" : "long") + " right now";
                break;
            }
        // (Everybody thinks of the short side first.)
        if (!shortSide && n) ++n;
        if (n < least) least = n, best = text.empty() ? "it can still castle" : text, *inWay = way;
    }
    return best;
}

}  // namespace

std::string KingView::name() const {
    const std::string who = name_of(side) + "'s ";
    return place == MIDDLE ? who + "king in the middle" : place == OUT ? who + "king out in the open on " + square_to_string(king) : who + "exposed king on " + square_to_string(king);
}

KingView king_view(const Board& b, Color c) {
    KingView v;
    const Color them = opposite(c);
    const Square k = b.king_square(c);
    v.side = c, v.king = k;
    const Bitboard force = b.pieces(them) & ~b.pieces(PAWN) & ~b.pieces(KING);
    const bool queen = b.pieces(them, QUEEN) != 0;
    // Without a queen it takes many pieces to attack a king.
    if (!queen && count_of(force) < 3) return v;
    const int rank = relative_rank(c, k);
    const Bitboard own = b.pieces(c, PAWN), foe = b.pieces(them, PAWN), ring = king_attacks(k);
    const int rights = b.castling_rights() & (c == WHITE ? WHITE_OO | WHITE_OOO : BLACK_OO | BLACK_OOO);
    v.squares = square_bb(k);
    v.place = rank >= 2 ? KingView::OUT : (file_of(k) == 3 || file_of(k) == 4) ? KingView::MIDDLE : KingView::HOME;

    // ---- The spot: where an attacker lands most often (see king_view.h) ----
    Board at = b;  // as if it were their move
    if (at.side_to_move() != them && !at.in_check()) at.make_null_move();
    MoveList legal;
    if (at.side_to_move() == them) generate_legal_moves(at, legal);
    double most = LANDS;
    for (Bitboard r = ring & ~b.pieces(them); r;) {
        const Square s = pop_lsb(r);
        const Bitboard by = b.attackers_to(s) & force, all_ = b.attackers_to(s) & b.pieces(c) & ~square_bb(k);
        // A pinned piece can't take back there.
        Bitboard paper = 0;
        for (Bitboard p = all_ & b.pinned_pieces(c); p;) { const Square q = pop_lsb(p); if (!(line_bb(k, q) & square_bb(s))) paper |= square_bb(q); }
        const Bitboard held = all_ & ~paper;
        const PieceType on = b.piece_on(s) == NO_PIECE ? KING : type_of(b.piece_on(s));
        // (A piece that can be won there is a matter of its own.)
        if (!by || on == QUEEN || on == ROOK || ((on == KNIGHT || on == BISHOP) && exchange(b, s, them) >= 90)) continue;
        const int first = std::min(count_of(by), 3), all = std::min(count_attackers(b, s, them) - count_of(b.attackers_to(s) & foe), 3);
        int joins = 0;
        bool safe = false, check = false;
        for (Move m : legal) {
            const PieceType t = type_of(b.piece_on(m.from()));
            if (t == KING || (m.to() != s && (t == PAWN || (by & square_bb(m.from()))))) continue;
            Board then = at;
            then.make_move(m);
            if (m.to() != s && !(attacks_from(then, m.to()) & square_bb(s))) continue;
            if (!see_at_least(at, m, 0)) continue;
            if (m.to() == s) safe = true, check = check || then.in_check();
            else ++joins;
        }
        const double w = -3.72 + 1.24 * first + 0.6 * (all - first) - 0.68 * ((by & b.pieces(QUEEN)) != 0) - 0.56 * count_of(held) + 0.69 * (on == PAWN) + 1.15 * (on != PAWN && on != KING)
            + 0.24 * !(file_bb(file_of(s)) & own) + 0.36 * std::min(joins, 2) + 1.02 * safe + 0.83 * check;
        if (w > most) most = w, v.spot = s, v.attackers = by, v.guards = held, v.paper = paper;
    }

    // ---- The cover ----
    Bitboard gone = 0, open = 0;
    for (int f = std::max(0, file_of(k) - 1); f <= std::min(7, file_of(k) + 1); ++f) {
        if (file_bb(f) & ahead_of(c, k) & own) continue;
        gone |= file_bb(f);
        if (!(file_bb(f) & b.pieces(PAWN))) open |= file_bb(f);
    }
    // Who looks down one of these files at the king's squares?
    Square on = NO_SQUARE;
    int file = -1;
    for (int f = 0; f < 8; ++f)
        for (Bitboard h = heavy_of(b, them) & file_bb(f) & gone; h;) {
            const Square s = pop_lsb(h);
            if (relative_rank(c, s) > rank && (attacks_from(b, s) & (ring | square_bb(k)) & file_bb(f)) && (on == NO_SQUARE || f == file_of(k))) on = s, file = f;
        }
    const auto line_name = [&](int f) { return "the " + std::string(open & file_bb(f) ? "open " : "") + file_text(f); };
    // Exactly where it looks: at the king, at what stands in front of it, or past it.
    std::string looks;
    if (on != NO_SQUARE) {
        const Bitboard hit = attacks_from(b, on) & file_bb(file);
        const Bitboard past = hit & ring;
        looks = "the " + piece_on_text(b, on);
        if (file != file_of(k)) looks += " looks down " + line_name(file) + " at " + squares_text(past) + ", right next to it";
        else if (hit & square_bb(k)) looks += " looks straight at it down " + line_name(file);
        else looks += " stands against it on " + line_name(file) + ", with only the " + piece_on_text(b, lsb(past)) + " in between";
    }
    if (v.place == KingView::OUT) {
        const Bitboard behind = own & ~ahead_of(c, k);
        v.cover = "it has left " + std::string(behind & (file_bb(file_of(k)) | neighbour_files(k)) ? "its pawns behind" : "its corner") + ", and pieces can attack it from all sides";
        v.weight += 26;
    } else if (v.place == KingView::MIDDLE) {
        v.castling = castling_text(b, c, &v.way);
        if (on != NO_SQUARE) v.cover = looks, v.weight += open & file_bb(file) ? 28 : 20;
        else if (gone & file_bb(file_of(k))) v.cover = "it has no pawn in front of it on " + line_name(file_of(k)), v.weight += heavy_of(b, them) ? 12 : 4;
        if (!rights) v.cover += v.cover.empty() ? "it can't castle any more" : ", and it can't castle any more", v.weight += 12;
        // (An own piece in front of it is cover, too.)
        if (rights && v.castling == "it can still castle") v.weight -= 15;
    } else {
        const int missing = count_of(gone & RANK_1_BB);
        if (on != NO_SQUARE) v.cover = looks, v.weight += open & file_bb(file) ? 24 : 18;
        else if (missing) {
            std::vector<std::string> files;
            for (int f = 0; f < 8; ++f) if (gone & file_bb(f)) files.push_back(files.empty() ? "the " + file_text(f) : file_text(f));
            v.cover = "no pawn of its own is left on " + listed(files) + " to hide behind";
        }
        v.weight += 9 * missing;
        if (v.cover.empty()) {
            // All pawns are there, but one of them has moved: what does it leave?
            Bitboard moved = 0, left = 0;
            for (Bitboard p = own & (file_bb(file_of(k)) | neighbour_files(k)); p;) {
                const Square s = pop_lsb(p);
                if (relative_rank(c, s) >= 2) moved |= square_bb(s);
            }
            left = never_guarded(b, c) & ~own & (ring | (c == WHITE ? ring << 8 : ring >> 8)) & (c == WHITE ? RANK_1_BB << 16 : RANK_8_BB >> 16);
            if (moved && left) v.cover = pawns_on(moved) + (count_of(moved) > 1 ? " have" : " has") + " moved up, so no pawn can guard " + squares_text(left) + " any more", v.weight += 5.0 * count_of(left), v.squares |= left;
        }
    }
    if (on != NO_SQUARE) v.squares |= square_bb(on) | between_bb(on, k);

    if (v.spot != NO_SQUARE) {
        v.squares |= square_bb(v.spot) | v.attackers | v.paper;
        v.weight += 14 + 8 * std::min(most - LANDS, 2.0);
    }
    if (v.cover.empty()) v.weight = std::min(v.weight, KingView::ENOUGH - 1);  // attacked, but nothing is wrong with it
    // One piece alone does no harm, however open the king is.
    int near = 0;
    for (Bitboard p = force; p;) near += (attacks_from(b, pop_lsb(p)) & (ring | square_bb(k))) != 0;
    if (near < 2) v.weight = std::min(v.weight, KingView::ENOUGH - 1);
    return v;
}

std::string spot_text(const Board& b, const KingView& v) {
    if (v.spot == NO_SQUARE) return "";
    const std::string what = b.piece_on(v.spot) != NO_PIECE ? "the " + piece_on_text(b, v.spot) : square_to_string(v.spot);
    const bool many = count_of(v.attackers) > 1;
    std::string text = listed(names_of(b, v.attackers)) + (many ? " attack " : " attacks ") + what + ", and ";
    if (!v.guards) return text + "only the king protects it" + (v.paper ? ": " + listed(names_of(b, v.paper)) + (count_of(v.paper) > 1 ? " are" : " is") + " pinned, and can't take back" : "");
    return text + listed(names_of(b, v.guards)) + (count_of(v.guards) > 1 ? " protect it" : " protects it");
}

std::string attack_plan(const Board& b, const KingView& v) {
    const std::string spot = spot_text(b, v);
    if (spot.empty()) {
        if (v.place == KingView::MIDDLE) return v.castling.empty() ? "open the files in the center, so that your rooks and queen get at it" : "open the center before it gets away" + (v.cover.empty() ? "" : ": " + v.castling);
        return v.place == KingView::OUT ? "bring more pieces near it, and take away the squares it can go back to" : "bring the queen and a rook to the open lines in front of it";
    }
    std::string text = square_to_string(v.spot) + " is where to break in: " + spot;
    if (count_of(v.guards) == 1 && !(v.guards & b.pieces(PAWN))) text += ". That " + std::string(word_of(type_of(b.piece_on(lsb(v.guards))))) + " holds it together: trade it, or chase it away";
    return text;
}

std::string defence_plan(const Board& b, const KingView& v) {
    const std::string spot = spot_text(b, v);
    const bool queens = b.pieces(WHITE, QUEEN) && b.pieces(BLACK, QUEEN);
    std::string text = spot.empty() ? "" : "watch " + square_to_string(v.spot) + ": " + spot;
    if (count_of(v.guards) == 1 && !(v.guards & b.pieces(PAWN))) text += ". So that " + std::string(word_of(type_of(b.piece_on(lsb(v.guards))))) + " has to stay";
    if (v.place == KingView::MIDDLE && !v.castling.empty()) {
        const std::string castle = v.castling == "it can still castle" ? "castle soon" : v.cover.empty() ? "get castled" : "get castled: " + v.castling;
        return castle + (text.empty() ? "" : ". And " + text);
    }
    if (text.empty()) return queens ? "keep pieces near it, or trade queens" : "keep pieces near it";
    return text + (queens ? ". Trading queens would take most of the danger away" : "");
}
