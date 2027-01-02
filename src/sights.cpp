#include "sights.h"
#include "back_rank.h"

#include <algorithm>
#include <bit>
#include <iterator>

#include "bitboard.h"
#include "board_labels.h"
#include "king_danger.h"
#include "king_view.h"
#include "line_words.h"
#include "move_facts.h"
#include "movegen.h"
#include "plan_why.h"
#include "squares.h"
#include "words.h"

namespace {

int count_of(Bitboard b) { return std::popcount(b); }
Bitboard ranks_from(Color c, int first, int last) {
    Bitboard all = 0;
    for (int r = first; r <= last; ++r) all |= 0xFFULL << (8 * (c == WHITE ? r : 7 - r));
    return all;
}
Bitboard men_of(const Board& b, Color c) { return b.pieces(c) & ~b.pieces(PAWN) & ~b.pieces(KING); }
Bitboard heavy_of(const Board& b, Color c) { return b.pieces(c, ROOK) | b.pieces(c, QUEEN); }
Bitboard reach(const Board& b, Square s) { return piece_attacks(b.piece_on(s), s, b.occupied()); }
Bitboard files(int first, int last) { Bitboard all = 0; for (int f = first; f <= last; ++f) all |= file_bb(f); return all; }

struct Looking {
    const Board& b;
    Color you;
    std::vector<Sight> all;

    std::string whose(Color c) const { return c == you ? "your" : name_of(c) + "'s"; }
    std::string who(Color c) const { return c == you ? "you" : name_of(c); }
    Sight& add(Sight::Kind kind, Color good, std::string name, std::string detail, Bitboard about, Bitboard squares) {
        Sight s{kind, good};
        s.name = std::move(name), s.detail = std::move(detail), s.about = about, s.squares = about | squares;
        all.push_back(std::move(s));
        return all.back();
    }
    std::string number(int n) const { return number_text(n); }

    void lines() {
        for (int f = 0; f < 8; ++f) {
            const Bitboard file = file_bb(f);
            if (!(file & b.pieces(PAWN))) {
                const Bitboard mine = file & heavy_of(b, you), theirs = file & heavy_of(b, opposite(you));
                const std::string they = name_of(opposite(you));
                if (!heavy_of(b, you) && !heavy_of(b, opposite(you))) continue;
                std::string detail;
                if (mine && theirs) detail = "both sides have a piece on it";
                else if (mine) detail = "only " + yours(whats_on(b, mine)) + (count_of(mine) > 1 ? " are" : " is") + " on it";
                else if (theirs) detail = "only " + they + "'s " + whats_on(b, theirs).substr(4) + (count_of(theirs) > 1 ? " are" : " is") + " on it";
                else detail = "no rook is on it yet";
                add(Sight::OPEN_FILE, mine ? you : theirs ? opposite(you) : b.side_to_move(), "Open " + file_text(f), detail, file, 0).weight = bool(mine) != bool(theirs) ? 0.9 : 0;
                continue;
            }
            for (const Color c : {WHITE, BLACK}) {
                const Color them = opposite(c);
                const Bitboard pawns = file & b.pieces(them, PAWN);
                if ((file & b.pieces(c, PAWN)) || !pawns || !heavy_of(b, c)) continue;
                const Square at = c == WHITE ? lsb(pawns) : Square(63 - std::countl_zero(pawns));
                if (b.attackers_to(at) & b.pieces(them, PAWN)) continue;  // well protected: nothing to aim at
                add(Sight::HALF_FILE, c, "Half-open " + file_text(f), whose(c) + " rooks can aim at " + square_to_string(at) + " there", square_bb(at), file);
            }
        }
    }

