#include "board_labels.h"

#include <algorithm>
#include <bit>

#include "move_facts.h"
#include "movegen.h"
#include "position_facts.h"
#include "squares.h"
#include "words.h"

namespace {

constexpr int VALUE[] = {100, 300, 300, 500, 900, 10000};
constexpr int A_PAWN = 90;  // an exchange that wins this much wins something
int value_of(const Board& b, Square s) { return VALUE[int(type_of(b.piece_on(s)))]; }
Bitboard attacks_from(const Board& b, Square s) { return piece_attacks(b.piece_on(s), s, b.occupied()); }

Bitboard all_attackers(const Board& b, Square s, Color c) {
    Bitboard left = b.occupied(), found = 0;
    while (const Bitboard more = b.attackers_to(s, left) & left & ~found) {
        found |= more;
        left &= ~more;
    }
    return found & b.pieces(c);
}

std::string times(int n) { return n == 1 ? "once" : n == 2 ? "twice" : std::to_string(n) + " times"; }

struct Finder {
    const Board& b;
    std::vector<BoardLabel> found;

    void add(BoardLabel::Kind kind, Square s, Color good, double weight, std::string here, std::string hidden = "", Bitboard squares = 0) {
        found.push_back({kind, s, good, weight, std::move(here), std::move(hidden), squares | square_bb(s), {}, false});
    }

    // What `guard` protects only on paper: what could be won if it can't take back.
    Bitboard on_paper(Square guard, Bitboard line) const {
        const Color own = color_of(b.piece_on(guard));
        Bitboard lost = 0;
        for (Bitboard t = attacks_from(b, guard) & b.pieces(own) & ~b.pieces(KING) & ~line; t;) {
            const Square s = pop_lsb(t);
            if (exchange(b, s, opposite(own)) < A_PAWN && exchange(b, s, opposite(own), square_bb(guard)) >= A_PAWN) lost |= square_bb(s);
        }
        return lost;
    }

    void pins() {
        for (Color c : {WHITE, BLACK})
            for (const Pin& p : pins_on(b, c)) {
                const bool king = type_of(b.piece_on(p.behind)) == KING;
                const std::string by = "the " + piece_on_text(b, p.by), behind = king ? "the king" : "the " + piece_on_text(b, p.behind);
                const Bitboard line = line_bb(p.by, p.behind), paper = on_paper(p.piece, line);
                std::string hidden;
                if (paper) hidden = "So it protects " + the_pieces(b, paper) + " only on paper: " + (king ? "it isn't allowed to take back." : "if it takes back, " + behind + " is lost.");
                // A pinned pawn matters only for what it can't guard.
                const bool pawn = type_of(b.piece_on(p.piece)) == PAWN;
                if (pawn && !paper) continue;
                add(BoardLabel::PINNED, p.piece, opposite(c), (king ? 34 : 28) + (paper ? 30 : 0) + value_of(b, p.piece) / 60.0,
                    king ? "If it leaves the line, " + by + " attacks the king. So it isn't allowed to." : "If it moves away, " + by + " can take " + behind + ".", hidden, square_bb(p.by) | square_bb(p.behind) | paper);
            }
    }

    void counts() {
        for (Color c : {WHITE, BLACK}) {
            const Color them = opposite(c);
            // Protectors, and what would be lost without them.
            Bitboard needed[SQUARE_NB] = {};
            for (Bitboard p = b.pieces(c) & ~b.pieces(KING); p;) {
                const Square s = pop_lsb(p);
                const Bitboard attackers = all_attackers(b, s, them), guards = all_attackers(b, s, c);
                const bool pawn = type_of(b.piece_on(s)) == PAWN;
                if (!attackers) {
                    if (!guards && !pawn && type_of(b.piece_on(s)) != QUEEN)
                        add(BoardLabel::LOOSE, s, them, 12 + value_of(b, s) / 100.0, "Nothing protects it, and nothing attacks it yet.");
                    continue;
                }
                if (exchange(b, s, them) >= A_PAWN) continue;  // whether it can really be won has to be tried out
                for (Bitboard g = guards; g;) {
                    const Square guard = pop_lsb(g);
                    if (exchange(b, s, them, square_bb(guard)) >= A_PAWN) needed[guard] |= square_bb(s);
                }
                // One attacker more (a knight, say), or one protector less.
                const int a = std::popcount(attackers), d = std::popcount(guards);
                if (a < d || !d) continue;
                bool falls = false;
                for (Bitboard g = guards; g && !falls;) falls = exchange(b, s, them, square_bb(pop_lsb(g))) >= A_PAWN;
                if (!falls) continue;
                add(BoardLabel::TARGET, s, them, 20 + value_of(b, s) / 50.0 + (pawn ? 0 : 6),
                    "It's attacked " + times(a) + " and protected " + times(d) + ". One protector less, and it can be won.", "", attackers | guards);
            }
            for (Bitboard p = b.pieces(c); p;) {
                const Square s = pop_lsb(p);
                if (std::popcount(needed[s]) < 2) continue;
                add(BoardLabel::OVERWORKED, s, them, 38, "It has to protect " + the_pieces(b, needed[s]) + ". If it takes back on one square, the other is left alone.", "", needed[s]);
            }
        }
    }

