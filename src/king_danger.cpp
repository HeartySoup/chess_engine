#include "king_danger.h"

#include <algorithm>
#include <bit>
#include <vector>

#include "bitboard.h"
#include "king_view.h"
#include "move_facts.h"
#include "movegen.h"
#include "plan_why.h"
#include "search.h"
#include "setup.h"
#include "squares.h"
#include "words.h"

namespace {

int count_of(Bitboard b) { return std::popcount(b); }

// Centipawns for one of each. In the order of KingDanger::Sign.
constexpr double WORTH[KingDanger::COUNT] = {21.2, 15.2, 10.9, 8.9, 2.5, 2.8, 10.2, 8.7, 4.6, 15.7, 13.5, 2.4, 3.0, 9.2, 3.7, 5.5, 3.6, 4.4, -2.6, 2.0};

constexpr double CLEAR = KingDanger::CLEAR, ALONE = 20;  // centipawns: with the test, and without it
constexpr std::size_t LONG = 95;  // letters
constexpr double AGREES = 0.02, SAYS = 0.08;  // points: the test agrees; it says so by itself, if the signs don't object

Bitboard color_squares(bool light) { return light ? 0x55AA55AA55AA55AAULL : ~0x55AA55AA55AA55AAULL; }
Bitboard files_at(Square k) {
    Bitboard all = 0;
    for (int f = std::max(0, file_of(k) - 1); f <= std::min(7, file_of(k) + 1); ++f) all |= file_bb(f);
    return all;
}
Bitboard hits_of(const Board& b, Square s, Bitboard occupied) { return piece_attacks(b.piece_on(s), s, occupied); }
Bitboard force_of(const Board& b, Color c) { return b.pieces(c) & ~b.pieces(PAWN) & ~b.pieces(KING); }
// The squares next to the king, and those in front of them.
Bitboard zone_of(const Board& b, Color c) {
    const Bitboard near = king_attacks(b.king_square(c)) | square_bb(b.king_square(c));
    return near | (c == WHITE ? near << 8 : near >> 8);
}
Bitboard aimed_by(const Board& b, Color c) {  // pieces that attack a square next to the king of `c`
    const Square k = b.king_square(c);
    Bitboard all = 0;
    for (Bitboard p = force_of(b, opposite(c)); p;) { const Square s = pop_lsb(p); if (hits_of(b, s, b.occupied()) & (king_attacks(k) | square_bb(k))) all |= square_bb(s); }
    return all;
}
Bitboard helpers_of(const Board& b, Color c) {
    Bitboard all = 0;
    for (Bitboard p = force_of(b, c); p;) { const Square s = pop_lsb(p); if ((hits_of(b, s, b.occupied()) | square_bb(s)) & zone_of(b, c)) all |= square_bb(s); }
    return all;
}

}  // namespace