    // What the signs on the pieces say, too (board_labels.h).
    void signs() {
        for (const BoardLabel& l : board_labels(b)) {
            const Square s = l.square;
            const Color owner = opposite(l.good), them = l.good;
            const std::string there = square_to_string(s);
            const bool empty = b.piece_on(s) == NO_PIECE;
            const std::string piece = empty ? "" : piece_on_text(b, s);
            const bool pawn = !empty && type_of(b.piece_on(s)) == PAWN;
            const Bitboard guards = b.attackers_to(s) & b.pieces(owner), hits = b.attackers_to(s) & b.pieces(them);
            switch (l.kind) {
                case BoardLabel::PASSED_PAWN:
                    add(Sight::PASSED_PAWN, l.good, "Passed pawn on " + there, "no pawn can stop it", square_bb(s), 0);
                    break;
                case BoardLabel::WEAK_SQUARE:
                    add(Sight::WEAK_SQUARE, them, "Weak square " + there, "no pawn of " + (owner == you ? std::string("yours") : name_of(owner) + "'s") + " can guard it", square_bb(s), l.squares).weight = file_of(s) == 0 || file_of(s) == 7 ? -0.6 : 0;
                    break;
                case BoardLabel::PINNED: {
                    if (pawn) break;
                    std::string to = "the king";
                    for (const Pin& p : pins_on(b, owner)) if (p.piece == s && type_of(b.piece_on(p.behind)) != KING) to = "the " + piece_on_text(b, p.behind);
                    add(Sight::PINNED, them, "Pinned " + piece, "it stands in front of " + to, square_bb(s), l.squares);
                    break;
                }
                case BoardLabel::LOOSE:
                    if (!pawn && relative_rank(owner, s) > 0) add(Sight::LOOSE, them, "Loose " + piece, "nothing protects it", square_bb(s), 0);
                    break;
                case BoardLabel::TARGET:
                    // (Everybody sees that the king looks after the pawns next to him.)
                    if (pawn && (guards & b.pieces(KING))) break;
                    add(Sight::TARGET, them, "Target " + piece, "attacked " + times(count_attackers(b, s, them)) + ", protected " + times(count_attackers(b, s, owner)), square_bb(s), hits | guards);
                    break;
                case BoardLabel::OVERWORKED:
                    add(Sight::OVERWORKED, them, "Overworked " + piece, "it has to protect two things", square_bb(s), l.squares);
                    break;
                case BoardLabel::TENSION:
                    if (l.good == b.side_to_move()) add(Sight::TENSION, l.good, "Pawns on " + squares_text(l.squares) + " meet", "either side can take", l.squares, 0);
                    break;
                case BoardLabel::CRAMPING: {
                    const Bitboard taken = pawn_attacks(l.good, s) & ~b.pieces(l.good, PAWN);
                    if (taken) add(Sight::CRAMPING, l.good, "Advanced pawn on " + there, "it takes " + squares_text(taken) + " from " + whose(opposite(l.good)) + " pieces", square_bb(s), taken);
                    break;
                }
                case BoardLabel::AT_KING:
                    if (const auto k = king_clamp(b, s)) add(Sight::CRAMPING, l.good, "Pawn on " + there + " next to " + whose(opposite(l.good)) + " king", "it takes " + square_to_string(k->takes) + " from the king" + (k->mate ? ": a queen there would be mate" : ""), square_bb(s), square_bb(k->takes) | k->guards).weight = 0.6;
                    break;
                case BoardLabel::PAWN_BREAK:
                    if (!l.moves.empty()) add(Sight::PAWN_BREAK, l.good, "Pawn break " + square_to_string(l.moves[0].from()) + "-" + square_to_string(l.moves[0].to()), "it would attack " + squares_text(l.squares & b.pieces(opposite(l.good), PAWN)), square_bb(l.moves[0].from()) | square_bb(l.moves[0].to()), l.squares).moves = l.moves;
                    break;
                case BoardLabel::BACK_RANK:
                    if (const auto r = back_rank(b, owner)) add(Sight::BACK_RANK, them, capital(whose(owner)) + " back rank", "the king can't step off it: " + wall_text(b, *r), square_bb(s), r->wall);
                    break;
                case BoardLabel::UNSTABLE:
                    if (!l.moves.empty()) add(Sight::CHASED, l.good, "Unsteady " + piece, square_to_string(l.moves[0].from()) + "-" + square_to_string(l.moves[0].to()) + " would chase it", square_bb(s), l.squares).moves = l.moves;
                    break;
                default: break;
            }
        }
    }
    // No pawn can protect it: none next to it is level with it or behind it, and
    // it can't get to the others, because something stands right in front of it or
    // a pawn covers that square.
    void weak() {
        for (const Color c : {WHITE, BLACK}) {
            const Color them = opposite(c);
            const Bitboard own = b.pieces(c, PAWN), covered = pawn_attacks_of(b, them);
            for (Bitboard p = own; p;) {
                const Square s = pop_lsb(p);
                const Bitboard level = 0xFFULL << (8 * rank_of(s)), next = c == WHITE ? square_bb(s) << 8 : square_bb(s) >> 8;
                const Bitboard near = own & neighbour_files(s);
                if (near & (level | (~ahead_of(c, s) & ~level))) continue;
                const bool fixed = next & (covered | b.pieces(them, PAWN));
                if (is_passed(b, c, s) || (near && !fixed)) continue;
                const bool reached = !(file_bb(file_of(s)) & ahead_of(c, s) & b.pieces(PAWN)) || (b.attackers_to(s) & b.pieces(them));
                const Bitboard guards = b.attackers_to(s) & b.pieces(c);
                const std::string by = !guards ? "nothing protects it" : count_of(guards) == 1 ? "only the " + piece_on_text(b, lsb(guards)) + " protects it" : "only pieces can protect it";
                add(Sight::WEAK_PAWN, them, "Weak pawn on " + square_to_string(s), (next & b.pieces(them, PAWN) ? "it can't move, and " : "") + by, square_bb(s), 0).weight = reached ? 0.5 : next & b.pieces(them, PAWN) ? 0.4 : -0.3;
            }
        }
    }
    static std::string times(int n) { return n == 1 ? "once" : n == 2 ? "twice" : number_text(n) + " times"; }

