#include "finder.h"

#include <algorithm>
#include <bit>
#include <iterator>

#include "bitboard.h"
#include "line_words.h"
#include "move_facts.h"
#include "movegen.h"
#include "squares.h"
#include "structures.h"
#include "teamwork.h"
#include "words.h"

namespace {
int count_of(Bitboard b) { return std::popcount(b); }
Bitboard hits(const Board& b, Square s) { return piece_attacks(b.piece_on(s), s, b.occupied()); }
Bitboard men_of(const Board& b, Color c) { return b.pieces(c) & ~b.pieces(PAWN) & ~b.pieces(KING); }
int room_of(const Board& b, Square s) {
    const Color c = color_of(b.piece_on(s));
    return count_of(hits(b, s) & ~b.pieces(c) & ~pawn_attacks_of(b, opposite(c)));
}
// Their pieces that have come forward: on their fourth rank or further.
Bitboard active_of(const Board& b, Color c) {
    Bitboard all = 0;
    for (Bitboard p = men_of(b, c); p;) if (const Square s = pop_lsb(p); relative_rank(c, s) >= 3) all |= square_bb(s);
    return all;
}
// Can a pawn stand there, or is it simply taken?
bool holds(const Board& b, Color c, Square to) {
    const Color them = opposite(c);
    const bool guarded = pawn_attacks_of(b, c) & square_bb(to);
    if (pawn_attacks_of(b, them) & square_bb(to)) return guarded;
    return guarded || count_of(b.attackers_to(to) & b.pieces(c)) >= count_of(b.attackers_to(to) & b.pieces(them));
}
struct Push { Square from, to, target; Bitboard blockers; bool center; };  // target: NO_SQUARE for a mere center pawn

// What the questions need of the position, once for all its moves.
struct Scene {
    const Board& b;
    Color us, them;
    Bitboard active, sleepers, ring, weak, loose = 0, open = 0, half = 0, passers;
    std::vector<Push> pushes;
    std::vector<UsualMove> usual;  // what one plays with such pawns
    int least = 99;
    explicit Scene(const Board& board) : b(board), us(b.side_to_move()), them(opposite(us)) {
        active = active_of(b, them), sleepers = asleep(b, us), weak = weak_pawns(b, them), passers = passed_pawns(b, us);
        if (b.game_phase() >= 10) for (const Structure& s : structure_of(b)) usual = usual_moves(b, s, us);
        ring = king_attacks(b.king_square(them)) | square_bb(b.king_square(them));
        for (Bitboard p = b.pieces(us) & ~b.pieces(KING); p;) if (const Square s = pop_lsb(p); !(b.attackers_to(s) & b.pieces(us))) loose |= square_bb(s);
        for (int f = 0; f < 8; ++f) if (!(b.pieces(us, PAWN) & file_bb(f))) (b.pieces(them, PAWN) & file_bb(f) ? half : open) |= file_bb(f);
        for (Bitboard p = b.pieces(us, KNIGHT) | b.pieces(us, BISHOP); p;) least = std::min(least, room_of(b, pop_lsb(p)));
        const int up = us == WHITE ? 8 : -8;
        for (Bitboard p = b.pieces(us, PAWN); p;) {
            const Square from = pop_lsb(p);
            Square to = from;
            Bitboard blockers = 0;
            for (int k = 0; k < (relative_rank(us, from) == 1 ? 2 : 1); ++k) {
                to = Square(int(to) + up);
                if (relative_rank(us, to) >= 7 || (square_bb(to) & (b.pieces(them) | b.pieces(PAWN)))) break;
                blockers |= square_bb(to) & b.pieces(us);
                if (!blockers && !holds(b, us, to)) continue;
                for (Bitboard t = pawn_attacks(us, to) & active; t;) pushes.push_back({from, to, pop_lsb(t), blockers, false});
                if ((file_of(to) == 3 || file_of(to) == 4) && relative_rank(us, to) == 3) pushes.push_back({from, to, NO_SQUARE, blockers, true});
            }
        }
    }
};
constexpr double WEIGHTS[] = {
#include "finder_weights.inc"
};
static_assert(std::size(WEIGHTS) == Hint::COUNT);
struct Link { int kind, fact; double weight; };
constexpr Link LINKS[] = {
#include "finder_links.inc"
};

std::string san_text(const Board& b, Move m) { const std::string s = line_to_san(b, {m}); return s.substr(s.rfind(' ') + 1); }  // without its number
std::string push_text(Square from, Square to) { return square_to_string(from) + "-" + square_to_string(to); }

std::vector<Hint> hints_of(const Scene& s, Move m) {
    const Board& b = s.b;
    const Color us = s.us, them = s.them;
    const Square from = m.from(), to = m.to();
    const PieceType type = type_of(b.piece_on(from));
    const Bitboard was = square_bb(from), at = square_bb(to);
    const bool pawn = type == PAWN, king = type == KING, piece = !pawn && !king, minor = type == KNIGHT || type == BISHOP;
    const bool castles = king && std::abs(file_of(to) - file_of(from)) == 2;
    Board x = b;
    x.make_move(m);
    const Bitboard before = pawn ? pawn_attacks(us, from) : hits(b, from), after = pawn ? pawn_attacks(us, to) : hits(x, to);
    std::vector<Hint> all;
    const auto add = [&](Hint::Kind k, bool is, const std::string& text = {}, Bitboard squares = 0) { if (is) all.push_back({k, text, squares}); };
    const auto on = [&](Square q) { return piece_on_text(b, q); };
    const std::string self = std::string(word_of(type));

    // Pawns, and what stands in their way.
    Bitboard chased = 0;
    if (pawn) chased = after & s.active;
    add(Hint::CHASES, chased, "chases the " + (chased ? on(lsb(chased)) : "") + " with a pawn", chased);
    if (chased) {
        // Does it keep one of ours at home, as it covers where that one would go?
        for (Bitboard p = s.sleepers & ~b.pieces(ROOK); p;) {
            const Square q = pop_lsb(p);
            const Bitboard way = hits(b, q) & ~b.pieces(us) & hits(b, lsb(chased));
            if (!way || count_of(hits(b, q) & ~b.pieces(us)) > 5) continue;
            add(Hint::FREES_SLEEPER, true, "takes away the piece that keeps your " + on(q) + " out of " + squares_text(way), square_bb(q) | way);
            break;
        }
    }
    const Push *chase = nullptr, *center = nullptr;
    for (const Push& p : s.pushes) if (p.blockers == was && to != p.to) (p.center ? center : chase) = &p;
    add(Hint::CLEARS_CHASE, chase, chase ? "makes room for " + push_text(chase->from, chase->to) + ", which would chase the " + on(chase->target) : "", chase ? square_bb(chase->from) | square_bb(chase->target) : 0);
    add(Hint::CLEARS_CENTER, center, center ? "makes room for " + push_text(center->from, center->to) + ", to take the center" : "", center ? square_bb(center->from) | square_bb(center->to) : 0);
    add(Hint::CENTER, pawn && (file_of(to) == 3 || file_of(to) == 4) && relative_rank(us, to) == 3, "takes a place in the center", at);
    const Bitboard levers = pawn ? after & b.pieces(them, PAWN) : 0;
    add(Hint::LEVER, levers, "challenges the " + (levers ? on(lsb(levers)) : ""), levers);
    add(Hint::PASSED, pawn && (was & s.passers), "pushes your passed pawn", at);

    // Who sleeps?
    for (Bitboard p = s.sleepers & ~was; p;) {
        const Square q = pop_lsb(p);
        if (room_of(b, q) > 1 || room_of(x, q) < room_of(b, q) + 2) continue;
        add(Hint::OPENS_WAY, true, "opens the way for your " + on(q), square_bb(q));
        break;
    }
    add(Hint::WAKES, s.sleepers & was, "gets your " + on(from) + " into the game", was);  // (see candidates)
    const Bitboard path = us == WHITE ? 0x60ULL : 0x60ULL << 56;
    const bool rights = b.castling_rights() & (us == WHITE ? WHITE_OO : BLACK_OO);
    add(Hint::CLEARS_CASTLE, rights && (was & path) && !(b.occupied() & path & ~was), "clears the way to castle", path);
    add(Hint::CASTLES, castles, "brings your king to safety", at);

    // Room.
    const int r0 = piece ? room_of(b, from) : 0, r1 = piece ? room_of(x, to) : 0;
    const std::string more = "(" + std::to_string(r1) + " squares instead of " + std::to_string(r0) + ")";
    add(Hint::CRAMPED, minor && r0 == s.least && r1 >= r0 + 2, "gives your " + on(from) + ", the piece with the least room, more to do " + more, was);
    add(Hint::ROOM, minor && r0 != s.least && r1 >= r0 + 2, "gives your " + on(from) + " more room " + more, was);
    const Bitboard rim = file_bb(0) | file_bb(7);
    add(Hint::FROM_RIM, type == KNIGHT && (was & rim) && !(at & rim), "brings your knight in from the edge", was);

    // What it attacks and covers.
    const Bitboard foes = b.attackers_to(from) & b.pieces(them);
    add(Hint::FLEES, piece && foes && !(x.attackers_to(to) & x.pieces(them)), "gets your " + self + " away from the " + (foes ? on(lsb(foes)) : ""), foes);
    const Bitboard hit = after & ~before & men_of(b, them) & ~chased;
    add(Hint::ATTACKS, hit, "attacks the " + (hit ? on(lsb(hit)) : ""), hit);
    const Bitboard soft = piece ? after & ~before & s.weak : 0;
    add(Hint::WEAK_PAWN, soft, "goes at the weak " + (soft ? on(lsb(soft)) : ""), soft);
    add(Hint::AT_KING, piece && (after & s.ring) && !(before & s.ring), "aims your " + self + " at their king", s.ring & after);
    add(Hint::OPEN_FILE, type == ROOK && (at & s.open) && !(was & s.open), "takes the open " + file_text(file_of(to)), at);
    add(Hint::HALF_FILE, type == ROOK && (at & s.half) && !(was & (s.half | s.open)), "takes the half-open " + file_text(file_of(to)), at);
    add(Hint::OUTPOST, minor && is_outpost(b, us, to), "puts your " + self + " where no pawn can chase it away", at);
    for (Bitboard p = s.loose & ~was; p;) {
        const Square q = pop_lsb(p);
        if (!(x.attackers_to(q) & x.pieces(us)) || !(b.attackers_to(q) & b.pieces(them))) continue;
        add(Hint::GUARDS, true, "protects your " + on(q), square_bb(q));
        break;
    }
    const Bitboard ours = us == WHITE ? 0xFFFFFFULL : 0xFFFFFFULL << 40;
    for (Bitboard a = s.active & ~at; a;) {
        const Square q = pop_lsb(a);
        Bitboard jump = hits(b, q) & ~b.pieces(them) & ours, spot = 0;
        while (jump && !spot) if (const Square j = pop_lsb(jump); !(b.attackers_to(j) & men_of(b, us)) && !(pawn_attacks_of(b, us) & square_bb(j)) && (x.attackers_to(j) & x.pieces(us) & ~x.pieces(KING))) spot = square_bb(j);
        if (!spot) continue;
        add(Hint::COVERS, true, "keeps the " + on(q) + " out of " + squares_text(spot), square_bb(q) | spot);
        break;
    }
    add(Hint::GIVES_CHECK, x.in_check(), "gives check", 0);
    if (const UsualMove* u = usual_move(s.usual, b, m)) {
        add(Hint::USUAL, true, u->why.empty() ? "" : "is typical with these pawns, as " + u->why, u->squares);
        add(Hint::VERY_USUAL, u->times() >= 2.2);
    }

    // Only weighed.
    const Bitboard same = piece ? x.attackers_to(to) & b.pieces(them) & (minor ? b.pieces(KNIGHT) | b.pieces(BISHOP) : b.pieces(type)) : 0;
    add(Hint::BACK, piece && relative_rank(us, to) < relative_rank(us, from));
    add(Hint::LESS_ROOM, piece && r1 <= r0 - 2);
    add(Hint::OFFERS_MINOR, same && minor); add(Hint::OFFERS_ROOK, same && type == ROOK); add(Hint::OFFERS_QUEEN, same && type == QUEEN);
    add(Hint::KING, king && !castles); add(Hint::QUEEN, type == QUEEN); add(Hint::ROOK, type == ROOK);
    add(Hint::KING_PAWN, pawn && relative_rank(us, from) == 1 && file_of(b.king_square(us)) != 3 && file_of(b.king_square(us)) != 4 && std::abs(file_of(from) - file_of(b.king_square(us))) <= 1);
    add(Hint::EDGE_PAWN, pawn && (was & rim));
    return all;
}

// --- The first look ---------------------------------------------------------
// What would the other side like, and what comes next? Those are questions about
// other positions, and there a first look has to do: the simple questions only,
// with weights of their own (or everything would depend on itself).
constexpr double FIRST[] = {2.12, 0.06, 0.36, 0.51, 1.00, 0.92, 2.35, 0.31, 0.79, 0.62, 0.94, 0.59, 0.28, 1.31, 0.84, 0.14, 1.17, 1.12, 0.96, 1.02, 0.63, 0.10, 0.77, 1.75};
constexpr std::pair<Hint::Kind, double> FIRST_AGAINST[] = {{Hint::BACK, -0.29}, {Hint::LESS_ROOM, -0.56}, {Hint::OFFERS_MINOR, -0.71}, {Hint::OFFERS_ROOK, -0.42}, {Hint::OFFERS_QUEEN, -0.39}, {Hint::KING, -0.51}, {Hint::QUEEN, -0.31}, {Hint::ROOK, -0.64}, {Hint::KING_PAWN, -0.62}, {Hint::EDGE_PAWN, -0.23}};
double first_weight(Hint::Kind k) {
    if (k <= Hint::GIVES_CHECK) return FIRST[k];
    for (const auto& [kind, w] : FIRST_AGAINST) if (kind == k) return w;
    return 0;
}
struct Glance { Move move; double score; std::vector<Hint> hints; };
std::vector<Glance> first_look(const Board& b) {
    std::vector<Glance> all;
    if (b.in_check()) return all;
    const Scene scene(b);
    MoveList legal;
    generate_legal_moves(b, legal);
    for (const Move m : legal) {
        if (m.is_capture() || m.is_promotion() || loose_pieces(played(b, {m}), scene.us)) continue;
        Glance g{m, 0, hints_of(scene, m)};
        for (const Hint& h : g.hints) g.score += first_weight(h.kind);
        all.push_back(std::move(g));
    }
    std::stable_sort(all.begin(), all.end(), [](const Glance& x, const Glance& y) { return x.score > y.score; });
    return all;
}
Board passed(const Board& b) { Board x = b; x.make_null_move(); return x; }

// --- The facts --------------------------------------------------------------
int worth_of(PieceType t) { constexpr int V[] = {1, 3, 3, 5, 9, 99}; return V[int(t)]; }
int army(const Board& b, Color c) { int n = 0; for (Bitboard p = b.pieces(c) & ~b.pieces(KING); p;) n += worth_of(type_of(b.piece_on(pop_lsb(p)))); return n; }
Bitboard aimed_at_king(const Board& b, Color by) {
    const Square k = b.king_square(opposite(by));
    Bitboard all = 0;
    for (Bitboard p = men_of(b, by); p;) if (const Square s = pop_lsb(p); hits(b, s) & (king_attacks(k) | square_bb(k))) all |= square_bb(s);
    return all;
}
bool in_the_middle(Square king) { return file_of(king) == 3 || file_of(king) == 4; }
Bitboard cover_of(const Board& b, Color c) {
    const Square k = b.king_square(c);
    Bitboard all = 0;
    for (Bitboard p = b.pieces(c, PAWN); p;) {
        const Square s = pop_lsb(p);
        const int up = relative_rank(c, s) - relative_rank(c, k);
        if (std::abs(file_of(s) - file_of(k)) <= 1 && up >= 1 && up <= 2) all |= square_bb(s);
    }
    return all;
}
constexpr Bitboard MIDDLE = (1ULL << 27) | (1ULL << 28) | (1ULL << 35) | (1ULL << 36), LIGHT = 0x55AA55AA55AA55AAULL;
Bitboard locked_center(const Board& b) {
    const Bitboard inner = file_bb(2) | file_bb(3) | file_bb(4) | file_bb(5), low = (b.pieces(BLACK, PAWN) >> 8) & b.pieces(WHITE, PAWN) & inner;
    return low | low << 8;
}
Bitboard open_files(const Board& b) { Bitboard all = 0; for (int f = 0; f < 8; ++f) if (!(b.pieces(PAWN) & file_bb(f))) all |= file_bb(f); return all; }
std::uint64_t board_facts(const Board& b) {
    const Color us = b.side_to_move(), them = opposite(us);
    std::uint64_t all = 0;
    const auto set = [&](int f, bool is) { if (is) all |= 1ULL << f; };
    const int phase = b.game_phase();
    const Square ours = b.king_square(us), theirs = b.king_square(them);
    const auto wing = [](Square s) { return file_of(s) <= 2 ? 0 : file_of(s) >= 5 ? 2 : 1; };
    const Bitboard pawns = b.pieces(PAWN);
    set(Fact::THEIR_KING_MID, phase >= 16 && in_the_middle(theirs)), set(Fact::OUR_KING_MID, phase >= 16 && in_the_middle(ours));
    set(Fact::OPPOSITE, phase >= 12 && std::abs(wing(ours) - wing(theirs)) == 2);
    const int home = count_of(asleep(b, us)), away = count_of(asleep(b, them));
    set(Fact::AHEAD, away - home >= 2), set(Fact::BEHIND, home > away), set(Fact::ALL_OUT, !home), set(Fact::ASLEEP, home >= 3);
    set(Fact::UP, army(b, us) > army(b, them)), set(Fact::DOWN, army(b, us) < army(b, them));
    set(Fact::FEW_LEFT, phase <= 8), set(Fact::NO_QUEENS, !b.pieces(QUEEN));
    set(Fact::LOCKED, count_of(locked_center(b)) >= 4), set(Fact::OPEN_CENTER, count_of(pawns & (file_bb(3) | file_bb(4))) <= 1);
    set(Fact::OPEN_FILE, open_files(b));
    const bool pair = count_of(b.pieces(us, BISHOP)) >= 2, theirPair = count_of(b.pieces(them, BISHOP)) >= 2;
    set(Fact::PAIR, pair && !theirPair), set(Fact::THEIR_PAIR, theirPair && !pair);
    set(Fact::AIMED, count_of(aimed_at_king(b, us)) >= 2), set(Fact::AIMED_AT_US, count_of(aimed_at_king(b, them)) >= 2);
    set(Fact::BARE_KING, phase >= 12 && count_of(cover_of(b, them)) <= 1), set(Fact::OUR_BARE_KING, phase >= 12 && count_of(cover_of(b, us)) <= 1);
    const auto space = [&](Color c) { int n = 0; for (Bitboard p = b.pieces(c, PAWN); p;) if (const Square s = pop_lsb(p); file_of(s) >= 2 && file_of(s) <= 5) n += std::max(0, relative_rank(c, s) - 2); return n; };
    set(Fact::LESS_SPACE, space(us) - space(them) <= -2);
    const int active = count_of(active_of(b, them));
    set(Fact::NONE_OUT, !active_of(b, us)), set(Fact::THEY_REST, !active), set(Fact::THEY_PLAY, active >= 3);
    int least = 99;
    for (Bitboard p = b.pieces(us, KNIGHT) | b.pieces(us, BISHOP); p;) least = std::min(least, room_of(b, pop_lsb(p)));
    set(Fact::CRAMPED, least <= 1);
    return all;
}

// --- The second look: with all questions and facts --------------------------
struct Second {
    const Board& b;
    const Scene& s;
    std::vector<Glance> ours, theirs;
    Bitboard pinned, pinnedThem, loose;
    std::uint64_t board;
    explicit Second(const Scene& scene) : b(scene.b), s(scene), ours(first_look(b)), theirs(first_look(passed(b))), pinned(b.pinned_pieces(s.us)), pinnedThem(b.pinned_pieces(s.them)), loose(loose_pieces(b, s.them)), board(board_facts(b)) {}
};
// The connections with the whole board that are told: with that fact, the best
// move is of this kind clearly more often than usual. How many times as often,
// in the games it was found in, in others, and in games nobody had looked at
// (tools/finder_check, `fit`):
struct Told { Hint::Kind kind; Fact::Kind fact; };
constexpr Told TOLD[] = {
#include "finder_told.inc"
};
void explain_link(const Second& t, Hint& h, std::uint64_t facts, Bitboard targets, Bitboard twice, Square to) {
    const auto is = [&](int f) { return (facts >> f & 1) != 0; };
    const Board& b = t.b;
    // (That nothing protects it is no reason: such moves are even picked less
    // often than usual, x0.9. It simply goes away.)
    if ((h.kind == Hint::CHASES || h.kind == Hint::THREATENS) && is(Fact::TRAPPED) && targets == h.squares && count_of(targets) == 1) {
        h.because = "and that " + std::string(word_of(type_of(b.piece_on(lsb(targets))))) + " has hardly anywhere to go";
        return;
    }
    // Two at once: they can't look after both so easily.
    if ((h.kind == Hint::ATTACKS || h.kind == Hint::THREATENS) && is(Fact::TWO) && count_of(targets) >= 1) {
        const Bitboard other = twice & ~h.squares;
        if (other && (twice & h.squares)) { h.because = "and at the same time it attacks the " + piece_on_text(b, lsb(other)), h.reason = other; return; }
    }
    for (const Hint::Kind k : {Hint::WAKES, Hint::ROOM, Hint::CRAMPED, Hint::AT_KING, Hint::HEADS_OUT})
        if (h.kind == k && is(Fact::PAWN_BEHIND)) { h.because = "and a pawn of yours protects it on " + square_to_string(to), h.reason = square_bb(to); return; }
    if (h.kind == Hint::WAKES && is(Fact::CENTRAL)) { h.because = "and " + square_to_string(to) + " is a good place in the middle", h.reason = square_bb(to); return; }
    if ((h.kind == Hint::OPEN_FILE || h.kind == Hint::HALF_FILE) && is(Fact::FILE_WEAK)) {
        const Bitboard weak = file_bb(file_of(to)) & t.s.weak;
        h.because = "where " + name_of(t.s.them) + "'s " + piece_on_text(b, lsb(weak)) + " is weak", h.reason = weak;
        return;
    }
    for (const Told& x : TOLD) if (x.kind == h.kind && is(x.fact)) { h.board = x.fact; return; }
}
// Can the pawn that goes to `to` not stay there any more, as it could before?
bool stopped(const Board& before, const Board& after, Square to, Color them) {
    if (after.piece_on(to) != NO_PIECE) return true;
    const auto more = [&](const Board& x) { return count_of(x.attackers_to(to) & x.pieces(opposite(them))) - count_of(x.attackers_to(to) & x.pieces(them)); };
    return more(after) > more(before) && (more(after) > 0 || (pawn_attacks_of(after, opposite(them)) & ~pawn_attacks_of(before, opposite(them)) & square_bb(to)));
}
Candidate second_look(const Second& t, const Glance& g) {
    const Board& b = t.b;
    const Color us = t.s.us, them = t.s.them;
    const Move m = g.move;
    const Square from = m.from(), to = m.to();
    const PieceType type = type_of(b.piece_on(from));
    const Bitboard was = square_bb(from), at = square_bb(to), file = file_bb(file_of(to));
    const bool pawn = type == PAWN, king = type == KING, piece = !pawn && !king, minor = type == KNIGHT || type == BISHOP;
    Board x = b;
    x.make_move(m);
    const Bitboard before = pawn ? pawn_attacks(us, from) : hits(b, from), after = pawn ? pawn_attacks(us, to) : hits(x, to), fresh = after & ~before;
    const Square ourKing = b.king_square(us), theirKing = b.king_square(them);
    const std::string self = std::string(word_of(type)), they = name_of(them);
    const auto on = [&](Square q) { return piece_on_text(b, q); };
    std::vector<Hint> all = g.hints;
    const auto has = [&](Hint::Kind k) { return std::any_of(all.begin(), all.end(), [&](const Hint& h) { return h.kind == k; }); };
    const auto add = [&](Hint::Kind k, bool is, const std::string& text = {}, Bitboard squares = 0) { if (is) all.push_back({k, text, squares}); };

    // Pins: to the king, or by a bishop or rook to the queen.
    Bitboard pins = x.pinned_pieces(them) & ~t.pinnedThem & ~x.pieces(PAWN);
    Square behind = pins ? theirKing : NO_SQUARE;
    if (!pins && (type == BISHOP || type == ROOK))
        for (Bitboard q = x.pieces(them, QUEEN); q;) {
            const Square queen = pop_lsb(q);
            const Bitboard between = between_bb(to, queen) & x.occupied();
            if (count_of(between) == 1 && (between & men_of(x, them)) && (after & between) && (piece_attacks(x.piece_on(to), to, x.occupied() & ~between) & square_bb(queen))) pins = between, behind = queen;
        }
    add(Hint::PINS, pins, pins ? "pins the " + on(lsb(pins)) + " to the " + (behind == theirKing ? "king" : "queen") : "", pins ? pins | square_bb(behind) : 0);
    const Bitboard freed = t.pinned & ~x.pinned_pieces(us) & (king ? ~0ULL : ~was);
    add(Hint::UNPINS, freed, freed ? "gets your " + on(lsb(freed)) + " out of the pin" : "", freed);

    // What they'd like, and what could come next.
    for (const Glance& w : t.theirs) {
        const auto chase = std::find_if(w.hints.begin(), w.hints.end(), [](const Hint& h) { return h.kind == Hint::CHASES; });
        if (chase == w.hints.end() || (chase->squares & was) || !(chase->squares & b.pieces(us)) || !stopped(b, x, w.move.to(), them)) continue;
        // Fewer protectors than attackers makes it unlikely. Only told if it's impossible, or loses something.
        const auto loses = [&] {
            MoveList legal;
            generate_legal_moves(x, legal);
            for (const Move y : legal) if (y.from() == w.move.from() && y.to() == w.move.to()) return loose_pieces(played(x, {y}), them) != 0;
            return true;
        };
        add(Hint::STOPS_PUSH, true, !loses() ? "" : "stops " + push_text(w.move.from(), w.move.to()) + ", which would chase your " + on(lsb(chase->squares)), square_bb(w.move.from()) | square_bb(w.move.to()));
        break;
    }
    if (!x.in_check()) {
        if (!t.theirs.empty() && t.theirs[0].score >= 1.5) {
            const Move w = t.theirs[0].move;
            MoveList legal;
            generate_legal_moves(x, legal);
            const bool there = std::any_of(legal.begin(), legal.end(), [&](Move y) { return y.from() == w.from() && y.to() == w.to() && !y.is_capture() && !loose_pieces(played(x, {y}), them); });
            add(Hint::STOPS_WISH, !there, "", square_bb(w.from()) | square_bb(w.to()));  // (not told: what they really want is the engine's to say)
        }
        const Board y = passed(x);
        const std::vector<Glance> next = first_look(y);
        if (!next.empty() && next[0].score - t.ours[0].score >= 1.0) {
            const Glance& n = next[0];
            const auto top = std::max_element(n.hints.begin(), n.hints.end(), [](const Hint& p, const Hint& q) { return first_weight(p.kind) < first_weight(q.kind); });
            // (Only told if it's really this move that makes it possible.)
            const bool before = std::any_of(t.ours.begin(), t.ours.end(), [&](const Glance& o) { return o.move.from() == n.move.from() && o.move.to() == n.move.to(); });
            const bool told = has(Hint::CLEARS_CHASE) || has(Hint::CLEARS_CASTLE) || top->text.empty() || before || n.move.from() == to || first_weight(top->kind) < 0.5;
            add(Hint::PREPARES, true, told ? "" : "gets ready for " + san_text(y, n.move) + ", which " + top->text, square_bb(n.move.from()) | square_bb(n.move.to()));
        }
        const Bitboard take = loose_pieces(y, them) & ~t.loose;
        add(Hint::THREATENS, take, take ? "threatens to take the " + on(lsb(take)) : "", take);
    }

    // Better places.
    if (minor && !is_outpost(b, us, to)) {
        Bitboard now = 0, then = 0;
        for (Bitboard q = before & ~b.occupied(); q;) if (const Square o = pop_lsb(q); is_outpost(b, us, o)) now |= square_bb(o);
        for (Bitboard q = after & ~x.occupied(); q;) if (const Square o = pop_lsb(q); is_outpost(x, us, o) && !(pawn_attacks_of(x, them) & square_bb(o))) then |= square_bb(o);
        add(Hint::HEADS_OUT, then && !now, then ? "brings your " + self + " within reach of " + squares_text(then & (0 - then)) + ", where no pawn can chase it away" : "", then & (0 - then));
    }
    if ((type == ROOK || type == QUEEN) && !(file & b.pieces(us, PAWN)) && file_of(from) != file_of(to)) {
        const Bitboard other = after & file & (b.pieces(us, ROOK) | b.pieces(us, QUEEN)) & ~was;
        add(Hint::DOUBLES, other, other ? "joins the " + on(lsb(other)) + " on the " + file_text(file_of(to)) : "", other);
    }
    add(Hint::SEVENTH, type == ROOK && relative_rank(us, to) == 6, "puts your rook on " + they + "'s second rank, where it attacks from behind", at);
    for (Bitboard p = piece ? passed_pawns(b, them) : 0; p;) if (const Square q = pop_lsb(p); int(to) == int(q) + (them == WHITE ? 8 : -8)) add(Hint::BLOCKS, true, "stops the passed " + on(q), square_bb(q));
    const auto out = [](Square q) { return std::max(std::abs(2 * file_of(q) - 7), std::abs(2 * rank_of(q) - 7)); };
    add(Hint::KING_IN, king && b.game_phase() <= 10 && out(to) < out(from), "brings your king closer to the middle", at);
    if (const Bitboard rooks = b.pieces(us, ROOK); count_of(rooks) == 2 && type != ROOK && !(rook_attacks(lsb(rooks), b.occupied()) & rooks) && (rook_attacks(lsb(rooks), x.occupied()) & x.pieces(us, ROOK)))
        add(Hint::CONNECTS, true, "connects your rooks", rooks);
    add(Hint::ROOK_LEVER, pawn && (after & b.pieces(them, PAWN)) && (file & b.pieces(us, ROOK)), "can open the " + file_text(file_of(to)) + " for your rook behind it", file & b.pieces(us, ROOK));
    const Bitboard bishops = b.pieces(them, BISHOP);
    const bool light = at & LIGHT;
    add(Hint::OTHER_COLOR, minor && count_of(bishops) == 1 && ((bishops & LIGHT) != 0) != light && ((was & LIGHT) != 0) != light && relative_rank(us, to) >= 3, std::string("goes to a ") + (light ? "light" : "dark") + " square, which " + they + "'s only bishop can never reach", at | bishops);
    const Bitboard own = king ? 0 : fresh & MIDDLE & b.pieces(us, PAWN), foe = king ? 0 : fresh & MIDDLE & b.pieces(them, PAWN);
    add(Hint::SUPPORTS, own, own ? "protects your " + on(lsb(own)) + " in the center once more" : "", own);
    add(Hint::HITS_CENTER, foe, foe ? "goes at the " + on(lsb(foe)) + " in the center" : "", foe);
    const Bitboard mates = (at << 1 | at >> 1) & MIDDLE & b.pieces(us, PAWN);
    add(Hint::DUO, pawn && (at & MIDDLE) && mates, "puts two pawns side by side in the center", at | mates);
    add(Hint::WEDGE, pawn && relative_rank(us, to) == 4 && (pawn_attacks_of(x, us) & at), "puts a protected pawn on " + square_to_string(to) + ", which takes " + squares_text(after) + " away from " + they, after);

    // Only weighed.
    const Bitboard ring = king_attacks(ourKing) | square_bb(ourKing);
    add(Hint::LUFT, pawn && (ring & was) && relative_rank(us, ourKing) == 0 && !(king_attacks(ourKing) & ~b.pieces(us) & ~(us == WHITE ? 0xFFULL : 0xFFULL << 56)));
    add(Hint::FACES_KING, type == ROOK && file_of(to) == file_of(theirKing) && file_of(from) != file_of(theirKing));
    Bitboard joined = 0;
    for (Bitboard p = piece ? fresh & b.pieces(them) & ~b.pieces(KING) : 0; p;) if (const Square q = pop_lsb(p); b.attackers_to(q) & b.pieces(us) & ~was) joined |= square_bb(q);
    add(Hint::JOINS, joined);

    // The facts about this move.
    Candidate c{m, 0, {}, {}, t.board};
    const auto set = [&](int f, bool is) { if (is) c.facts |= 1ULL << f; };
    Bitboard targets = pins;
    for (const Hint& h : all) if (h.kind == Hint::CHASES || h.kind == Hint::ATTACKS || h.kind == Hint::WEAK_PAWN || h.kind == Hint::LEVER) targets |= square_bb(lsb(h.squares));
    for (Bitboard p = targets; p;) {
        const Square q = pop_lsb(p);
        const PieceType what = type_of(b.piece_on(q));
        set(Fact::LOOSE, !(b.attackers_to(q) & b.pieces(them)));
        set(Fact::WORTH_MORE, !king && worth_of(what) > worth_of(type));
        set(Fact::ATTACKED_TWICE, b.attackers_to(q) & b.pieces(us) & ~was);
        set(Fact::ONLY_ONE, t.s.active == square_bb(q));
        if (what == PAWN) continue;
        int ways = 0;
        for (Bitboard e = hits(b, q) & ~b.pieces(them); e;) ways += !(b.attackers_to(pop_lsb(e)) & b.pieces(us));
        set(Fact::TRAPPED, ways <= 1);
        set(Fact::AIMED_AT_KING, hits(b, q) & ring);
    }
    const Bitboard twice = targets ? fresh & (men_of(b, them) | t.s.weak) : 0;
    set(Fact::TWO, count_of(twice) >= 2);
    set(Fact::PAWN_BEHIND, pawn_attacks_of(x, us) & at);
    Bitboard chasers = 0;
    for (Bitboard p = b.pieces(them, PAWN); p;) if (const Square q = pop_lsb(p); std::abs(file_of(q) - file_of(to)) == 1 && relative_rank(them, q) < relative_rank(them, to)) chasers |= square_bb(q);
    set(Fact::UNCHASED, piece && !chasers);
    set(Fact::CENTRAL, at & (file_bb(2) | file_bb(3) | file_bb(4) | file_bb(5)) & (0xFFFFFFFFULL << 16));
    if (type == ROOK || pawn) {
        set(Fact::FILE_AT_KING, std::abs(file_of(to) - file_of(theirKing)) <= 1);
        set(Fact::FILE_WEAK, file & t.s.weak);
        set(Fact::FILE_FREE, !(file & (b.pieces(them, ROOK) | b.pieces(them, QUEEN))));
    }
    const auto jobs = std::count_if(all.begin(), all.end(), [](const Hint& h) { return h.kind < Hint::BACK && h.kind != Hint::GUARDS && h.kind != Hint::STOPS_WISH && h.kind != Hint::PREPARES; });
    set(Fact::TWO_JOBS, jobs == 3), set(Fact::MANY_JOBS, jobs >= 4);

    // Weigh it, and say what makes it count for more.
    for (Hint& h : all) {
        h.worth = WEIGHTS[h.kind];
        for (const Link& l : LINKS) if (l.kind == h.kind && (c.facts >> l.fact & 1)) h.worth += l.weight;
        c.score += h.worth, c.kinds.push_back(h.kind);
        if (h.text.empty()) continue;
        explain_link(t, h, c.facts, targets, twice, to);
        c.hints.push_back(std::move(h));
    }
    std::stable_sort(c.hints.begin(), c.hints.end(), [](const Hint& p, const Hint& q) { return p.worth > q.worth; });
    // More room for a sleeping piece: that it's in the game then goes without saying.
    if (std::any_of(c.hints.begin(), c.hints.end(), [](const Hint& h) { return h.kind == Hint::ROOM || h.kind == Hint::CRAMPED; })) std::erase_if(c.hints, [](const Hint& h) { return h.kind == Hint::WAKES; });
    return c;
}
int balance(const Board& b, Color c) {
    constexpr int VALUE[] = {100, 300, 300, 500, 900, 0};
    int n = 0;
    for (Bitboard p = b.occupied(); p;) { const Piece q = b.piece_on(pop_lsb(p)); n += (color_of(q) == c ? 1 : -1) * VALUE[int(type_of(q))]; }
    return n;
}
// Material won in this line, once it has calmed down.
int won(const Board& b, std::vector<Move> moves) {
    if (moves.size() > 8) moves.resize(8);
    const Color us = b.side_to_move();
    return balance(played(b, to_quiet_end(b, moves)), us) - balance(b, us);
}
}  // namespace