    void trapped() {
        for (Color c : {WHITE, BLACK}) {
            const Color them = opposite(c);
            for (Bitboard p = b.pieces(c) & ~b.pieces(PAWN) & ~b.pieces(KING); p;) {
                const Square s = pop_lsb(p);
                // At home behind its own pieces it's only not in the game yet.
                if (relative_rank(c, s) < 2 && !b.is_attacked(s, them)) continue;
                if (b.pinned_pieces(c) & square_bb(s)) continue;
                const Bitboard blockers = b.occupied();
                bool safe = false;
                const Bitboard ways = attacks_from(b, s) & ~b.pieces(c);
                for (Bitboard t = ways; t && !safe;) {
                    const Square to = pop_lsb(t);
                    const int takes = b.piece_on(to) == NO_PIECE ? 0 : value_of(b, to);
                    // The cheapest piece that could take it there.
                    const Bitboard occ = blockers & ~square_bb(s);
                    Bitboard by = b.attackers_to(to, occ) & b.pieces(them) & ~square_bb(to);
                    if (!by) { safe = true; break; }
                    int cheapest = 20000;
                    for (Bitboard x = by; x;) cheapest = std::min(cheapest, value_of(b, pop_lsb(x)));
                    const bool guarded = (b.attackers_to(to, occ) & b.pieces(c) & ~square_bb(s)) != 0;
                    const int loses = guarded ? value_of(b, s) - (cheapest == 10000 ? 20000 : cheapest) : value_of(b, s);
                    safe = loses - takes < A_PAWN;
                }
                if (safe) continue;
                const bool attacked = b.is_attacked(s, them);
                add(BoardLabel::TRAPPED, s, them, 30 + value_of(b, s) / 30.0 + (attacked ? 15 : 0), ways ? "On every square that it can go to, it would be lost." : "All its ways are blocked by its own pieces.",
                    exchange(b, s, them) >= A_PAWN ? "" : "Nothing can win it yet, but one more attack on it would.", square_bb(s) | (ways & ~b.occupied()));
            }
        }
    }

    // The facts that the explanation of the position uses, too.
    void position() {
        for (const PositionFact& f : position_facts(b)) {
            const Color owner = opposite(f.good);
            switch (f.kind) {
                case PositionFact::WEAK_PAWNS:
                    for (Bitboard p = f.squares; p;) {
                        const Square s = pop_lsb(p);
                        const bool open = !(file_bb(file_of(s)) & ahead_of(owner, s) & b.pieces(PAWN));
                        const bool alone = is_isolated(b, owner, s);
                        add(BoardLabel::WEAK_PAWN, s, f.good, 18 + (open ? 6 : 0), std::string(alone ? "There's no pawn of its own next to it that could protect it" : "The pawns next to it have gone past it, so they can't protect it any more") +
                            (open && (b.pieces(f.good, ROOK) | b.pieces(f.good, QUEEN)) ? ", and rooks can attack it along the " + file_text(file_of(s)) + "." : "."));
                    }
                    break;
                case PositionFact::PASSED_PAWN: {
                    const Square s = lsb(f.squares), next = Square(s + (f.good == WHITE ? 8 : -8));
                    std::string here = "No enemy pawn stands in front of it or next to its way.";
                    if (b.piece_on(next) != NO_PIECE && color_of(b.piece_on(next)) != f.good) here += " But the " + piece_on_text(b, next) + " blocks it.";
                    add(BoardLabel::PASSED_PAWN, s, f.good, std::max(12.0, std::min(60.0, f.weight)), here);
                    break;
                }
                case PositionFact::OUTPOST: add(BoardLabel::STRONG, lsb(f.squares), f.good, f.weight, "No pawn can ever chase it away from here."); break;
                case PositionFact::SEVENTH_RANK: add(BoardLabel::STRONG, lsb(f.squares), f.good, f.weight, "From here it attacks the pawns from the side, and keeps the king on the edge."); break;
                case PositionFact::OPEN_FILE: add(BoardLabel::STRONG, lsb(f.squares), f.good, f.weight, "It has the open " + file_text(file_of(lsb(f.squares))) + " for itself."); break;
                case PositionFact::STUCK_PIECE: {
                    // (The bad bishop first, then the pawns that are in its way.)
                    Bitboard who = f.squares & ~b.pieces(PAWN);
                    if (!who) break;
                    const Square s = lsb(who);
                    const Bitboard pawns = f.squares & b.pieces(PAWN);
                    add(BoardLabel::STUCK, s, f.good, f.weight, pawns ? "Its own pawns on " + squares_text(pawns) + " stand on its color, and can't move out of the way." : f.text.substr(f.text.find(": ") == std::string::npos ? 0 : f.text.find(": ") + 2) + ".", "", pawns);
                    found.back().here = capital(found.back().here);
                    break;
                }
                case PositionFact::KING: {
                    if (f.weight < 30) break;  // that it hasn't castled yet, or that pieces look its way, is nothing special
                    const Square k = b.king_square(owner);
                    std::string text = f.text;
                    if (const std::size_t colon = text.find(": "); colon != std::string::npos) text = text.substr(colon + 2);
                    add(BoardLabel::EXPOSED_KING, k, f.good, f.weight, capital(text) + ".", "", f.squares);
                    break;
                }
                default: break;
            }
        }
    }