    void pieces() {
        const Bitboard edge = file_bb(0) | file_bb(7);
        for (const Color c : {WHITE, BLACK}) {
            const Color them = opposite(c);
            const Bitboard home = ranks_from(c, 0, 0);
            const Bitboard asleep_ = (b.pieces(c, KNIGHT) | b.pieces(c, BISHOP)) & home;
            if (count_of(asleep_) >= 2 && b.game_phase() >= 16) add(Sight::AT_HOME, them, c == you ? capital(yours(whats_on(b, asleep_))) : name_of(c) + "'s" + yours(whats_on(b, asleep_)).substr(4), "not" + not_developed(b, asleep_).substr(7), asleep_, 0);
            const Bitboard covered = pawn_attacks_of(b, them);
            for (Bitboard p = b.pieces(c, KNIGHT) | b.pieces(c, BISHOP) | b.pieces(c, ROOK); p;) {
                const Square s = pop_lsb(p);
                const PieceType t = type_of(b.piece_on(s));
                const int ways = count_of(reach(b, s) & ~b.pieces(c) & ~covered);
                if (t == KNIGHT && (square_bb(s) & edge) && !(square_bb(s) & home)) { add(Sight::RIM_KNIGHT, them, "Knight on the edge on " + square_to_string(s), ways ? number(ways) + (ways == 1 ? " safe square" : " safe squares") + " to go to" : "no safe square to go to", square_bb(s), 0); continue; }
                if ((square_bb(s) & home) || ways > 1) continue;  // (at home that's nothing special)
                add(Sight::STUCK, them, "Stuck " + piece_on_text(b, s), ways ? "one safe square to go to" : "no safe square to go to", square_bb(s), 0);
            }
            // A fianchettoed or homely bishop behind its own pawns: it matters all the same.
        }
    }