const char* hint_name(Hint::Kind k) {
    constexpr const char* NAMES[] = {"chases", "frees sleeper", "clears chase", "clears center", "opens way", "clears castle", "castles", "wakes", "cramped", "room", "from rim", "flees", "covers", "attacks", "weak pawn", "at king",
                                     "open file", "half file", "lever", "passed", "outpost", "guards", "center", "check",
                                     "pins", "unpins", "stops push", "stops wish", "prepares", "heads for outpost", "doubles", "seventh", "blocks passer", "king in", "connects", "rook lever", "threatens", "other color", "supports", "hits center", "duo", "wedge", "usual", "back", "less room", "offers minor", "offers rook", "offers queen", "king", "queen", "rook", "king pawn", "edge pawn", "luft", "faces king", "joins", "very usual"};
    static_assert(std::size(NAMES) == Hint::COUNT);
    return NAMES[k];
}
double weight_of(Hint::Kind k) { return WEIGHTS[k]; }

const char* fact_name(int fact) {
    constexpr const char* NAMES[] = {"their king in the middle", "our king in the middle", "kings on opposite wings", "ahead in development", "behind in development", "up material", "down material", "few pieces left", "no queens", "locked center", "open center", "an open file",
                                     "our two bishops", "their two bishops", "two of ours aim at their king", "two of theirs aim at our king", "their king has little cover", "our king has little cover", "less space", "none of ours has come forward", "three or more asleep", "nobody asleep", "a minor piece hardly moves", "none of theirs has come forward", "three or more of theirs are active",
                                     "target is unprotected", "target is worth more", "target can't get away", "target is attacked already", "target is their only active piece", "target aims at our king", "hits two",
                                     "a pawn protects it there", "no pawn can chase it there", "in the middle", "file next to their king", "weak pawn on the file", "no rook of theirs on the file", "three jobs", "four jobs or more"};
    static_assert(std::size(NAMES) == Fact::COUNT);
    return NAMES[fact];
}
std::string fact_text(int fact, Color us, const Board& b, Bitboard* squares) {
    const Color them = opposite(us);
    const std::string they = name_of(them);
    const auto show = [&](Bitboard s) { if (squares) *squares |= s; };
    switch (fact) {
        case Fact::THEIR_KING_MID: show(square_bb(b.king_square(them))); return they + "'s king is still in the middle";
        case Fact::OUR_KING_MID: show(square_bb(b.king_square(us))); return "your own king is still in the middle";
        case Fact::AHEAD: show(asleep(b, them)); return "you have more pieces out than " + they;
        case Fact::BEHIND: show(asleep(b, us)); return they + " has more pieces out than you";
        case Fact::LOCKED: show(locked_center(b)); return "the center is locked";
        case Fact::OPEN_CENTER: return "the center is open";
        case Fact::OPEN_FILE: show(open_files(b)); return count_of(open_files(b) & 0xFF) > 1 ? "some files are open already" : "the " + file_text(file_of(lsb(open_files(b)))) + " is open already";
        case Fact::BARE_KING: show(square_bb(b.king_square(them))); return they + "'s king has hardly any pawns in front of it";
        case Fact::OUR_BARE_KING: show(square_bb(b.king_square(us))); return "your own king has hardly any pawns in front of it";
        case Fact::AIMED: show(aimed_at_king(b, us)); return std::string(count_of(aimed_at_king(b, us)) > 2 ? "several" : "two") + " of your pieces already look at " + they + "'s king";
        case Fact::NONE_OUT: return "none of your pieces has come forward yet";
        default: return {};
    }
}
std::string fact_reason(int fact, Color us, const Board& b) {
    const std::string they = name_of(opposite(us));
    switch (fact) {
        case Fact::THEIR_KING_MID: return "with " + they + "'s king still in the middle";
        case Fact::OUR_KING_MID: return "with your own king still in the middle";
        case Fact::AHEAD: return "with more of your pieces out than " + they + "'s";
        case Fact::BEHIND: return "with more of " + they + "'s pieces out than yours";
        case Fact::LOCKED: return "with the center locked";
        case Fact::OPEN_CENTER: return "with the center open";
        case Fact::OPEN_FILE: return count_of(open_files(b) & 0xFF) > 1 ? "with files open already" : "with the " + file_text(file_of(lsb(open_files(b)))) + " open already";
        case Fact::BARE_KING: return "with so few pawns in front of " + they + "'s king";
        case Fact::OUR_BARE_KING: return "with so few pawns in front of your king";
        case Fact::AIMED: return std::string("with ") + (count_of(aimed_at_king(b, us)) > 2 ? "several" : "two") + " of your pieces looking at that king already";
        case Fact::NONE_OUT: return "with none of your pieces forward yet";
        default: return {};
    }
}
std::string against_text(const Candidate& c, const Board& b) {
    const auto has = [&](Hint::Kind k) { return std::find(c.kinds.begin(), c.kinds.end(), k) != c.kinds.end(); };
    const auto is = [&](int f) { return (c.facts >> f & 1) != 0; };
    // Picked only x0.81, x0.70 and x0.73 as often as usual, and x0.69, x0.62 and x0.33.
    if (has(Hint::LEVER) && is(Fact::BEHIND)) return "Opening lines rarely helps you " + fact_reason(Fact::BEHIND, b.side_to_move(), b);
    if (has(Hint::CASTLES) && is(Fact::LOCKED)) return "There's no hurry to castle " + fact_reason(Fact::LOCKED, b.side_to_move(), b);
    return {};
}

