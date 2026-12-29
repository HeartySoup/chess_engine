// What speaks for a wish, as far as it can be seen on the board (dream.h).
#include <algorithm>
#include <bit>

#include "dream.h"
#include "move_facts.h"
#include "plan_why.h"
#include "setup.h"
#include "squares.h"
#include "words.h"

namespace {
constexpr Bitboard LIGHT = 0x55AA55AA55AA55AAULL;
int count_of(Bitboard b) { return std::popcount(b); }
Bitboard color_of_square(Square s) { return square_bb(s) & LIGHT ? LIGHT : ~LIGHT; }
Bitboard reach(const Board& b, Square s) { return piece_attacks(b.piece_on(s), s, b.occupied()); }
// The squares it can go to without being taken by a pawn.
int room(const Board& b, Square s) { return count_of(reach(b, s) & ~b.pieces(color_of(b.piece_on(s))) & ~pawn_attacks_of(b, opposite(color_of(b.piece_on(s))))); }
Bitboard near_king(const Board& b, Color c) { return king_attacks(b.king_square(c)); }
// Own pawns that can't move, on squares of that color.
int stuck(const Board& b, Color c, Bitboard color) {
    const Bitboard own = b.pieces(c, PAWN) & color;
    return count_of(own & (c == WHITE ? b.pieces(PAWN) >> 8 : b.pieces(PAWN) << 8));
}
std::string some(int n, const char* one) { return number_text(n) + " " + one + (n == 1 ? "" : "s"); }
double material(const Board& b, Color c) {
    constexpr double VALUE[] = {1, 3, 3, 5, 9};
    double sum = 0;
    for (const PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN}) sum += VALUE[int(t)] * (count_of(b.pieces(c, t)) - count_of(b.pieces(opposite(c), t)));
    return sum;
}

class Facts {
public:
    Facts(const Board& b_, const Dream& d_, const Board& after_) : b(b_), then(after_), d(d_), us(color_of(b_.piece_on(d_.from))), them(opposite(us)), they(name_of(them)) {}
    std::vector<DreamFact> all;