    void kings() {
        if (b.game_phase() < 10) return;
        for (const Color c : {WHITE, BLACK}) {
            const Color them = opposite(c);
            const Square k = b.king_square(c);
            const Bitboard ring = king_attacks(k) | square_bb(k);
            Bitboard attack = 0, guard = 0;
            for (Bitboard p = men_of(b, them); p;) { const Square s = pop_lsb(p); if (reach(b, s) & ring) attack |= square_bb(s); }
            for (Bitboard p = men_of(b, c); p;) { const Square s = pop_lsb(p); if (reach(b, s) & ring & ~square_bb(k)) guard |= square_bb(s); }
            const std::string king = capital(whose(c)) + " king on " + square_to_string(k);
            const Bitboard cover = files(std::max(0, file_of(k) - 1), std::min(7, file_of(k) + 1)) & ahead_of(c, k) & b.pieces(c, PAWN) & ranks_from(c, 0, 2);
            // (Without their queen a king has little to fear in the open.)
            if (!b.pieces(them, QUEEN)) continue;
            const bool middle = relative_rank(c, k) == 0 && file_of(k) >= 3 && file_of(k) <= 4;
            if (middle && count_of(b.pieces(PAWN)) < 16) add(Sight::KING_MIDDLE, them, king, "still in the middle", square_bb(k), 0);
            else if (count_of(cover) <= 1 && king_danger(b, c).sum > king_danger(b, them).sum) add(Sight::KING_OPEN, them, king, cover ? "only one pawn in front of it" : "no pawn in front of it", square_bb(k), cover);
            if (count_of(attack) >= 2 && count_of(attack) > count_of(guard)) add(Sight::KING_ALONE, them, number_cap(count_of(attack)) + " pieces aim at " + whose(c) + " king", guard ? number(count_of(guard)) + (count_of(guard) > 1 ? " defend it" : " defends it") : "none defends it", square_bb(k), attack | guard);
        }
    }
    static std::string number_cap(int n) { return capital(number_text(n)); }

    void sides() {
        if (b.game_phase() < 10) return;
        const struct { const char* name; Bitboard files; } wings[] = {{"queenside", files(0, 2)}, {"kingside", files(5, 7)}};
        for (const auto& w : wings)
            for (const Color c : {WHITE, BLACK}) {
                const Color them = opposite(c);
                const Bitboard camp = w.files & ranks_from(them, 0, 3);
                Bitboard in = 0, out = 0;
                for (Bitboard p = men_of(b, c); p;) { const Square s = pop_lsb(p); if (count_of(reach(b, s) & camp) >= 1 || (square_bb(s) & camp)) in |= square_bb(s); }
                for (Bitboard p = men_of(b, them); p;) { const Square s = pop_lsb(p); if ((square_bb(s) & camp) || count_of(reach(b, s) & camp) >= 2) out |= square_bb(s); }
                if (count_of(in) >= 3 && count_of(in) >= count_of(out) + 2)
                    add(Sight::WING, c, "The " + std::string(w.name) + " is " + (c == you ? "yours" : name_of(c) + "'s"), number(count_of(in)) + " pieces look there, " + (out ? number(count_of(out)) + (count_of(out) > 1 ? " defend" : " defends") : std::string("none defends")), camp, in | out);
            }
        const struct { const char* name; Bitboard files; } halves[] = {{"queenside", files(0, 3)}, {"kingside", files(4, 7)}};
        for (const auto& w : halves)
            for (const Color c : {WHITE, BLACK}) {
                const Bitboard mine = w.files & b.pieces(c, PAWN), theirs = w.files & b.pieces(opposite(c), PAWN);
                if (count_of(mine) >= 2 && count_of(mine) > count_of(theirs) && count_of(b.pieces(PAWN)) <= 13) add(Sight::MAJORITY, c, "More pawns on the " + std::string(w.name) + (c == you ? "" : " for " + name_of(c)), number(count_of(mine)) + " against " + (theirs ? number(count_of(theirs)) : std::string("none")), mine, theirs);
            }
        const Bitboard white = b.pieces(WHITE, PAWN), black = b.pieces(BLACK, PAWN), locked = (white << 8) & black & files(2, 5);
        if (count_of(locked) >= 2 && (locked & files(3, 4))) add(Sight::LOCKED, b.side_to_move(), "Locked center", "the pawns on " + squares_text((locked >> 8) | locked) + " block each other", locked | (locked >> 8), 0);
    }
};

// How much each kind matters by itself: how many times as often as by chance
// Stockfish does something about it, now and within four moves (the middle of
// both), if it helps the side to move, and if it helps the other side. From
// 21,151 positions of data/pattern_positions.txt, games before 7000
// (tools/sights_check.cpp). (Two that are common, but seldom news, count less:
// that nothing protects a piece, and a half-open file for the other side.)
constexpr double WEIGHT[][2] = {
    {1.2, 1.2}, {1.3, 0.8}, {1.15, 0.9}, {2.1, 1.2}, {1.35, 0.8}, {1.65, 1.1}, {2.3, 1.9}, {1.45, 1.9}, {1.75, 1.1}, {0.9, 0.8}, {1.2, 1.35},
    {0.9, 0.8}, {1.1, 1.1}, {1.3, 1.2}, {0.9, 1.6}, {1.1, 1.0}, {1.2, 0.8}, {2.4, 1.6}, {1.95, 1.95}, {1.6, 1.0}, {1.4, 1.4}, {2.0, 0.9}, {1.3, 1.3},
};
static_assert(std::size(WEIGHT) == Sight::COUNT);

}  // namespace