KingDanger king_danger(const Board& b, Color c) {
    KingDanger d;
    const Color them = opposite(c);
    if (!b.pieces(them, QUEEN)) return d;
    auto& f = d.signs;
    const Square k = b.king_square(c);
    const int kf = file_of(k), rank = relative_rank(c, k), phase = b.game_phase();
    const Bitboard own = b.pieces(c, PAWN), foe = b.pieces(them, PAWN), occ = b.occupied(), ring = king_attacks(k), near = ring | square_bb(k), zone = zone_of(b, c);
    const Bitboard foeGuards = pawn_attacks_of(b, them), ownGuards = pawn_attacks_of(b, c);

    const bool wing = kf >= 6 || kf <= 2, canCastle = b.castling_rights() & (c == WHITE ? WHITE_OO | WHITE_OOO : BLACK_OO | BLACK_OOO);
    f[KingDanger::MIDDLE] = phase >= 14 && !wing && !canCastle;
    for (int x = std::max(0, kf - 1); x <= std::min(7, kf + 1); ++x) {
        const Bitboard ahead = file_bb(x) & own & ahead_of(c, k);
        int steps = 9;
        for (Bitboard p = ahead; p;) steps = std::min(steps, relative_rank(c, pop_lsb(p)) - rank);
        if (!ahead) f[KingDanger::BARE] += 1;
        else if (steps == 2) f[KingDanger::MOVED_ONE] += 1;
        else if (steps == 3) f[KingDanger::MOVED_TWO] += 1;
        for (Bitboard h = (b.pieces(them, ROOK) | b.pieces(them, QUEEN)) & file_bb(x); h;)
            if (hits_of(b, pop_lsb(h), occ) & near & file_bb(x)) { f[KingDanger::FILE_AT_IT] += 1; break; }
    }
    if (rank <= 1)
        for (Bitboard p = foe & files_at(k) & ~ownGuards; p;) {  // (not if a pawn can take it)
            const int r = relative_rank(them, pop_lsb(p));
            if (r == 4) f[KingDanger::STORM_NEAR] += 1;
            else if (r == 3) f[KingDanger::STORM_FAR] += 1;
        }

    // All squares either side attacks. (Theirs also through the king: he can't step back on that line.)
    Bitboard theirs = foeGuards, mine = 0;
    for (Bitboard p = b.pieces(them) & ~foe; p;) theirs |= hits_of(b, pop_lsb(p), occ ^ square_bb(k));
    for (Bitboard p = force_of(b, c); p;) mine |= hits_of(b, pop_lsb(p), occ);
    f[KingDanger::NO_ROOM] = std::max(0, 2 - count_of(ring & ~b.pieces(c) & ~theirs));
    f[KingDanger::KING_ONLY] = count_of(ring & theirs & ~ownGuards & ~mine);

    bool knight = false;
    for (Bitboard p = force_of(b, c); p;) {
        const Square s = pop_lsb(p);
        const PieceType t = type_of(b.piece_on(s));
        const Bitboard hits = hits_of(b, s, occ);
        if (t == KNIGHT && (hits & zone)) knight = true;
        if (!((hits | square_bb(s)) & zone)) f[KingDanger::TOO_FAR] += 1;
        else if (t == KNIGHT || t == BISHOP) f[KingDanger::GUARDS] += 1;
    }
    f[KingDanger::NO_KNIGHT] = !knight;

    int aim = 0;
    Bitboard by[KING] = {};
    for (Bitboard p = force_of(b, them); p;) {
        const Square s = pop_lsb(p);
        const PieceType t = type_of(b.piece_on(s));
        const Bitboard hits = hits_of(b, s, occ);
        by[t] |= hits;
        if (hits & near) {
            ++aim;
            if (t == BISHOP) f[KingDanger::AIM_BISHOP] += 1;
            if (t == ROOK) f[KingDanger::AIM_ROOK] += 1;
            continue;
        }
        for (Bitboard to = hits & ~b.pieces(them) & ~ownGuards; to;)
            if (piece_attacks(b.piece_on(s), pop_lsb(to), occ ^ square_bb(s)) & near) { f[KingDanger::JOIN] += 1; break; }
    }
    f[KingDanger::AIM_MANY] = aim >= 2 ? (aim - 1) * (aim - 1) : 0;
    const Bitboard safe = ~b.pieces(them) & ~(ownGuards | mine | (ring & ~theirs));
    const Bitboard straight = piece_attacks(W_ROOK, k, occ), slanted = piece_attacks(W_BISHOP, k, occ);
    f[KingDanger::CHECKS] = ((by[KNIGHT] & piece_attacks(W_KNIGHT, k, occ) & safe) != 0) + ((by[BISHOP] & slanted & safe) != 0) + ((by[ROOK] & straight & safe) != 0) + ((by[QUEEN] & (straight | slanted) & safe) != 0);

    const Bitboard holes = never_guarded(b, c) & ~own & zone & ~(c == WHITE ? RANK_1_BB : RANK_8_BB);
    f[KingDanger::HOLES] = count_of(holes);
    for (const bool light : {true, false})
        if ((b.pieces(them, BISHOP) & color_squares(light)) && !(b.pieces(c, BISHOP) & color_squares(light))) f[KingDanger::HOLES_BISHOP] += count_of(holes & color_squares(light));

    // Who has more on that side of the board, or aims there?
    Bitboard side = 0;
    for (int x = kf >= 4 ? 4 : 0; x < (kf >= 4 ? 8 : 4); ++x) side |= file_bb(x);
    const Bitboard half = side & (c == WHITE ? 0x00000000FFFFFFFFULL : 0xFFFFFFFF00000000ULL);
    int more = 0;
    for (Bitboard p = occ & ~b.pieces(PAWN) & ~b.pieces(KING); p;) {
        const Square s = pop_lsb(p);
        if ((square_bb(s) & side) || count_of(hits_of(b, s, occ) & half) >= 3) more += color_of(b.piece_on(s)) == c ? -1 : 1;
    }
    f[KingDanger::WING] = std::clamp(more, -3, 3);

    for (int i = 0; i < KingDanger::COUNT; ++i) d.sum += WORTH[i] * f[i];
    return d;
}