std::vector<Candidate> candidates(const Board& b) {
    std::vector<Candidate> all;
    if (b.in_check()) return all;
    const Scene scene(b);
    const Second second(scene);
    for (const Glance& g : second.ours) all.push_back(second_look(second, g));
    std::stable_sort(all.begin(), all.end(), [](const Candidate& x, const Candidate& y) { return x.score > y.score; });
    return all;
}

std::vector<BlockedPush> blocked_pushes(const Board& b) {
    std::vector<BlockedPush> all;
    for (const Push& p : Scene(b).pushes) if (p.target != NO_SQUARE && count_of(p.blockers) == 1) all.push_back({p.from, p.to, lsb(p.blockers), p.target});
    return all;
}

std::string picture_text(const Board& b, Color you, Bitboard* squares) {
    if (b.game_phase() < 16) return {};  // (few pieces left: nobody is asleep any more)
    const Color them = opposite(you);
    const Bitboard active = active_of(b, them), rest = asleep(b, them);
    const std::string they = name_of(them);
    const auto named = [&](Bitboard who) { std::vector<std::string> all; while (who) all.push_back(piece_on_text(b, pop_lsb(who))); return listed(all); };
    std::string text;
    // (Only rooks at home: that's so in every opening. And nobody forward says
    // something only if enough of them are still at home.)
    if (count_of(rest) >= (active ? 2 : 3) && count_of(active) <= 2 && count_of(rest & ~b.pieces(ROOK)) >= (active ? 1 : 2)) {
        text = active ? "Of " + they + "'s pieces only the " + named(active) + (count_of(active) > 1 ? " have" : " has") + " come forward" : "None of " + they + "'s pieces has come forward yet";
        text += (active ? ": the " : ", and the ") + named(rest) + not_developed(b, rest) + ".";
    }
    if (squares && !text.empty()) *squares = active | rest;
    return text;
}

