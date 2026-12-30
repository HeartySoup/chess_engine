#include "finder.h"

#include <algorithm>
#include <bit>
#include <iterator>

#include "bitboard.h"
#include "line_words.h"
#include "move_facts.h"
#include "movegen.h"
#include "squares.h"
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
    int least = 99;
    explicit Scene(const Board& board) : b(board), us(b.side_to_move()), them(opposite(us)) {
        active = active_of(b, them), sleepers = asleep(b, us), weak = weak_pawns(b, them), passers = passed_pawns(b, us);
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
                                     "open file", "half file", "lever", "passed", "outpost", "guards", "center", "check", "back", "less room", "offers minor", "offers rook", "offers queen", "king", "queen", "rook", "king pawn", "edge pawn"};
    static_assert(std::size(NAMES) == Hint::COUNT);
    return NAMES[k];
}
double weight_of(Hint::Kind k) { return WEIGHTS[k]; }

std::vector<Candidate> candidates(const Board& b) {
    std::vector<Candidate> all;
    if (b.in_check()) return all;
    const Scene scene(b);
    MoveList legal;
    generate_legal_moves(b, legal);
    for (const Move m : legal) {
        if (m.is_capture() || m.is_promotion() || loose_pieces(played(b, {m}), scene.us)) continue;
        Candidate c{m, 0, {}, {}};
        for (Hint& h : hints_of(scene, m)) {
            c.score += WEIGHTS[h.kind], c.kinds.push_back(h.kind);
            if (!h.text.empty()) c.hints.push_back(std::move(h));
        }
        std::stable_sort(c.hints.begin(), c.hints.end(), [](const Hint& x, const Hint& y) { return WEIGHTS[x.kind] > WEIGHTS[y.kind]; });
        // More room for a sleeping piece: that it's in the game then goes without saying.
        if (std::any_of(c.hints.begin(), c.hints.end(), [](const Hint& h) { return h.kind == Hint::ROOM || h.kind == Hint::CRAMPED; })) std::erase_if(c.hints, [](const Hint& h) { return h.kind == Hint::WAKES; });
        all.push_back(std::move(c));
    }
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
        text += (active ? ": the " : ", and the ") + named(rest) + " are still at home.";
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