double KingDanger::attack() const {
    double x = 0;
    for (int i = MOVED_ONE; i < NO_KNIGHT; ++i) x += WORTH[i] * signs[i];
    return x;
}

std::optional<Color> safer_king(const Board& b, std::optional<double> queens) {
    const double lead = king_danger(b, BLACK).sum - king_danger(b, WHITE).sum;  // for White
    const auto side = [](double x) { return x > 0 ? WHITE : BLACK; };
    if (!queens) return std::abs(lead) > ALONE ? std::optional(side(lead)) : std::nullopt;
    if (std::abs(lead) > CLEAR && (lead > 0 ? *queens : -*queens) > AGREES) return side(lead);
    if (std::abs(*queens) >= SAYS && (*queens > 0 ? lead : -lead) >= -CLEAR) return side(*queens);
    return {};
}

std::string danger_text(const Board& b, Color c, Bitboard* squares) {
    const Color them = opposite(c);
    const KingDanger mine = king_danger(b, c), other = king_danger(b, them);
    const auto much = [&](std::initializer_list<int> signs) {
        double x = 0;
        for (const int i : signs) x += WORTH[i] * (mine.signs[i] - other.signs[i]);
        return x;
    };
    struct Reason { double worth; std::string text; Bitboard squares; };
    std::vector<Reason> all;
    const auto pieces = [&](Bitboard p) { std::vector<std::string> names; while (p) names.push_back("the " + piece_on_text(b, pop_lsb(p))); return listed(names); };
    const std::string whose = name_of(c) + "'s", theirs = name_of(them) + "'s";

    const auto clamp = king_clamp_of(b, them);
    if (clamp) all.push_back({25, "the pawn on " + square_to_string(clamp->pawn) + " takes " + square_to_string(clamp->takes) + " away from it", square_bb(clamp->pawn) | square_bb(clamp->takes)});
    if (const KingView v = king_view(b, c); !v.cover.empty()) {
        std::string cover = v.cover;
        if (const std::size_t at = cover.find(", right next to it"); at != std::string::npos) cover.erase(at, 18);
        if (cover.starts_with("no pawn of its own is left on ")) cover = "no pawn covers it on " + cover.substr(30, cover.find(" to hide behind") - 30);
        all.push_back({much({KingDanger::MIDDLE, KingDanger::BARE, KingDanger::MOVED_ONE, KingDanger::MOVED_TWO, KingDanger::HOLES, KingDanger::HOLES_BISHOP, KingDanger::FILE_AT_IT}), cover, v.squares});
    }
    const Bitboard aimed = aimed_by(b, c), help = helpers_of(b, c);
    if (const int n = count_of(aimed); n >= 2) {
        const int near = count_of(help);
        std::string text = n == 2 ? pieces(aimed) + " aim at it" : number_text(n) + " of " + theirs + " pieces aim at it";
        if (!near) text += ", and no piece helps to guard it";
        else if (near < n) text += ", and only " + (near == 1 ? pieces(help) + " helps" : number_text(near) + " of " + whose + " help") + " to guard it";
        all.push_back({much({KingDanger::AIM_BISHOP, KingDanger::AIM_ROOK, KingDanger::AIM_MANY, KingDanger::JOIN, KingDanger::CHECKS, KingDanger::WING, KingDanger::GUARDS, KingDanger::TOO_FAR, KingDanger::NO_KNIGHT}), text, aimed});
    } else if (const Bitboard away = force_of(b, c) & ~help; count_of(away) >= 2 && count_of(away) > count_of(force_of(b, them) & ~helpers_of(b, them))) {
        all.push_back({much({KingDanger::GUARDS, KingDanger::TOO_FAR, KingDanger::NO_KNIGHT, KingDanger::WING, KingDanger::JOIN}), (count_of(away) == 2 ? pieces(away) + " are" : number_text(count_of(away)) + " of " + whose + " pieces are") + " too far away to help", away});
    }
    if (const Square k = b.king_square(c); relative_rank(c, k) <= 1 && file_of(k) != 3 && file_of(k) != 4) {  // (in the middle every pawn is)
        Bitboard storm = 0;
        for (Bitboard p = b.pieces(them, PAWN) & files_at(k) & ~(file_bb(3) | file_bb(4)) & ~pawn_attacks_of(b, c); p;) { const Square s = pop_lsb(p); if (const int r = relative_rank(them, s); r == 3 || r == 4) storm |= square_bb(s); }
        if (storm) all.push_back({much({KingDanger::STORM_FAR, KingDanger::STORM_NEAR}), (count_of(storm) > 1 ? "the pawns on " : "the pawn on ") + squares_text(storm) + (count_of(storm) > 1 ? " are" : " is") + " on the way to it", storm});
    }
    std::stable_sort(all.begin(), all.end(), [](const Reason& x, const Reason& y) { return x.worth > y.worth; });
    std::erase_if(all, [&](const Reason& r) { return r.worth < (&r == &all[0] ? 3 : 8); });
    if (all.size() > 2) all.resize(2);
    std::string text;
    for (Reason& r : all) {
        // ("The queen looks down the e-file at it, and the queen and the rook aim at it.")
        if (!text.empty() && r.squares == aimed && count_of(aimed) == 2) {
            for (const Square s : {lsb(aimed), Square(63 - std::countl_zero(aimed))})
                if (text.find(piece_on_text(b, s)) != std::string::npos) { r.text = pieces(aimed & ~square_bb(s)) + " aims at it, too"; break; }
        } else if (!text.empty()) {
            bool named = false;
            for (Bitboard p = b.occupied() & ~b.pieces(PAWN); p;) { const std::string one = piece_on_text(b, pop_lsb(p)); named |= text.find(one) != std::string::npos && r.text.find(one) != std::string::npos; }
            if (named) continue;
        }
        const std::string longer = text.empty() ? r.text : text + ", and " + r.text;
        // (It stands in a narrow list: one good reason is better than half of two.)
        if (!text.empty() && (longer.size() > LONG || text.find(", and ") != std::string::npos || r.text.find(", and ") != std::string::npos)) continue;
        text = longer;
        if (squares) *squares |= r.squares;
    }
    return text;
}