    void piece() {
        const Square to = d.to;
        const std::string there = square_to_string(to);
        const Bitboard before = reach(b, d.from), now = reach(then, to), news = now & ~before;
        if (relative_rank(us, to) >= 3 && d.piece != QUEEN && d.piece != KING) {
            if (never_guarded(then, them) & square_bb(to)) add(DreamFact::FOREVER, 1, "no pawn can ever chase it away from " + there, square_bb(to));
            if (pawn_attacks_of(then, us) & square_bb(to)) add(DreamFact::HELD, 1, "your pawn on " + square_to_string(lsb(pawn_attacks(them, to) & then.pieces(us, PAWN))) + " holds it there", pawn_attacks(them, to) & then.pieces(us, PAWN));
        }
        const Bitboard targets = news & then.pieces(them, PAWN) & ~pawn_attacks_of(then, them);
        if (targets) add(DreamFact::HITS_PAWNS, count_of(targets), "it attacks " + whats_on(then, targets), targets);
        const Bitboard pieces = news & then.pieces(them) & ~then.pieces(PAWN) & ~then.pieces(KING);
        if (pieces) add(DreamFact::HITS_PIECES, count_of(pieces), "it attacks " + whats_on(then, pieces), pieces);
        const Bitboard ring = near_king(then, them) & ~then.pieces(them);
        if (const int n = count_of(now & ring) - count_of(before & ring); n && d.piece != KING) add(DreamFact::AT_KING, n, "it covers " + squares_text(now & ring) + ", right next to " + they + "'s king", now & ring);
        const int more = room(then, to) - room(b, d.from);
        if (d.piece != KING) add(DreamFact::ROOM, more, more < 3 ? "" : "on " + square_to_string(d.from) + " it has " + some(room(b, d.from), "square") + " to go to, on " + there + " " + number_text(room(then, to)), square_bb(d.from));
        if (d.piece == ROOK) {
            const auto open = [&](const Board& at, Square s) { const Bitboard f = file_bb(file_of(s)); return !(f & at.pieces(PAWN)) ? 2 : !(f & at.pieces(us, PAWN)) ? 1 : 0; };
            const int was = open(b, d.from), is = open(then, to);
            if (is == 2 && was < 2) add(DreamFact::OPEN_FILE, 1, "the " + file_text(file_of(to)) + " is open there, with no pawn in its way", file_bb(file_of(to)));
            if (is == 1 && was < 1) add(DreamFact::HALF_FILE, 1, "you have no pawn on the " + file_text(file_of(to)) + ", so it looks at " + they + "'s side of it", file_bb(file_of(to)));
            for (Bitboard p = passed_pawns(then, us) & file_bb(file_of(to)); p;)
                if (const Square s = pop_lsb(p); relative_rank(us, s) > relative_rank(us, to) && (now & square_bb(s))) add(DreamFact::BEHIND_PASSED, 1, "it stands behind your passed pawn on " + square_to_string(s) + " and pushes it on", square_bb(s));
        }
        if ((d.piece == ROOK || d.piece == QUEEN) && relative_rank(us, to) == 6) add(DreamFact::SEVENTH, 1, "it's on the seventh rank there, behind " + they + "'s pawns", square_bb(to));
        const int ahead = int(to) + (us == WHITE ? 8 : -8), front = them == WHITE ? int(to) - 8 : int(to) + 8;
        (void)ahead;
        if (front >= 0 && front < 64 && (passed_pawns(then, them) & square_bb(Square(front)))) add(DreamFact::BLOCKS, 1, "it stops " + they + "'s passed pawn on " + square_to_string(Square(front)) + " for good", square_bb(Square(front)));
        Bitboard kept = 0;
        for (Bitboard p = news & then.pieces(us) & ~then.pieces(KING); p;) {
            const Square s = pop_lsb(p);
            if (!(b.attackers_to(s) & b.pieces(us) & ~square_bb(d.from)) && (b.attackers_to(s) & b.pieces(them))) kept |= square_bb(s);
        }
        if (kept) add(DreamFact::GUARDS, count_of(kept), "it protects your " + whats_on(then, kept).substr(4) + ", which nothing else protects", kept);
        others(DreamFact::FREES, DreamFact::CRAMPS);
        const Bitboard ways = news & holes(then, them) & ~then.occupied() & color_of_square(to);
        const Bitboard entry = news & holes(then, them) & ~then.occupied();
        (void)ways;
        if (entry) add(DreamFact::ENTRY, count_of(entry), "it covers " + squares_text(entry) + ", which no pawn of " + they + "'s can cover any more", entry);
        const Bitboard mid = square_bb(D4) | square_bb(E4) | square_bb(D5) | square_bb(E5);
        const int middle = count_of((now | square_bb(to)) & mid) - count_of((before | square_bb(d.from)) & mid);
        if (middle) add(DreamFact::MIDDLE, middle, (square_bb(to) & mid ? "it stands in the center there" + (now & mid ? " and covers " + squares_text(now & mid) : "") : "it covers " + squares_text(now & mid) + " in the center"), (now | square_bb(to)) & mid);
        if (relative_rank(us, d.from) == 0 && relative_rank(us, to) > 0 && (d.piece == KNIGHT || d.piece == BISHOP)) add(DreamFact::WAKES, 1, "on " + square_to_string(d.from) + " it hasn't joined the game yet", square_bb(d.from));
    }