    // Squares in the camp of `c` where a piece of the other side could stand.
    // (Those that only seem to be guarded need a try: board_study.h.)
    void squares() {
        for (Color c : {WHITE, BLACK}) {
            const Color them = opposite(c);
            for (Bitboard t = holes(b, c) & ~b.occupied(); t;) {
                const Square s = pop_lsb(t);
                const Bitboard visitors = b.attackers_to(s) & (b.pieces(them, KNIGHT) | b.pieces(them, BISHOP));
                const bool held = (pawn_attacks(c, s) & b.pieces(them, PAWN)) != 0;
                if (!visitors && !held) continue;
                add(BoardLabel::WEAK_SQUARE, s, them, 10 + (visitors ? 6 : 0) + (held ? 6 : 0), "No pawn of " + name_of(c) + "'s can guard it any more" + (held ? ", and a pawn of " + name_of(them) + "'s protects a piece there." : "."), "", visitors);
            }
        }
    }
};

}  // namespace

// (Not those that could simply take the attacker.)
std::vector<Pin> pins_on(const Board& b, Color c) {
    std::vector<Pin> all;
    for (Bitboard from = b.pieces(opposite(c)) & (b.pieces(BISHOP) | b.pieces(ROOK) | b.pieces(QUEEN)); from;) {
        const Square by = pop_lsb(from);
        for (Bitboard targets = b.pieces(c) & ~b.pieces(PAWN) & ~b.pieces(KNIGHT) & ~b.pieces(BISHOP); targets;) {
            const Square behind = pop_lsb(targets);
            const Bitboard between = between_bb(by, behind) & b.occupied();
            if (std::popcount(between) != 1 || !(between & b.pieces(c))) continue;
            const Square piece = lsb(between);
            if (!(piece_attacks(b.piece_on(by), by, b.occupied() & ~between) & square_bb(behind))) continue;
            if (attacks_from(b, piece) & square_bb(by)) continue;
            if (type_of(b.piece_on(behind)) != KING) {
                // It's no pin if it could go away without losing anything, or
                // if the piece itself is worth as much.
                if (value_of(b, piece) >= value_of(b, behind)) continue;
                if (value_of(b, behind) <= value_of(b, by) && (b.attackers_to(behind, b.occupied() & ~between) & b.pieces(c) & ~between)) continue;
            }
            all.push_back({piece, behind, by});
        }
    }
    return all;
}

const char* label_name(BoardLabel::Kind k) {
    constexpr const char* NAMES[] = {"Hanging", "Poisoned", "Badly guarded", "Misplaced", "Target", "Pinned", "Overworked", "Trapped", "Loose", "Stuck", "Strong", "Weak pawn", "Passed pawn", "Exposed king", "Weak square"};
    return NAMES[int(k)];
}

