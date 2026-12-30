// Many patterns of a whole position, as numbers: how closed it is, where each
// side's pieces work, on which color the pawns stand, how the pieces help each
// other. For tools/pattern_study.cpp, which finds out what they are worth, which
// of them matter together, and what strong play does because of them.
//
//   climate   about the whole board, the same for both sides
//   side      about one side's pieces and pawns
//   deeds     what a side does in a line of play
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <string>
#include <vector>

#include "bitboard.h"
#include "board.h"
#include "imbalance.h"
#include "move.h"
#include "squares.h"
#include "teamwork.h"

namespace patterns {
constexpr Bitboard LIGHT = 0x55AA55AA55AA55AAULL, DARK = ~LIGHT;
inline int n(Bitboard b) { return std::popcount(b); }
inline Bitboard files(int a, int z) { Bitboard b = 0; for (int f = a; f <= z; ++f) b |= file_bb(f); return b; }
inline Bitboard ranks(Color c, int a, int z) { Bitboard b = 0; for (int r = a; r <= z; ++r) b |= 0xFFULL << (8 * (c == WHITE ? r : 7 - r)); return b; }
inline Bitboard wing(int w) { return w == 0 ? files(0, 2) : w == 1 ? files(3, 4) : files(5, 7); }  // queenside, center, kingside
inline int wing_of(Square s) { return file_of(s) <= 2 ? 0 : file_of(s) <= 4 ? 1 : 2; }
inline Bitboard front(Color c, Bitboard b) { return c == WHITE ? b << 8 : b >> 8; }
constexpr Bitboard MIDDLE = (1ULL << 27) | (1ULL << 28) | (1ULL << 35) | (1ULL << 36);  // d4 e4 d5 e5

struct Numbers {
    std::vector<std::string> names;
    std::vector<double> values;
    void add(const std::string& name, double v) { names.push_back(name); values.push_back(v); }
};

inline Numbers climate(const Board& b) {
    Numbers a;
    const Bitboard w = b.pieces(WHITE, PAWN), k = b.pieces(BLACK, PAWN), all = w | k, rams = (w << 8) & k;
    a.add("locked", n(rams));
    a.add("locked.center", n(rams & files(2, 5)));
    a.add("locked.queenside", n(rams & wing(0)));
    a.add("locked.kingside", n(rams & wing(2)));
    int tension = 0;
    for (Bitboard p = w; p;) tension += n(pawn_attacks(WHITE, pop_lsb(p)) & k);
    a.add("tension", tension);
    int open = 0, half = 0;
    for (int f = 0; f < 8; ++f) { const bool x = w & file_bb(f), y = k & file_bb(f); open += !x && !y; half += x != y; }
    a.add("open.files", open);
    a.add("half.files", half);
    a.add("pawns", n(all));
    a.add("pawns.center", n(all & files(2, 5) & ranks(WHITE, 2, 5)));
    // How far would a rook and a bishop see on average, if only the pawns were there?
    double rook = 0, bishop = 0;
    for (int s = 0; s < 64; ++s) rook += n(rook_attacks(Square(s), all)), bishop += n(bishop_attacks(Square(s), all));
    a.add("rook.lines", rook / 64);
    a.add("bishop.lines", bishop / 64);
    a.add("both.wings", (all & wing(0)) && (all & wing(2)));
    int same = 0;
    for (int f = 0; f < 8; ++f) same += bool(w & file_bb(f)) == bool(k & file_bb(f));
    a.add("symmetry", same);
    a.add("phase", std::min(24, b.game_phase()));
    a.add("minors", n(b.pieces(KNIGHT) | b.pieces(BISHOP)));
    a.add("rooks", n(b.pieces(ROOK)));
    a.add("queens", n(b.pieces(QUEEN)));
    const int kw = file_of(b.king_square(WHITE)), kb = file_of(b.king_square(BLACK));
    a.add("kings.apart", std::abs(kw - kb));
    a.add("kings.opposite", (kw <= 2 && kb >= 5) || (kb <= 2 && kw >= 5));
    const Bitboard bw = b.pieces(WHITE, BISHOP), bb = b.pieces(BLACK, BISHOP);
    a.add("opposite.bishops", n(bw) == 1 && n(bb) == 1 && bool(bw & LIGHT) != bool(bb & LIGHT));
    a.add("colors.fixed", std::abs(n(rams & LIGHT) - n(rams & DARK)));  // the locked pawns of one side all on one color
    int pushes = n(front(WHITE, w) & ~b.occupied()) + n(front(BLACK, k) & ~b.occupied());
    a.add("free.pawns", pushes);
    a.add("contact", n(b.pieces(WHITE) & ranks(WHITE, 4, 7)) + n(b.pieces(BLACK) & ranks(BLACK, 4, 7)));
    return a;
}

inline Bitboard hits(const Board& b, Square s) { return type_of(b.piece_on(s)) == PAWN ? pawn_attacks(color_of(b.piece_on(s)), s) : piece_attacks(b.piece_on(s), s, b.occupied()); }

inline Numbers side(const Board& b, Color c) {
    Numbers a;
    const Color t = opposite(c);
    const Bitboard own = b.pieces(c), foe = b.pieces(t), pawns = b.pieces(c, PAWN), theirs = b.pieces(t, PAWN), all = pawns | theirs;
    const Bitboard men = own & ~pawns & ~b.pieces(KING), others = foe & ~theirs & ~b.pieces(KING);
    const Bitboard safe = ~pawn_attacks_of(b, t), camp = ranks(c, 4, 7), forward = ranks(c, 3, 7);
    const Square king = b.king_square(c), target = b.king_square(t);
    const Bitboard ring = king_attacks(target) | square_bb(target), home = king_attacks(king) | square_bb(king);

    // How much can they do, and where?
    constexpr double USUAL[] = {0, 4, 5, 6, 10, 0};
    double room[6] = {};
    int reach[3] = {}, aimed[3] = {}, forwards = 0, stuck = 0, worst = 30, attackers = 0, deep = 0;
    Bitboard covered = 0, twice = 0;
    for (Bitboard p = men; p;) {
        const Square s = pop_lsb(p);
        const Bitboard h = hits(b, s), go = h & ~own & safe;
        const PieceType type = type_of(b.piece_on(s));
        room[type] += n(go) - USUAL[type];
        int most = 0;
        for (int w = 0; w < 3; ++w) { const int k = n(h & safe & forward & wing(w)); reach[w] += k; if (k > n(h & safe & forward & wing(most))) most = w; }
        if (n(h & safe & forward & wing(most))) ++aimed[most];
        forwards += n(go & ranks(c, std::min(7, relative_rank(c, s) + 1), 7));
        if (n(go) <= 2) ++stuck;
        worst = std::min(worst, n(go));
        attackers += (h & ring) != 0;
        deep += n(h & safe & camp);
        twice |= covered & h, covered |= h;
    }
    a.add("room.knight", room[KNIGHT]); a.add("room.bishop", room[BISHOP]); a.add("room.rook", room[ROOK]); a.add("room.queen", room[QUEEN]);
    a.add("reach.queenside", reach[0]); a.add("reach.center", reach[1]); a.add("reach.kingside", reach[2]);
    a.add("aimed.queenside", aimed[0]); a.add("aimed.center", aimed[1]); a.add("aimed.kingside", aimed[2]);
    a.add("reach.camp", deep); a.add("forwards", forwards); a.add("stuck", stuck); a.add("worst.room", men ? std::min(worst, 6) : 6);
    a.add("covered.twice", n(twice & forward));

    // The center.
    a.add("center.pawns", n(pawns & MIDDLE)); a.add("center.wide", n(pawns & files(2, 5) & ranks(c, 3, 4)));
    a.add("center.by.pawns", n(pawn_attacks_of(b, c) & MIDDLE));
    int middle = 0;
    for (Bitboard p = men; p;) middle += n(hits(b, pop_lsb(p)) & MIDDLE);
    a.add("center.by.pieces", middle);

    // Colors: the bishops and the pawns, and what the pawns leave behind.
    const Bitboard bishops = b.pieces(c, BISHOP), against = b.pieces(t, BISHOP), rammed = pawns & (c == WHITE ? theirs >> 8 : theirs << 8), ram2 = theirs & front(c, pawns);
    int same = 0, fixed = 0, middleSame = 0, prey = 0, preyFixed = 0;
    for (const Bitboard color : {LIGHT, DARK}) {
        const int k = n(bishops & color);
        same += k * n(pawns & color), fixed += k * n(rammed & color), middleSame += k * n(pawns & color & files(2, 5));
        prey += k * n(theirs & color), preyFixed += k * n(ram2 & color);
    }
    a.add("bishop.own.pawns", same); a.add("bishop.own.fixed", fixed); a.add("bishop.own.center", middleSame);
    a.add("bishop.their.pawns", prey); a.add("bishop.their.fixed", preyFixed);
    a.add("pawns.one.color", std::abs(n(pawns & LIGHT) - n(pawns & DARK)));
    a.add("fixed.one.color", std::abs(n(rammed & LIGHT) - n(rammed & DARK)));
    int blockedIn = 0, longLine = 0, atKing = 0;
    for (Bitboard p = bishops; p;) {
        const Square s = pop_lsb(p);
        blockedIn += n(bishop_attacks(s, b.occupied()) & pawns & ranks(c, relative_rank(c, s) + 1 > 7 ? 7 : relative_rank(c, s) + 1, 7));
        longLine += n(bishop_attacks(s, all) & ranks(c, 4, 7));
        atKing += (bishop_attacks(s, all) & ring & ranks(c, 5, 7)) != 0;
    }
    a.add("bishop.behind.pawns", blockedIn); a.add("bishop.long.line", longLine); a.add("bishop.to.king", atKing);
    a.add("knight.on.rim", n(b.pieces(c, KNIGHT) & (file_bb(0) | file_bb(7)))); a.add("knight.central", n(b.pieces(c, KNIGHT) & files(2, 5) & ranks(c, 3, 5)));
    a.add("their.pawns.hit", [&] { int k = 0; for (Bitboard p = men; p;) k += n(hits(b, pop_lsb(p)) & theirs); return k; }());
    const Bitboard bare = never_guarded(b, c) & ranks(c, 2, 3);  // squares in the own camp that no own pawn can guard
    const Bitboard open = ~pawn_attacks_of(b, c) & ranks(c, 2, 3) & ~pawns;
    int weakColor = 0, weakAlone = 0, weakFacing = 0, openColor = 0;
    for (const Bitboard color : {LIGHT, DARK}) {
        const int w = n(bare & color);
        weakColor = std::max(weakColor, w - n(bare & ~color));
        openColor = std::max(openColor, n(open & color) - n(open & ~color));
        if (!(bishops & color)) weakAlone = std::max(weakAlone, w);
        if (!(bishops & color) && (against & color)) weakFacing = std::max(weakFacing, w);
    }
    a.add("weak.near.king", n(bare & king_attacks(king))); a.add("weak.squares", n(bare)); a.add("weak.color", weakColor); a.add("open.color", openColor); a.add("weak.color.no.bishop", weakAlone); a.add("weak.color.facing", weakFacing);
    int kingColor = 0;
    for (const Bitboard color : {LIGHT, DARK}) if (!(bishops & color)) kingColor = std::max(kingColor, n(home & color & ~pawn_attacks_of(b, c) & ~pawns));
    a.add("king.color.bare", kingColor);
    int grip[2] = {};
    for (Bitboard q = camp & ~theirs; q;) {
        const Square s = pop_lsb(q);
        const int us = n(b.attackers_to(s) & own), they = n(b.attackers_to(s) & foe);
        if (us && us >= they) ++grip[(square_bb(s) & LIGHT) ? 0 : 1];
    }
    a.add("grip", grip[0] + grip[1]); a.add("grip.one.color", std::abs(grip[0] - grip[1]));

    // The shape of the pawns.
    const Bitboard guarded = pawns & pawn_attacks_of(b, c), beside = pawns & (((pawns & ~file_bb(7)) << 1) | ((pawns & ~file_bb(0)) >> 1));
    a.add("chain", n(guarded)); a.add("side.by.side", n(beside));
    int far_ = 0, lone = 0, back = 0, twin = 0, islands = 0;
    int space[3] = {}, most[3] = {};
    for (Bitboard p = pawns; p;) {
        const Square s = pop_lsb(p);
        const int r = relative_rank(c, s) - 1;
        far_ += r;
        most[wing_of(s)] = std::max(most[wing_of(s)], r);
        lone += is_isolated(b, c, s), back += is_backward(b, c, s);
    }
    for (int f = 0; f < 8; ++f) {
        const Bitboard on = pawns & file_bb(f);
        twin += std::max(0, n(on) - 1);
        islands += on && (f == 0 || !(pawns & file_bb(f - 1)));
        if (on) space[f <= 2 ? 0 : f <= 4 ? 1 : 2] += relative_rank(c, c == WHITE ? Square(63 - std::countl_zero(on)) : lsb(on)) - 1;
    }
    a.add("advanced", far_); a.add("isolated", lone); a.add("backward", back); a.add("doubled", twin); a.add("islands", islands);
    a.add("space.queenside", space[0]); a.add("space.center", space[1]); a.add("space.kingside", space[2]);
    a.add("majority.queenside", std::max(0, n(pawns & files(0, 2)) - n(theirs & files(0, 2)))); a.add("majority.kingside", std::max(0, n(pawns & files(5, 7)) - n(theirs & files(5, 7)))); a.add("majority.center", std::max(0, n(pawns & files(3, 4)) - n(theirs & files(3, 4))));
    int levers = 0, breaks = 0;
    for (Bitboard p = front(c, pawns) & ~b.occupied(); p;) { const Square s = pop_lsb(p); if (pawn_attacks(c, s) & theirs) ++levers, breaks += (square_bb(s) & files(2, 5)) != 0; }
    a.add("levers", levers); a.add("levers.center", breaks);
    const Bitboard c_ = pawns & file_bb(2), d_ = pawns & file_bb(3), e_ = pawns & file_bb(4), b_ = pawns & file_bb(1);
    a.add("lone.queen.pawn", d_ && !c_ && !e_); a.add("hanging.pawns", c_ && d_ && !b_ && !e_ && (c_ & ranks(c, 3, 6)) && (d_ & ranks(c, 3, 6)));
    a.add("passed", n(passed_pawns(b, c)));
    a.add("weak.pawns", n(weak_pawns(b, c)));
    int half = 0, held = 0;
    for (Bitboard p = b.pieces(c, ROOK); p;) { const Bitboard f = file_bb(file_of(pop_lsb(p))); half += !(f & pawns); held += !(f & all); }
    a.add("rooks.on.files", half); a.add("rooks.on.open", held);
    int entry = 0;
    for (Bitboard p = b.pieces(c, ROOK) | b.pieces(c, QUEEN); p;) {
        const Square s = pop_lsb(p);
        entry += n(hits(b, s) & file_bb(file_of(s)) & ranks(c, 5, 6) & safe & ~own);
    }
    a.add("entry", entry);
    a.add("on.seventh", n((b.pieces(c, ROOK) | b.pieces(c, QUEEN)) & ranks(c, 6, 6)));

    // The kings.
    int close = 0, guard = 0;
    for (Bitboard p = men; p;) { const Square s = pop_lsb(p); close += 7 - std::max(std::abs(file_of(s) - file_of(target)), std::abs(rank_of(s) - rank_of(target))); }
    for (Bitboard p = men; p;) guard += (hits(b, pop_lsb(p)) & home) != 0;
    a.add("near.their.king", close); a.add("attackers", attackers); a.add("defenders", guard);
    const int kf = file_of(king), kt = file_of(target);
    int shield = 0, gone = 0, storm = 0;
    for (int f = std::max(0, kf - 1); f <= std::min(7, kf + 1); ++f) { shield += (file_bb(f) & pawns & ranks(c, relative_rank(c, king), std::min(7, relative_rank(c, king) + 2))) != 0; gone += !(file_bb(f) & pawns); }
    for (int f = std::max(0, kt - 1); f <= std::min(7, kt + 1); ++f) if (const Bitboard on = pawns & file_bb(f)) storm += std::max(0, relative_rank(c, c == WHITE ? Square(63 - std::countl_zero(on)) : lsb(on)) - 2);
    a.add("shield", shield); a.add("open.at.king", gone); a.add("storm", storm);
    a.add("heavy.at.king", [&] { int k = 0; for (Bitboard p = b.pieces(c, ROOK) | b.pieces(c, QUEEN); p;) k += std::abs(file_of(pop_lsb(p)) - kt) <= 1; return k; }());
    const int kw = kt <= 2 ? 0 : kt <= 4 ? 1 : 2;
    int against_ = 0;
    for (Bitboard p = others; p;) against_ += n(hits(b, pop_lsb(p)) & wing(kw) & ranks(t, 0, 4));
    a.add("reach.at.king", reach[kw] - against_ / 2.0);
    const Bitboard from = b.pieces(c, KNIGHT) ? knight_attacks(target) : 0;
    Bitboard checks = 0;
    const Bitboard taken = [&] { Bitboard x = 0; for (Bitboard p = foe; p;) x |= hits(b, pop_lsb(p)); return x; }();
    for (Bitboard p = men; p;) {
        const Square s = pop_lsb(p);
        const PieceType type = type_of(b.piece_on(s));
        const Bitboard on = type == KNIGHT ? from : type == BISHOP ? bishop_attacks(target, b.occupied()) : type == ROOK ? rook_attacks(target, b.occupied()) : queen_attacks(target, b.occupied());
        checks |= hits(b, s) & on & ~own & ~taken;
    }
    a.add("safe.checks", n(checks));
    a.add("king.squares", n(king_attacks(target) & ~foe & ~[&] { Bitboard x = 0; for (Bitboard p = own; p;) x |= hits(b, pop_lsb(p)); return x; }()));
    a.add("king.forward", std::min(kf, 7 - kf) + std::min(rank_of(king), 7 - rank_of(king)));

    // Do they help each other?
    int loose = 0, guards = 0;
    for (Bitboard p = men; p;) { const int g = n(b.attackers_to(pop_lsb(p)) & own); loose += !g, guards += g; }
    a.add("unprotected", loose); a.add("guards", guards);
    int battery = 0, linked = 0;
    for (Bitboard p = b.pieces(c, QUEEN); p;) { const Square s = pop_lsb(p); battery += n(rook_attacks(s, b.occupied()) & b.pieces(c, ROOK) & file_bb(file_of(s))) + n(bishop_attacks(s, b.occupied()) & bishops); }
    if (n(b.pieces(c, ROOK)) >= 2) linked = (hits(b, lsb(b.pieces(c, ROOK))) & b.pieces(c, ROOK)) != 0;
    a.add("battery", battery); a.add("rooks.linked", linked);
    a.add("in.their.half", n(men & camp)); a.add("asleep", n(asleep(b, c)));
    a.add("on.outpost", [&] { int k = 0; for (Bitboard p = b.pieces(c, KNIGHT) | bishops; p;) k += is_outpost(b, c, pop_lsb(p)); return k; }());
    a.add("outposts.free", [&] { int k = 0; for (Bitboard p = never_guarded(b, t) & ranks(c, 3, 5) & pawn_attacks_of(b, c) & ~b.occupied(); p;) k++, p &= p - 1; return k; }());
    int pinned = n(b.pinned_pieces(t) & others);
    a.add("pins", pinned);

    // Who plays with whom?
    const int N = n(b.pieces(c, KNIGHT)), B = n(bishops), R = n(b.pieces(c, ROOK)), Q = n(b.pieces(c, QUEEN));
    a.add("knights", N); a.add("bishops", B); a.add("rooks.own", R); a.add("queen", Q);
    a.add("queen.and.knight", Q && N && !B); a.add("rook.and.bishop", R && B && !N); a.add("rook.and.knight", R && N && !B); a.add("bishop.pair", (bishops & LIGHT) && (bishops & DARK)); a.add("two.knights", N == 2 && !B);
    return a;
}

// What a side does in a line of play, each as 0 or 1 (or a share).
inline Numbers deeds(const Board& start, const std::vector<Move>& line, Color c) {
    const Color t = opposite(c);
    const Bitboard bare = never_guarded(start, t) & ranks(c, 4, 6);  // their weak squares
    const int weakest = n(bare & LIGHT) > n(bare & DARK) ? 0 : 1;
    Board b = start;
    int own = 0, to[3] = {}, pawnTo[3] = {}, kind[6] = {}, lever = 0, bn = 0, nb = 0, qq = 0, rr = 0, deep = 0, weakSquare = 0, onWeak = 0, atKing = 0, back = 0, castled = 0, passer = 0, takesPawn = 0, minorOff = 0, onBishop = 0, offBishop = 0, improves = 0;
    for (std::size_t i = 0; i < line.size() && i < 10; ++i) {
        const Move m = line[i];
        const Piece p = b.piece_on(m.from()), v = b.piece_on(m.to());
        if (color_of(p) == c) {
            ++own;
            const PieceType type = type_of(p);
            ++to[wing_of(m.to())], ++kind[type];
            const Bitboard at = square_bb(m.to());
            if (type == PAWN) {
                ++pawnTo[wing_of(m.to())];
                if (!m.is_capture() && (pawn_attacks(c, m.to()) & b.pieces(t, PAWN))) ++lever;
                if (is_passed(b, c, m.from())) ++passer;
                const Bitboard color = (at & LIGHT) ? LIGHT : DARK, was = (square_bb(m.from()) & LIGHT) ? LIGHT : DARK;
                if (color != was) (b.pieces(c, BISHOP) & color) ? ++onBishop : (b.pieces(c, BISHOP) & was) ? ++offBishop : 0;
            } else if (type != KING) {
                if (at & ranks(c, 4, 7)) ++deep;
                if (at & bare) ++weakSquare;
                if ((at & ranks(c, 4, 7)) && ((at & LIGHT) ? 0 : 1) == weakest) ++onWeak;
                if (relative_rank(c, m.to()) < relative_rank(c, m.from()) && !m.is_capture()) ++back;
                const Bitboard ring = king_attacks(b.king_square(t));
                const Bitboard before = hits(b, m.from()) & ring;
                Board x = b; x.make_move(m);
                if ((hits(x, m.to()) & ring) && !before) ++atKing;
                if (n(hits(x, m.to()) & ~x.pieces(c)) >= n(hits(b, m.from()) & ~b.pieces(c)) + 3) ++improves;
            } else if (std::abs(file_of(m.to()) - file_of(m.from())) == 2) ++castled;
            if (v != NO_PIECE) {
                const PieceType taken = type_of(v);
                bn += type == BISHOP && taken == KNIGHT, nb += type == KNIGHT && taken == BISHOP;
                qq += type == QUEEN && taken == QUEEN, rr += type == ROOK && taken == ROOK, takesPawn += taken == PAWN, minorOff += taken == KNIGHT || taken == BISHOP;
            }
        }
        b.make_move(m);
    }
    Numbers a;
    const auto climateAt = [](const Board& x) { return climate(x).values; };
    const std::vector<double> then = climateAt(b), now = climateAt(start);
    a.add("plays.queenside", to[0] * 2 > own); a.add("plays.center", to[1] * 2 > own); a.add("plays.kingside", to[2] * 2 > own);
    a.add("pawn.queenside", pawnTo[0] > 0); a.add("pawn.center", pawnTo[1] > 0); a.add("pawn.kingside", pawnTo[2] > 0);
    a.add("pawn.kingside.twice", pawnTo[2] > 1); a.add("pawn.queenside.twice", pawnTo[0] > 1);
    a.add("break", lever > 0);
    a.add("moves.knight", kind[KNIGHT] > 0); a.add("moves.knight.twice", kind[KNIGHT] > 1); a.add("moves.bishop", kind[BISHOP] > 0); a.add("moves.rook", kind[ROOK] > 0); a.add("moves.queen", kind[QUEEN] > 0); a.add("moves.king", kind[KING] > castled);
    a.add("bishop.takes.knight", bn > 0); a.add("knight.takes.bishop", nb > 0); a.add("queens.traded", start.pieces(QUEEN) && !b.pieces(QUEEN)); a.add("rooks.traded", rr > 0);
    a.add("minor.traded", minorOff > 0);
    a.add("goes.deep", deep > 0); a.add("on.weak.square", weakSquare > 0); a.add("on.weak.color", onWeak > 0);
    a.add("at.king", atKing > 0); a.add("goes.back", back > 0); a.add("castles", castled > 0);
    a.add("pushes.passer", passer > 0); a.add("takes.pawn", takesPawn > 0);
    a.add("pawn.on.bishop.color", onBishop > 0); a.add("pawn.off.bishop.color", offBishop > 0); a.add("piece.gets.room", improves > 0);
    a.add("opens.file", then[5] > now[5]); a.add("locks", then[0] > now[0]); a.add("unlocks", then[0] < now[0]);
    return a;
}

// What kind of move is it? For comparing the move that was chosen with the
// others that were possible. `now` is before it, all numbers are 0 or 1.
struct MoveScene {  // what the kinds need of the position, once for all its moves
    const Board& b;
    Color c, t;
    Bitboard bare, theirsWeak, ring, sleepers, loose, worst = 0, heavyFiles = 0, openFiles = 0, passers, theirPassers, own, theirs, weakColor, facingColor;
    int strong = 0, weakWing = 0, kingWing, ownWing;
    explicit MoveScene(const Board& board) : b(board), c(board.side_to_move()), t(opposite(c)) {
        bare = never_guarded(b, t) & ranks(c, 4, 5), theirsWeak = weak_pawns(b, t), ring = king_attacks(b.king_square(t)) | square_bb(b.king_square(t));
        sleepers = asleep(b, c), passers = passed_pawns(b, c), theirPassers = passed_pawns(b, t), own = b.pieces(c, PAWN), theirs = b.pieces(t, PAWN);
        loose = 0;
        for (Bitboard p = b.pieces(c) & ~b.pieces(KING); p;) { const Square s = pop_lsb(p); if (!(b.attackers_to(s) & b.pieces(c))) loose |= square_bb(s); }
        for (int f = 0; f < 8; ++f) if (!(own & file_bb(f))) heavyFiles |= file_bb(f), openFiles |= theirs & file_bb(f) ? 0 : file_bb(f);
        weakColor = n(bare & LIGHT) > n(bare & DARK) ? LIGHT : n(bare & DARK) > n(bare & LIGHT) ? DARK : 0;
        facingColor = 0;  // the color of ours that their bishops can't contest
        for (const Bitboard color : {LIGHT, DARK}) if ((b.pieces(c, BISHOP) & color) && !(b.pieces(t, BISHOP) & color)) facingColor = color;
        double lead[3] = {};
        int least = 99;
        for (const Color x : {c, t}) for (Bitboard p = b.pieces(x) & ~b.pieces(PAWN) & ~b.pieces(KING); p;) {
            const Square s = pop_lsb(p);
            const Bitboard h = hits(b, s) & ~pawn_attacks_of(b, opposite(x));
            for (int w = 0; w < 3; ++w) lead[w] += (x == c ? 1 : -1) * n(h & wing(w) & ranks(c, 2, 7)) / (w == 1 ? 2.0 : 3.0);
            if (x == c) { const int room = n(h & ~b.pieces(c)); if (room < least) least = room, worst = 0; if (room == least) worst |= square_bb(s); }
        }
        for (int w = 1; w < 3; ++w) { if (lead[w] > lead[strong]) strong = w; if (lead[w] < lead[weakWing]) weakWing = w; }
        kingWing = wing_of(b.king_square(t)), ownWing = wing_of(b.king_square(c));
    }
};
inline Numbers kinds(const MoveScene& s, Move m) {
    const Board& b = s.b;
    const Color c = s.c, t = s.t;
    const PieceType type = type_of(b.piece_on(m.from()));
    const Bitboard at = square_bb(m.to()), was = square_bb(m.from());
    const bool pawn = type == PAWN, king = type == KING, piece = !pawn && !king, castles = king && std::abs(file_of(m.to()) - file_of(m.from())) == 2;
    Board x = b;
    x.make_move(m);
    const Bitboard before = hits(b, m.from()), after = hits(x, m.to()), safe = ~pawn_attacks_of(b, t);
    const int w = wing_of(m.to()), room = n(after & ~x.pieces(c) & safe) - n(before & ~b.pieces(c) & safe);
    Numbers a;
    a.add("piece.queenside", piece && w == 0); a.add("piece.center", piece && w == 1); a.add("piece.kingside", piece && w == 2);
    a.add("pawn.queenside", pawn && w == 0); a.add("pawn.center", pawn && w == 1); a.add("pawn.kingside", pawn && w == 2);
    a.add("to.strong.wing", !king && w == s.strong); a.add("to.weak.wing", !king && w == s.weakWing);
    a.add("piece.to.their.king", piece && w == s.kingWing && s.kingWing != 1); a.add("pawn.to.their.king", pawn && w == s.kingWing && s.kingWing != 1); a.add("pawn.at.own.king", pawn && w == s.ownWing && s.ownWing != 1);
    a.add("knight", type == KNIGHT); a.add("bishop", type == BISHOP); a.add("rook", type == ROOK); a.add("queen", type == QUEEN); a.add("king", king && !castles); a.add("castles", castles); a.add("pawn", pawn);
    const bool lever = pawn && (pawn_attacks(c, m.to()) & s.theirs);
    a.add("lever", lever); a.add("lever.center", lever && (at & files(2, 5))); a.add("lever.wing", lever && !(at & files(2, 5)));
    a.add("locks", pawn && (front(c, at) & s.theirs)); a.add("pawn.two", pawn && std::abs(m.to() - m.from()) == 16);
    const Bitboard bishops = b.pieces(c, BISHOP), color = (at & LIGHT) ? LIGHT : DARK, other = b.pieces(t, BISHOP);
    const bool shifts = pawn && ((was & LIGHT) != 0) != ((at & LIGHT) != 0);
    a.add("pawn.onto.bishop.color", shifts && (bishops & color) && !(bishops & ~color)); a.add("pawn.off.bishop.color", shifts && !(bishops & color) && (bishops & ~color));
    a.add("pawn.onto.their.bishop.color", shifts && (other & color) && !(other & ~color)); a.add("pawn.off.their.bishop.color", shifts && !(other & color) && (other & ~color));
    a.add("piece.on.weak.color", piece && s.weakColor && (at & s.weakColor) && (at & ranks(c, 3, 7))); a.add("piece.on.free.color", piece && s.facingColor && (at & s.facingColor));
    a.add("on.hole", piece && (at & s.bare)); a.add("on.outpost", (type == KNIGHT || type == BISHOP) && is_outpost(b, c, m.to()));
    a.add("worst.piece", piece && (was & s.worst)); a.add("sleeper", piece && (was & s.sleepers));
    a.add("gains.room", piece && room >= 3); a.add("loses.room", piece && room <= -2);
    a.add("at.king", piece && (after & s.ring) && !(before & s.ring)); a.add("at.weak.pawn", piece && (after & s.theirsWeak) && !(before & s.theirsWeak)); a.add("at.pawn", piece && n(after & s.theirs) > n(before & s.theirs));
    a.add("at.piece", (after & ~before & b.pieces(t) & ~s.theirs & ~b.pieces(KING)) != 0);
    Bitboard same = 0;
    if (piece) same = x.attackers_to(m.to()) & b.pieces(t) & (type == KNIGHT || type == BISHOP ? b.pieces(KNIGHT) | b.pieces(BISHOP) : b.pieces(type));
    a.add("offers.minor", same && (type == KNIGHT || type == BISHOP)); a.add("offers.rook", same && type == ROOK); a.add("offers.queen", same && type == QUEEN);
    a.add("back", piece && relative_rank(c, m.to()) < relative_rank(c, m.from())); a.add("deep", piece && (at & ranks(c, 4, 7))); a.add("center.square", !king && (at & MIDDLE));
    a.add("rook.open.file", type == ROOK && (at & s.openFiles) && !(was & s.openFiles)); a.add("rook.half.file", type == ROOK && (at & s.heavyFiles & ~s.openFiles) && !(was & s.heavyFiles)); a.add("rook.lift", type == ROOK && relative_rank(c, m.from()) <= 1 && (at & ranks(c, 2, 3)));
    a.add("rook.behind.pawn", type == ROOK && !(at & s.heavyFiles) && !(was & file_bb(file_of(m.to()))));
    a.add("guards.loose", [&] { for (Bitboard p = s.loose & ~was; p;) if (x.attackers_to(pop_lsb(p)) & x.pieces(c)) return true; return false; }());
    a.add("guards.king", piece && (after & king_attacks(b.king_square(c))) && !(before & king_attacks(b.king_square(c)))); a.add("pawn.passer", pawn && (was & s.passers)); a.add("before.passer", !pawn && (at & [&] { Bitboard f = 0; for (Bitboard p = s.theirPassers; p;) { const Square q = pop_lsb(p); f |= file_bb(file_of(q)) & ahead_of(t, q); } return f; }()));
    a.add("connects.rooks", b.pieces(c, ROOK) && n(b.pieces(c, ROOK)) >= 2 && !(hits(b, lsb(b.pieces(c, ROOK))) & b.pieces(c, ROOK)) && (hits(x, lsb(x.pieces(c, ROOK))) & x.pieces(c, ROOK)));
    a.add("check", x.in_check());
    a.add("makes.air", pawn && relative_rank(c, m.from()) == 1 && std::abs(file_of(m.from()) - file_of(b.king_square(c))) <= 1 && s.ownWing != 1);
    return a;
}
}  // namespace patterns
