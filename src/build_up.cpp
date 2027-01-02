#include "build_up.h"

#include <algorithm>
#include <bit>

#include "bitboard.h"
#include "board_labels.h"
#include "line_words.h"
#include "move_facts.h"
#include "movegen.h"
#include "notation.h"
#include "plan_why.h"
#include "squares.h"
#include "words.h"

namespace {

constexpr int A_PAWN = 80;

int count_of(Bitboard b) { return std::popcount(b); }
std::string bold(const Board& b, Move m) { return "**" + move_text(b, m) + "**"; }

std::vector<Move> first(const std::vector<Move>& line, std::size_t n) { return {line.begin(), line.begin() + std::ptrdiff_t(std::min(n, line.size()))}; }
Board before(const Board& b, const std::vector<Move>& line, std::size_t i) { return played(b, first(line, i)); }
std::string name(const Board& b, const std::vector<Move>& line, std::size_t i) { return bold(before(b, line, i), line[i]); }
std::string piece_at(const Board& b, Square s) { return word_of(type_of(b.piece_on(s))); }
std::string times(int n) { return n == 1 ? "once" : n == 2 ? "twice" : number_text(n) + " times"; }

// "A does this, B does that, and C does that."
std::string told(const std::vector<std::string>& parts) {
    std::string s;
    for (std::size_t i = 0; i < parts.size(); ++i) s += (i == 0 ? "" : i + 1 < parts.size() ? ", " : parts.size() > 2 ? ", and " : ", and ") + parts[i];
    return s.empty() ? s : s + ".";
}
// The one that would take first: the least valuable.
Square least(const Board& b, Bitboard pieces) {
    Square best = NO_SQUARE;
    while (pieces) if (const Square s = pop_lsb(pieces); best == NO_SQUARE || type_of(b.piece_on(s)) < type_of(b.piece_on(best))) best = s;
    return best;
}

}  // namespace

BuildUp build_up(const Board& start, const std::vector<Move>& line, std::size_t goal) {
    BuildUp out;
    if (goal < 2 || goal >= line.size() || goal % 2) return out;
    const Color us = start.side_to_move(), them = opposite(us);
    const Board at_goal = before(start, line, goal), done = before(start, line, goal + 1);
    const Square to = line[goal].to(), from = line[goal].from();
    const std::string me = piece_at(at_goal, from), where = square_to_string(to);
    if (line[goal].flag() == KING_CASTLE || line[goal].flag() == QUEEN_CASTLE || line[goal].is_promotion()) return out;

    // Where does the piece come from?
    Square origin = from;
    std::vector<std::size_t> route;
    bool castled = false;
    for (std::size_t i = goal; i >= 2; i -= 2) {
        const Move m = line[i - 2];
        if (m.to() == origin) route.push_back(i - 2), origin = m.from();
        else if ((m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE) && start.piece_on(origin) == NO_PIECE && me == "rook") { castled = true; break; }
    }

    // ---- Why not at once? ----
    std::size_t told_there = goal;  // a move that `wait` has explained already
    if (!castled && !start.in_check() && start.piece_on(origin) != NO_PIECE && color_of(start.piece_on(origin)) == us) {
        MoveList legal;
        generate_legal_moves(start, legal);
        Move now;
        for (const Move m : legal) if (m.from() == origin && m.to() == to && !m.is_promotion()) now = m;
        if (!now.is_null()) {
            const Board then = played(start, {now});
            const Bitboard takers = then.attackers_to(to) & then.pieces(them);
            if (exchange(then, to, them) >= A_PAWN && exchange(done, to, them) < A_PAWN && takers) {
                const Square taker = least(then, takers);
                // What becomes of it?
                std::size_t gone = goal;
                for (std::size_t i = 0; i < goal && gone == goal; ++i) if (line[i].to() == taker || line[i].from() == taker) gone = i;
                const std::string who = piece_on_text(start, taker);
                out.waitSquares = square_bb(taker) | square_bb(to);
                out.wait = "Now " + std::string("the ") + who + " covers " + where + ": after " + bold(start, now) + " it could take the " + me + ".";
                if (gone < goal && line[gone].to() == taker && gone % 2 == 0) out.wait += " " + name(start, line, gone) + " takes that " + piece_at(start, taker) + " first.", told_there = gone;
                else if (gone < goal && line[gone].from() == taker && !(done.attackers_to(to) & done.pieces(them) & square_bb(line[gone].to()))) out.wait += " Once it has moved away, as after " + name(start, line, gone) + ", " + where + " is free.", told_there = gone;
                else {
                    // It's still there: then it's about what protects ours.
                    for (std::size_t i = 0; i < goal; i += 2) {
                        const Board was = before(start, line, i), is = before(start, line, i + 1);
                        if (line[i].to() == from || !(is.attackers_to(to) & is.pieces(us) & ~was.attackers_to(to))) continue;
                        out.wait += " " + name(start, line, i) + " has to cover that square first.";
                        told_there = i;
                        break;
                    }
                    if (told_there == goal) out.wait.clear();
                }
            }
        } else if (route.empty()) {
            // Something is in the way.
            const bool pawn = me == "pawn", takes = file_of(from) != file_of(to);
            Bitboard way = between_bb(from, to) & start.occupied();
            if ((start.pieces(us) & square_bb(to)) || (pawn && !takes)) way |= square_bb(to) & start.occupied();
            if (count_of(way) == 1) {
                const Square s = lsb(way);
                std::size_t gone = goal;
                for (std::size_t i = 0; i < goal && gone == goal; ++i) if (line[i].from() == s || line[i].to() == s) gone = i;
                if (gone < goal) {
                    const bool own = color_of(start.piece_on(s)) == us;
                    out.waitSquares = way | square_bb(from) | square_bb(to);
                    out.wait = "Now " + std::string(own ? "your own " : "the ") + piece_on_text(start, s) + " is in the way of the " + me + ".";
                    if (gone % 2 == 0) out.wait += " " + name(start, line, gone) + (own ? " clears it." : " takes it first.");
                    else out.wait += " It works once that has gone, as after " + name(start, line, gone) + ".";
                    told_there = gone;
                }
            }
        }
    }

    // ---- What the moves before it do for it ----
    // (What only came there on the way isn't told: that a knight goes to d4 first
    // and then gets out of the way again is no preparation.)
    const auto was_there = [&](const Board& was, Square s) { return start.piece_on(s) != NO_PIECE && start.piece_on(s) == was.piece_on(s); };
    std::vector<std::string> parts;
    bool supports = false;
    bool more = false;  // more than that the piece goes there step by step
    for (std::size_t i = 0; i < goal && parts.size() < 3; i += 2) {
        if (i == told_there) continue;
        const Board was = before(start, line, i), is = before(start, line, i + 1);
        const Move m = line[i];
        const Bitboard guards = was.attackers_to(to) & was.pieces(them);
        std::string does;
        supports = false;
        if (std::find(route.begin(), route.end(), i) != route.end()) does = "brings the " + me + " to " + square_to_string(m.to());
        else if ((guards & square_bb(m.to())) && was_there(was, m.to())) does = "takes the " + piece_at(was, m.to()) + " that covers " + where;
        else if (m.from() == to && was_there(was, to)) does = "makes room on " + where;
        else if (between_bb(from, to) & square_bb(m.from()) & ~is.occupied() && was_there(was, m.from())) does = "gets out of the way of the " + me;
        else {
            // It chases what covers the square, and that goes.
            const Bitboard hit = piece_attacks(is.piece_on(m.to()), m.to(), is.occupied()) & guards;
            if (i + 1 < goal && !line[i + 1].is_capture() && (hit & square_bb(line[i + 1].from()))) {
                const Board next = before(start, line, i + 2);
                if (!(next.attackers_to(to) & square_bb(line[i + 1].to()))) does = "chases away the " + piece_on_text(was, line[i + 1].from()) + ", which covers " + where;
            }
            const Bitboard fresh = is.attackers_to(to) & is.pieces(us) & ~was.attackers_to(to) & ~square_bb(from);
            // (Only if there's something to be afraid of there.)
            if (does.empty() && fresh && (done.attackers_to(to) & done.pieces(them)) && !(was.attackers_to(to) & square_bb(m.from()))) does = "covers " + where, supports = true;
        }
        if (does.empty()) continue;
        more |= std::find(route.begin(), route.end(), i) == route.end();
        parts.push_back(name(start, line, i) + " " + does);
        out.moves.push_back(m), out.squares |= square_bb(m.to());
    }
    // (Said once, it's clear what that is good for.)
    if (parts.size() == 1 && supports && exchange(done, to, them) < A_PAWN) parts[0] += ", so the " + me + " is safe there";
    if (!more) out.moves.clear(), out.squares = 0;
    else out.steps = told(parts), out.squares |= square_bb(to);
    return out;
}