const char* label_meaning(BoardLabel::Kind k) {
    switch (k) {
        case BoardLabel::HANGING: return "It can be taken right now, and whoever does that gains something.";
        case BoardLabel::POISONED: return "It looks as if it could simply be taken. But whoever takes it loses more than they win.";
        case BoardLabel::BADLY_GUARDED: return "There are enough protectors if you count them. It can be won all the same, because they can't do their job.";
        case BoardLabel::MISPLACED: return "A piece on a bad square: somewhere else it would do much more. Bringing it there is often a plan of its own.";
        case BoardLabel::TARGET: return "At least as many attackers as protectors. It holds for now, but there's nothing to spare: add an attacker, chase away a protector, or use a tactic.";
        case BoardLabel::PINNED: return "A piece that can't move, or only at a price, because something more valuable stands behind it. It can be attacked again and again, and it protects less than it seems to.";
        case BoardLabel::OVERWORKED: return "One piece with two jobs. Take or attack at one place, and it's missing at the other.";
        case BoardLabel::TRAPPED: return "A piece without a safe square. Attack it, and it's lost.";
        case BoardLabel::LOOSE: return "A piece that nothing protects. That does no harm until it's attacked: loose pieces are what forks and other double attacks live on.";
        case BoardLabel::STUCK: return "A piece that can hardly move. While it's out of play, the other side has more pieces where it counts.";
        case BoardLabel::STRONG: return "A piece on a very good square. The other side would like to trade it or chase it away.";
        case BoardLabel::WEAK_PAWN: return "A pawn that no other pawn can protect. Pieces have to guard it, and can't do anything else meanwhile.";
        case BoardLabel::PASSED_PAWN: return "A pawn that no enemy pawn can stop on its way to becoming a queen. The fewer pieces are left, the stronger it is.";
        case BoardLabel::EXPOSED_KING: return "A king with little protection. Checks and threats against it win time for everything else.";
        case BoardLabel::WEAK_SQUARE: return "A square that can't be guarded by a pawn. A piece that settles there, best a knight, is hard to drive away.";
        default: return "";
    }
}

int count_attackers(const Board& b, Square s, Color c) { return std::popcount(all_attackers(b, s, c)); }

std::string count_text(const Board& b, Square s) {
    const Color owner = color_of(b.piece_on(s));
    const Bitboard attackers = all_attackers(b, s, opposite(owner));
    const int d = count_attackers(b, s, owner), a = std::popcount(attackers);
    if (!d) return "Nothing protects it, and the " + piece_on_text(b, lsb(attackers & b.attackers_to(s))) + " attacks it.";
    int cheapest = 20000;
    Square by = lsb(attackers);
    for (Bitboard x = attackers & b.attackers_to(s); x;) { const Square at = pop_lsb(x); if (value_of(b, at) < cheapest) { cheapest = value_of(b, at); by = at; } }
    if (cheapest < value_of(b, s)) return "It's protected, but the " + piece_on_text(b, by) + " attacks it, and that is worth less.";
    return "It's attacked " + times(a) + ", and protected only " + times(d) + ".";
}

std::string paper_guard(const Board& b, Square s, Bitboard* squares) {
    const Color owner = color_of(b.piece_on(s)), them = opposite(owner);
    const Bitboard guards = b.attackers_to(s) & b.pieces(owner);
    for (const Pin& p : pins_on(b, owner)) {
        if (!(guards & square_bb(p.piece)) || (line_bb(p.by, p.behind) & square_bb(s))) continue;
        if (exchange(b, s, them) >= A_PAWN || exchange(b, s, them, square_bb(p.piece)) < A_PAWN) continue;
        if (squares) *squares |= square_bb(p.piece) | square_bb(p.by) | square_bb(p.behind);
        return "The " + piece_on_text(b, p.piece) + " seems to protect it, but it's pinned to the " + piece_on_text(b, p.behind) + " by the " + piece_on_text(b, p.by) + ".";
    }
    return "";
}

std::vector<BoardLabel> board_labels(const Board& b) {
    Finder f{b, {}};
    f.pins();
    f.counts();
    f.trapped();
    f.position();
    f.squares();
    // One pin or fact of a kind per square is enough.
    std::stable_sort(f.found.begin(), f.found.end(), [](const BoardLabel& x, const BoardLabel& y) { return x.weight > y.weight; });
    for (std::size_t i = 0; i < f.found.size(); ++i)
        for (std::size_t k = f.found.size(); --k > i;) if (f.found[k].square == f.found[i].square && f.found[k].kind == f.found[i].kind) f.found.erase(f.found.begin() + k);
    return f.found;
}