std::optional<KingClamp> king_clamp(const Board& b, Square s) {
    if (b.piece_on(s) == NO_PIECE || type_of(b.piece_on(s)) != PAWN) return {};
    const Color c = color_of(b.piece_on(s)), them = opposite(c);
    const Square k = b.king_square(them);
    if (relative_rank(c, s) != 5 || relative_rank(them, k) > 1 || !b.pieces(c, QUEEN) || (pawn_attacks_of(b, them) & square_bb(s))) return {};
    std::optional<KingClamp> best;
    const bool loose = count_of(b.attackers_to(s) & b.pieces(them)) > count_of(b.attackers_to(s) & b.pieces(c));
    const Square queen = lsb(b.pieces(c, QUEEN));
    for (Bitboard t = pawn_attacks(c, s) & king_attacks(k) & ~b.occupied(); t;) {
        KingClamp x;
        x.pawn = s, x.takes = pop_lsb(t), x.loose = loose;
        x.guards = b.attackers_to(x.takes) & b.pieces(them) & ~square_bb(k);
        Setup z = setup_of(b);
        z.squares[queen] = NO_PIECE;
        for (Bitboard g = x.guards; g;) z.squares[pop_lsb(g)] = NO_PIECE;
        z.squares[x.takes] = make_piece(c, QUEEN), z.sideToMove = them, z.castling = NO_CASTLING, z.epSquare = NO_SQUARE;
        if (Board o; setup_problem(z).empty() && o.set_fen(setup_fen(z)) && o.in_check()) {
            MoveList moves;
            generate_legal_moves(o, moves);
            x.mate = moves.size() == 0;
        }
        if (!best || (x.mate && !best->mate) || (x.mate == best->mate && count_of(x.guards) < count_of(best->guards))) best = x;
    }
    return best;
}