    void pawn() {
        const Square to = d.to;
        const Bitboard hits = pawn_attacks(us, to);
        if (const Bitboard p = hits & then.pieces(them, PAWN)) add(DreamFact::LEVER, count_of(p), "it attacks " + whats_on(then, p), p);
        if (const Bitboard p = hits & then.pieces(them) & ~then.pieces(PAWN) & ~then.pieces(KING)) add(DreamFact::CHASES, count_of(p), "it chases " + whats_on(then, p) + " away", p);
        const int front = int(to) + (us == WHITE ? 8 : -8);
        if (front >= 0 && front < 64 && (then.pieces(them, PAWN) & square_bb(Square(front)))) {
            const Square s = Square(front);
            const bool weak = !(pawn_attacks_of(then, them) & square_bb(s));
            add(DreamFact::FIXES, weak ? 2 : 1, "it fixes " + they + "'s pawn on " + square_to_string(s) + (weak ? ", which no other pawn protects" : ""), square_bb(s));
        }
        add(DreamFact::RANK, relative_rank(us, to) - relative_rank(us, d.from), "it takes space", square_bb(to));
        if (is_passed(then, us, to)) add(DreamFact::P_PASSED, relative_rank(us, to), "as a passed pawn it's " + some(7 - relative_rank(us, to), "step") + " from becoming a queen", square_bb(to));
        Bitboard posts = 0;
        for (Bitboard p = hits & ~then.occupied() & never_guarded(then, them); p;) { const Square s = pop_lsb(p); if (relative_rank(us, s) >= 3 && !(pawn_attacks_of(b, us) & square_bb(s))) posts |= square_bb(s); }
        if (posts) add(DreamFact::SUPPORTS, count_of(posts), "it gives your pieces a safe home on " + squares_text(posts), posts);
        const Square king = then.king_square(us);
        const auto air = [&](const Board& at) { return count_of(king_attacks(at.king_square(us)) & ~at.pieces(us)); };
        if (relative_rank(us, king) == 0 && air(b) == count_of(king_attacks(king) & ~b.pieces(us) & (RANK_1_BB | RANK_8_BB)) && air(then) > air(b)) add(DreamFact::AIR, 1, "your king gets a way out, so there's no mate on the back rank", square_bb(d.from));
        if (relative_rank(us, king) == 0 && std::abs(file_of(king) - file_of(d.from)) <= 1 && (file_of(king) <= 2 || file_of(king) >= 5) && then.pieces(them, QUEEN)) add(DreamFact::BARES, relative_rank(us, to) - relative_rank(us, d.from), "", 0);
        if ((weak_pawns(b, us) & square_bb(d.from)) && !(weak_pawns(then, us) & square_bb(to))) add(DreamFact::MENDS, 1, "it isn't weak any more there", square_bb(to));
        others(DreamFact::P_FREES, DreamFact::P_CRAMPS);
    }