const char* sight_name(Sight::Kind k) {
    constexpr const char* NAMES[] = {"open file", "half-open file", "weak pawn", "passed pawn", "weak square", "stuck", "at home", "rim knight", "pinned", "loose", "target", "overworked", "king open", "king alone", "king middle", "wing", "majority", "pawn break", "tension", "cramping", "locked", "chased", "back rank"};
    static_assert(std::size(NAMES) == Sight::COUNT);
    return NAMES[int(k)];
}

std::vector<Sight> sights_of(const Board& b, Color you) {
    Looking look{b, you, {}};
    look.lines(), look.weak(), look.signs(), look.pieces(), look.kings(), look.sides();
    for (Sight& s : look.all) s.weight += WEIGHT[int(s.kind)][s.good != b.side_to_move()];
    std::stable_sort(look.all.begin(), look.all.end(), [](const Sight& x, const Sight& y) { return x.weight > y.weight; });
    return std::move(look.all);
}

bool uses(const Board& at, Move m, const Sight& s) {
    const Color us = at.side_to_move(), them = opposite(us);
    const Square from = m.from(), to = m.to();
    const Bitboard there = square_bb(to), left = square_bb(from);
    const PieceType mover = type_of(at.piece_on(from));
    const bool ours = s.good == us;
    const Board after = played(at, {m});
    const auto more_on = [&](Bitboard squares) { for (Bitboard p = squares; p;) { const Square x = pop_lsb(p); if (count_attackers(after, x, us) > count_attackers(at, x, us)) return true; } return false; };
    switch (s.kind) {
        case Sight::OPEN_FILE: return (mover == ROOK || mover == QUEEN) && (there & s.about) && (!(left & s.about) || relative_rank(us, to) >= 4);
        case Sight::HALF_FILE: return ours && (((mover == ROOK || mover == QUEEN) && file_of(to) == file_of(lsb(s.about)) && !(left & s.squares)) || (there & s.about));
        case Sight::WEAK_PAWN: case Sight::TARGET: case Sight::LOOSE: case Sight::PINNED: case Sight::OVERWORKED:
            if (ours) return (there & s.about) || more_on(s.about);
            return (left & s.about) || more_on(s.about);
        case Sight::PASSED_PAWN: {
            if (ours) return (left & s.about) != 0;
            const Bitboard next = them == WHITE ? s.about << 8 : s.about >> 8;
            return (there & (next | s.about)) || more_on(s.about);
        }
        case Sight::WEAK_SQUARE: return ours && mover != PAWN && (there & s.about);
        case Sight::STUCK: case Sight::RIM_KNIGHT:
            if (ours) return (there & s.about) || more_on(s.about);
            return (left & s.about) || count_of(reach(after, lsb(s.about)) & ~after.pieces(us)) >= count_of(reach(at, lsb(s.about)) & ~at.pieces(us)) + 2;
        case Sight::AT_HOME:
            if (ours) return mover == PAWN && !(there & at.pieces(them)) && (pawn_attacks(us, to) & at.pieces(them, PAWN));  // opens the position
            return (left & s.about) != 0;
        case Sight::KING_OPEN: case Sight::KING_ALONE: case Sight::KING_MIDDLE: {
            const Square k = at.king_square(ours ? them : us);
            const Bitboard ring = king_attacks(k) | square_bb(k);
            if (ours) return after.in_check() || (mover != PAWN && mover != KING && (reach(after, to) & ring & ~(reach(at, from) & ring))) || (there & ring);
            return from == k || (mover != PAWN && (reach(after, to) & ring) && !(reach(at, from) & ring)) || (m.is_capture() && (there & s.squares));
        }
        case Sight::WING: return ours && ((there & s.about) || (mover != KING && count_of(reach(after, to) & s.about) > count_of(reach(at, from) & s.about)));
        case Sight::MAJORITY: return ours && mover == PAWN && (left & s.about);
        case Sight::PAWN_BREAK:
            if (ours) return !s.moves.empty() && m == s.moves[0];
            return !s.moves.empty() && (there & square_bb(s.moves[0].to()));
        case Sight::TENSION: return (left | there) & s.about;
        case Sight::CRAMPING: return ours ? (left & s.about) || (mover != PAWN && (there & s.squares)) : bool(there & s.about) || more_on(s.about);
        case Sight::LOCKED: return mover == PAWN && (!(files(3, 4) & there) || (pawn_attacks(us, to) & s.about & at.pieces(them)));
        case Sight::BACK_RANK: {
            const Color c = ours ? them : us;
            const Bitboard rank = c == WHITE ? RANK_1_BB : RANK_8_BB;
            if (!ours) return !back_rank(after, us);
            return (mover == ROOK || mover == QUEEN) && (reach(after, to) & rank) && (after.in_check() || !(reach(at, from) & rank));
        }
        case Sight::CHASED: return ours ? !s.moves.empty() && m == s.moves[0] : (left & s.about) != 0;
        default: return false;
    }
}

void link_sights(const Board& start, const std::vector<Move>& line, std::vector<Sight>& all, int moves) {
    const Color us = start.side_to_move();
    Board at = start;
    for (std::size_t i = 0; i < line.size() && int(i) < 2 * moves; ++i) {
        for (Sight& s : all) {
            // (Once the piece it's about has gone, it's another board.)
            if (s.when >= 0 || at.side_to_move() != us) continue;
            const Bitboard pieces = s.about & start.occupied();
            const bool same = s.kind == Sight::OPEN_FILE || s.kind == Sight::WING || s.kind == Sight::WEAK_SQUARE || std::popcount(pieces) != 1 || at.piece_on(lsb(pieces)) == start.piece_on(lsb(pieces));
            if (same && uses(at, line[i], s)) s.when = int(i / 2), s.used = line[i];
        }
        at.make_move(line[i]);
    }
    std::stable_sort(all.begin(), all.end(), [](const Sight& x, const Sight& y) { return (x.when >= 0) > (y.when >= 0); });
}