Finder::Finder(const Board& b, const std::vector<Move>& best) : start(b), line(best) {
    if (line.empty() || line[0].is_capture() || line[0].is_promotion() || b.in_check()) { finished = true; return; }
    const std::vector<Candidate> all = candidates(b);
    const auto me = std::find_if(all.begin(), all.end(), [&](const Candidate& c) { return c.move == line[0]; });
    if (me == all.end() || all.size() < 4) { finished = true; return; }
    Found f;
    f.best = line[0], f.rank = int(me - all.begin()), f.hints = me->hints;
    for (int i = 0; i < LOOKED_AT; ++i) if (all[i].move != line[0]) list.push_back(all[i]);
    found = std::move(f);
    ask();
}
void Finder::ask() {
    while (at <= list.size()) {
        wanted = played(start, {at ? list[at - 1].move : line[0]});
        if (!is_over(wanted)) return;
        if (!at) { found.reset(), finished = true; return; }
        ++at;
    }
    finished = true;
}
void Finder::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    if (!lines.empty() && !lines[0].moves.empty()) {
        const double p = 1 - points(lines[0].score);
        const int loses = won(wanted, lines[0].moves);
        if (!at) best = p, bestWon = -loses;
        else {
            Rival r;
            r.idea = list[at - 1], r.cost = best - p, r.line = lines[0].moves, r.score = flipped(lines[0].score), r.lost = loses;
            r.verdict = r.cost < SAME ? Rival::AS_GOOD : r.cost < CLEARLY ? Rival::LESS : lines[0].score.mateIn > 0 || (loses >= 80 && -loses < bestWon) ? Rival::LOSES : Rival::WORSE;
            for (std::size_t i = 2; i < line.size() && i <= 6; i += 2) r.comesLater = r.comesLater || (line[i].from() == r.idea.move.from() && line[i].to() == r.idea.move.to());
            found->rivals.push_back(std::move(r));
        }
    } else if (!at) { found.reset(), finished = true; return; }
    ++at;
    ask();
}