BuildUp pressure_on(const Board& start, const std::vector<Move>& line, Square target) {
    BuildUp out;
    const Color us = start.side_to_move(), them = opposite(us);
    const std::string pawn = "the pawn on " + square_to_string(target);
    std::vector<std::string> parts;
    std::size_t last = 0;
    bool won = false;
    Bitboard chased = 0;  // pieces that only stand where they are because they had to go somewhere
    for (std::size_t i = 0; i < line.size() && i <= 10 && parts.size() < 3 && !won; i += 2) {
        const Board was = before(start, line, i), is = before(start, line, i + 1);
        if (only_saves(start, line, i)) chased |= square_bb(line[i].to());
        else if (chased & square_bb(line[i].from())) chased &= ~square_bb(line[i].from());
        if (!(was.pieces(them, PAWN) & square_bb(target))) break;
        const Move m = line[i];
        const Bitboard old = was.attackers_to(target) & was.pieces(us), now = is.attackers_to(target) & is.pieces(us);
        std::string does;
        if (m.to() == target) does = "takes it", won = true;
        else if (was.attackers_to(target) & was.pieces(them) & square_bb(m.to())) does = "takes the " + piece_at(was, m.to()) + " that protects it";
        else if ((now & square_bb(m.to()) & ~chased) && !(old & square_bb(m.from()))) does = "attacks it with the " + piece_at(is, m.to());
        else if (const Bitboard opened = now & ~old & ~square_bb(m.to()) & ~chased) does = "opens the line from your " + piece_on_text(is, lsb(opened)) + " to it", out.squares |= square_bb(lsb(opened));
        if (does.empty()) continue;
        parts.push_back(name(start, line, i) + " " + does);
        out.moves.push_back(m), out.squares |= square_bb(m.to()), last = i;
    }
    if (parts.empty()) return out;
    out.squares |= square_bb(target);
    out.steps = told(parts);
    if (won) return out;
    const Board then = before(start, line, last + 1);
    const int attack = count_attackers(then, target, us), guard = count_attackers(then, target, them);
    const Bitboard by = then.attackers_to(target) & then.pieces(them);
    if (!attack) return out;
    out.count = "Then it's attacked " + times(attack) + " and " + (guard ? "protected " + times(guard) : "not protected at all") +
        (guard && guard == attack && count_of(by) <= 2 ? ", so " + whats_on(then, by) + (count_of(by) > 1 ? " have" : " has") + " to stay with it." : ".");
    return out;
}