    void trade() {
        const Square mine = d.from, theirs = d.to;
        const PieceType a = d.piece, o = type_of(b.piece_on(theirs));
        const std::string me = word_of(a), other = they + "'s " + word_of(o) + " on " + square_to_string(theirs), his_name = they + "'s " + word_of(o);
        const int own = room(b, mine), his = room(b, theirs);
        add(DreamFact::T_ROOM, his - own, std::abs(his - own) < 3 ? "" : other + " has " + some(his, "square") + " to go to, your " + me + " on " + square_to_string(mine) + " has " + (own ? number_text(own) : "none"), square_bb(mine) | square_bb(theirs));
        if (a == BISHOP) if (const int n = stuck(b, us, color_of_square(mine)); n) add(DreamFact::T_OWN_BAD, n, "your bishop stands behind " + (n == 1 ? std::string("a pawn of its own that can't move") : number_text(n) + " pawns of its own that can't move"), square_bb(mine));
        if (o == BISHOP) if (const int n = stuck(b, them, color_of_square(theirs)); n) add(DreamFact::T_THEIR_BAD, n, they + "'s bishop stands behind " + (n == 1 ? std::string("a pawn of its own that can't move") : number_text(n) + " pawns of its own that can't move"), square_bb(theirs));
        if (const Bitboard at = reach(b, theirs) & near_king(b, us)) add(DreamFact::T_AT_YOU, count_of(at), his_name + " looks at " + squares_text(at) + ", right next to your king", at);
        if (const Bitboard at = reach(b, mine) & near_king(b, them)) add(DreamFact::T_AT_THEM, count_of(at), "your " + me + " looks at " + squares_text(at) + ", right next to " + they + "'s king", at);
        // What only that piece protects.
        Bitboard only = 0;
        for (Bitboard p = reach(b, theirs) & b.pieces(them) & ~b.pieces(KING); p;) { const Square s = pop_lsb(p); if (count_of(b.attackers_to(s) & b.pieces(them)) == 1) only |= square_bb(s); }
        if (only) add(DreamFact::T_GUARD, count_of(only), his_name + " is the only one that protects " + whats_on(b, only), only);
        if (o != ROOK && o != QUEEN && is_outpost(b, them, theirs)) add(DreamFact::T_THEIR_POST, 1, "no pawn of yours can chase " + other + " away", square_bb(theirs));
        if (a != ROOK && a != QUEEN && is_outpost(b, us, mine)) add(DreamFact::T_OWN_POST, 1, "no pawn can chase your " + me + " away from " + square_to_string(mine), square_bb(mine));
        const auto pair = [&](const Board& at, Color c) { const Bitboard all = at.pieces(c, BISHOP); return (all & LIGHT) && (all & ~LIGHT); };
        if (pair(b, them) && !pair(then, them)) add(DreamFact::T_THEIR_PAIR, 1, pair(then, us) ? "it leaves " + they + " with only one bishop, and you have two" : "it breaks up " + they + "'s two bishops", b.pieces(them, BISHOP));
        if (pair(b, us) && !pair(then, us)) add(DreamFact::T_OWN_PAIR, 1, "you'd give up your two bishops for it", b.pieces(us, BISHOP));
        const double lead = material(b, us);
        if (lead >= 1) add(DreamFact::T_AHEAD, std::min(lead, 5.0), "you're ahead, and every trade makes that count for more", 0);
        if (lead <= -1) add(DreamFact::T_BEHIND, std::min(-lead, 5.0), "you're behind, and every trade makes that count for more", 0);
        if (a == QUEEN) {
            const auto cover = [&](Color c) { const Square k = b.king_square(c); return count_of((king_attacks(k) | (c == WHITE ? king_attacks(k) << 8 : king_attacks(k) >> 8)) & b.pieces(c, PAWN) & ahead_of(c, k)); };
            if (const int n = cover(them) - cover(us); n) add(DreamFact::T_QUEENS, n, n > 0 ? "your king has fewer pawns in front of it than " + they + "'s" : they + "'s king has fewer pawns in front of it than yours", square_bb(b.king_square(n > 0 ? us : them)));
        }
        const int behind = int(theirs) + (us == WHITE ? -8 : 8);
        if (behind >= 0 && behind < 64 && (passed_pawns(b, us) & square_bb(Square(behind)))) add(DreamFact::T_BLOCKER, 1, his_name + " is what stops your passed pawn on " + square_to_string(Square(behind)), square_bb(Square(behind)));
        // The last bishop of a color that guards squares no pawn can guard.
        if (o == BISHOP && !(b.pieces(them, BISHOP) & color_of_square(theirs) & ~square_bb(theirs))) {
            const Bitboard left = holes(b, them) & color_of_square(theirs);
            if (count_of(left) >= 2) add(DreamFact::T_COLOR, count_of(left), they + " has no other bishop to cover the weak " + (color_of_square(theirs) == LIGHT ? "light" : "dark") + " squares, like " + squares_text(first(left, 2)), left);
        }
    }

private:
    static Bitboard first(Bitboard all, int n) { Bitboard some = 0; while (all && n-- > 0) some |= square_bb(pop_lsb(all)); return some; }
    void add(DreamFact::Kind k, double amount, std::string text, Bitboard squares) { all.push_back({k, amount, std::move(text), squares, 0}); }
    // What it does for the own pieces, and against the others.
    void others(DreamFact::Kind frees, DreamFact::Kind cramps) {
        int more = 0, less = 0, most = 0, least = 0;
        Square best = NO_SQUARE, worst = NO_SQUARE;
        for (Bitboard p = b.occupied(); p;) {
            const Square s = pop_lsb(p);
            const PieceType t = type_of(b.piece_on(s));
            if (s == d.from || t == PAWN || t == KING) continue;
            const int n = room(then, s) - room(b, s);
            if (color_of(b.piece_on(s)) == us) { more += n; if (n > most) most = n, best = s; }
            else { less -= n; if (n < least) least = n, worst = s; }
        }
        if (more) add(frees, more, best == NO_SQUARE ? "" : "your " + piece_on_text(b, best) + " gets " + some(most, "more square"), best == NO_SQUARE ? 0 : square_bb(best));
        if (less) add(cramps, less, worst == NO_SQUARE ? "" : "it takes " + some(-least, "square") + " away from " + they + "'s " + piece_on_text(b, worst), worst == NO_SQUARE ? 0 : square_bb(worst));
    }
    const Board &b, &then;
    const Dream& d;
    Color us, them;
    std::string they;
};
}  // namespace