std::optional<KingClamp> king_clamp_of(const Board& b, Color c) {
    std::optional<KingClamp> best;
    for (Bitboard p = b.pieces(c, PAWN); p;)
        if (const auto x = king_clamp(b, pop_lsb(p)); x && !x->loose && (!best || (x->mate && !best->mate) || (x->mate == best->mate && count_of(x->guards) < count_of(best->guards)))) best = x;
    return best;
}

std::string clamp_text(const Board& b, const KingClamp& k) {
    const Color them = opposite(color_of(b.piece_on(k.pawn)));
    std::string text = "it takes " + square_to_string(k.takes) + " away from " + name_of(them) + "'s king";
    if (!k.mate) return text;
    text += ", and a queen there would be mate";
    if (count_of(k.guards) == 1) text += ". Only the " + piece_on_text(b, lsb(k.guards)) + " guards that square";
    else if (k.guards) {
        std::vector<std::string> names;
        for (Bitboard g = k.guards; g;) names.push_back("the " + piece_on_text(b, pop_lsb(g)));
        text += ". " + capital(listed(names)) + " guard that square";
    }
    return text;
}

std::string clamp_move(const Board& before, Move m, Bitboard* squares) {
    const Color us = before.side_to_move();
    const Square to = m.to();
    Board after = before;
    after.make_move(m);
    const auto show = [&](Bitboard b) { if (squares) *squares |= b | square_bb(to); };
    if (type_of(before.piece_on(m.from())) == PAWN) {
        const auto now = king_clamp(after, to);
        if (!now || m.is_capture()) return "";
        show(square_bb(now->takes));
        return "takes " + square_to_string(now->takes) + " away from the king" + (now->mate ? ", where a queen would now be mate" : "");
    }
    const auto was = king_clamp_of(before, us);
    if (!was || !was->mate) return "";
    const auto now = king_clamp(after, was->pawn);
    if (!now || now->takes != was->takes || to == was->takes) return "";
    const std::string spot = square_to_string(was->takes);
    show(square_bb(was->takes) | square_bb(was->pawn));
    if (m.is_capture() && (was->guards & square_bb(to)))
        return "takes " + std::string(now->guards ? "a piece" : "the only piece") + " that keeps a queen from giving mate on " + spot;
    const Bitboard hits = hits_of(after, to, after.occupied()), had = hits_of(before, m.from(), before.occupied());
    if (const Bitboard fresh = hits & ~had & now->guards; fresh && count_of(now->guards) == 1)
        return "goes after the " + piece_on_text(after, lsb(fresh)) + ", the only piece that keeps a queen from giving mate on " + spot;
    if (type_of(after.piece_on(to)) == QUEEN && (hits & ~had & square_bb(was->takes)) && count_of(now->guards) <= 1)
        return "aims the queen at " + spot + (now->guards ? ", and only the " + piece_on_text(after, lsb(now->guards)) + " stops mate there" : ", where she would give mate");
    return "";
}