std::optional<Board> dreamed(const Board& b, const Dream& d) {
    Setup s = setup_of(b);
    const Color us = color_of(b.piece_on(d.from));
    if (d.kind == Dream::TRADE) s.squares[d.from] = s.squares[d.to] = NO_PIECE, s.sideToMove = us;
    else s.squares[d.to] = s.squares[d.from], s.squares[d.from] = NO_PIECE, s.sideToMove = opposite(us);
    s.castling &= castling_possible(s);
    s.epSquare = NO_SQUARE;
    Board out;
    if (!setup_problem(s).empty() || !out.set_fen(setup_fen(s))) return std::nullopt;
    return out;
}

std::vector<DreamFact> dream_facts(const Board& b, const Dream& d) {
    const std::optional<Board> then = dreamed(b, d);
    if (!then) return {};
    Facts f(b, d, *then);
    if (d.kind == Dream::PIECE) f.piece();
    else if (d.kind == Dream::PAWN) f.pawn();
    else f.trade();
    return f.all;
}

namespace {
// What one of each is worth on average, in centipawns: measured on 21000 wishes
// in 395 positions from games between people (tools/dream_fit, two halves that
// had to agree). They explain only a tenth to a third of what a wish is worth, so
// none of this says how good one is: that's what the engine's test is for. But
// a fact that is worth nothing on average is no reason. "It attacks a weak
// pawn" is one of those, and so is "it covers squares next to their king", for
// anything but a rook.
double worth_of(const DreamFact& f, PieceType piece) {
    using F = DreamFact;
    const bool minor = piece == KNIGHT || piece == BISHOP, rook = piece == ROOK, king = piece == KING;
    switch (f.kind) {
        case F::FOREVER: return minor ? 7 : 10;
        case F::HITS_PIECES: return minor ? 7 : 0;
        case F::HITS_PAWNS: return king ? 5 : 0;
        case F::AT_KING: return rook ? 5 : piece == QUEEN ? 2 : 0;
        case F::ROOM: return minor ? 6 : rook ? 3.7 : piece == QUEEN ? 1.3 : 0;
        case F::OPEN_FILE: return 15;
        case F::HALF_FILE: return 18;
        case F::SEVENTH: return rook ? 19 : 0;
        case F::BLOCKS: return minor ? 11 : 0;
        case F::GUARDS: return 7;
        case F::FREES: return minor ? 1.5 : 1;
        case F::CRAMPS: return minor ? 2.7 : 8;
        case F::ENTRY: return minor ? 2.7 : piece == QUEEN ? 7 : 0;
        case F::MIDDLE: return minor ? 6.7 : 2.9;
        case F::WAKES: return 18;
        case F::FIXES: return 12;
        case F::P_FREES: return 6.4;
        case F::P_PASSED: return 10;
        case F::MENDS: return 6;
        case F::LEVER: case F::CHASES: return 1;  // no reason by itself, but what the pawn does there
        case F::T_ROOM: return minor ? 6.7 : 3;
        case F::T_AT_YOU: return 9;
        case F::T_AT_THEM: return -5;
        case F::T_GUARD: return 2.5;
        case F::T_THEIR_POST: return 18;
        case F::T_OWN_POST: return -14;
        case F::T_THEIR_PAIR: return 41;
        case F::T_OWN_PAIR: return -37;
        case F::T_AHEAD: return 3.5;
        case F::T_QUEENS: return 5.6;
        case F::T_BLOCKER: return 3;
        case F::T_COLOR: return 6.7;
        default: return 0;
    }
}
}  // namespace

std::vector<DreamFact> dream_reasons(const Board& b, const Dream& d) {
    std::vector<DreamFact> all = dream_facts(b, d);
    for (DreamFact& f : all) f.worth = f.amount * worth_of(f, d.piece);
    std::erase_if(all, [&](const DreamFact& f) { return f.text.empty() || (d.kind == Dream::TRADE ? f.worth * d.gain <= 0 : f.worth <= 0); });
    std::stable_sort(all.begin(), all.end(), [](const DreamFact& x, const DreamFact& y) { return std::abs(x.worth) > std::abs(y.worth); });
    return all;
}
