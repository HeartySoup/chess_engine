#include "clues.h"

#include <algorithm>

#include "bitboard.h"
#include "line_words.h"
#include "movegen.h"
#include "setup.h"
#include "squares.h"
#include "words.h"

namespace {
std::string bold(const Board& b, Move m) { return "**" + move_text(b, m) + "**"; }

std::vector<Move> first_of(const std::vector<Move>& line, std::size_t n) { return {line.begin(), line.begin() + std::ptrdiff_t(std::min(n, line.size()))}; }
Bitboard reach(const Board& b, Square s) {
    const Piece p = b.piece_on(s);
    return type_of(p) == PAWN ? pawn_attacks(color_of(p), s) : piece_attacks(p, s, b.occupied());
}

struct Change { Square at, to; Board b; };  // (to: where it stands instead)
std::vector<Change> changes(const Board& b, Move best) {
    std::vector<Change> all;
    const Color us = b.side_to_move(), them = opposite(us);
    const auto change = [&](Square s, Square to) {
        if (to != NO_SQUARE && (b.piece_on(to) != NO_PIECE || to == best.to())) return;
        Setup t = setup_of(b);
        t.squares[s] = NO_PIECE;
        if (to != NO_SQUARE) t.squares[to] = b.piece_on(s);
        t.castling &= castling_possible(t);
        t.epSquare = NO_SQUARE;
        Change c{s, to, {}};
        if (setup_problem(t).empty() && c.b.set_fen(setup_fen(t)) && c.b.in_check() == b.in_check() && is_legal(c.b, best)) all.push_back(c);
    };
    for (Bitboard p = b.occupied(); p;) {
        const Square s = pop_lsb(p);
        const Piece x = b.piece_on(s);
        if (s == best.from() || s == best.to()) continue;
        if (type_of(x) != KING) change(s, NO_SQUARE);
        if (color_of(x) == us) continue;
        // A pawn of theirs a square back: so it's only too far now.
        if (type_of(x) == PAWN && relative_rank(them, s) >= 2) change(s, Square(int(s) + (us == WHITE ? 8 : -8)));
        if (type_of(x) == KING)
            for (int d : {-1, 1}) if (file_of(s) + d >= 0 && file_of(s) + d < 8) change(s, Square(int(s) + d));
    }
    return all;
}

// What the thing did, seen from the answer that works without it.
// `after`: the real board, where it would be played. `best`: none if that's later.
Clue::How role(const Board& start, const Board& after, const Change& c, Move best, Move r, Square& about) {
    const Color us = start.side_to_move();
    if (c.to != NO_SQUARE) {
        about = r.to();
        const PieceType type = type_of(start.piece_on(c.at));
        // (That the king could take there from the next square is nothing to tell.)
        if (type == KING) return r.from() == c.to ? Clue::NONE : Clue::KING;
        return r.from() == c.to && r.is_capture() ? Clue::PAST : Clue::NONE;
    }
    const bool own = color_of(start.piece_on(c.at)) == us;
    if (r.is_null() || after.piece_on(c.at) != start.piece_on(c.at)) return Clue::NONE;
    if (!is_legal(after, r)) {
        about = r.from();
        if (after.piece_on(r.from()) == NO_PIECE || color_of(after.piece_on(r.from())) == us) return Clue::NONE;
        const PieceType mover = type_of(after.piece_on(r.from()));
        if (mover != KNIGHT && mover != KING && (between_bb(r.from(), r.to()) & square_bb(c.at))) return own ? Clue::SHUTS : Clue::BLOCKS;
        return Clue::NONE;
    }
    if (own) {
        about = r.to();
        const Board taken = played(after, {r});
        if (taken.piece_on(c.at) != start.piece_on(c.at) || !(reach(taken, c.at) & square_bb(r.to()))) return Clue::NONE;
        return r.is_capture() ? Clue::GUARDS : Clue::COVERS;
    }
    // Is it attacked by the move, and wasn't before?
    if (best.is_null()) return Clue::NONE;
    about = c.at;
    const Square to = best.to();
    return (reach(after, to) & square_bb(c.at)) && !(reach(start, best.from()) & square_bb(c.at)) ? Clue::TARGET : Clue::NONE;
}

std::string words(const Board& start, const Clue& c) {
    const Color us = start.side_to_move();
    const std::string they = name_of(opposite(us)), it = piece_on_text(start, c.at), best = bold(start, c.best);
    const std::vector<Move> before = first_of(c.replies, c.replies.size() - 1);
    const Board after = played(played(start, {c.best}), before);
    Board there = played(c.changed, {c.best});
    // (With the number it has in the game: the changed board starts at move 1.)
    const int number = start.fullmove_number() + (us == BLACK);
    const auto numbered = [&](int n, Move m) { const std::string san = to_san(there, m); there.make_move(m); return "**" + std::to_string(n) + (us == WHITE ? "... " : ". ") + san + "**"; };
    std::string answer = numbered(number, c.answer);
    Board last = played(c.changed, {c.best});  // where their move shows it
    if (c.replies.size() > 1) {
        there.make_move(c.replies[1]);
        last = there;
        answer += " and then " + numbered(number + 1, c.replies[2]);
    }
    const std::string strong = " Without it, " + answer + " would be strong.";
    const std::string to = square_to_string(c.about);
    switch (c.how) {
        case Clue::GUARDS: return "Your " + it + " protects the " + piece_on_text(after, c.about) + "." + strong;
        case Clue::COVERS: return "Your " + it + " keeps " + they + "'s " + word_of(type_of(last.piece_on(c.replies.back().from()))) + " out of " + to + "." + strong;
        case Clue::SHUTS: return "Your " + it + " stands in the way of " + they + "'s " + piece_on_text(after, c.about) + "." + strong;
        case Clue::BLOCKS: return they + "'s own " + it + " is in the way of the " + piece_on_text(after, c.about) + "." + strong;
        case Clue::PAST: return they + "'s " + it + " has gone too far to guard " + to + (c.about == c.best.to() ? "" : ", where your " + std::string(word_of(type_of(after.piece_on(c.about)))) + " stands") + ". One square further back, it could simply take there.";
        case Clue::TARGET: return best + (c.best.is_capture() ? " also attacks " : " is aimed at ") + they + "'s " + it + ". Without that target, " + bold(start, c.rival) + " would be better.";
        case Clue::KING: return "It only works because the king is on " + square_to_string(c.at) + ". With the king on " + square_to_string(c.instead) + ", " + answer + " would be a good answer.";
        default: return "";
    }
}
}  // namespace

ClueFinder::ClueFinder(const Board& start_, const std::vector<Move>& best) : start(start_), given(best) {
    try { find(); finished = true; } catch (const Missing&) {}
}
void ClueFinder::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    answers[wanted.at.fen() + "|" + std::to_string(wanted.nodes)] = lines.empty() ? PlanLine() : lines[0];
    try { find(); finished = true; } catch (const Missing&) {}
}
const PlanLine& ClueFinder::ask(const Board& b, int nodes) {
    const auto known = answers.find(b.fen() + "|" + std::to_string(nodes));
    if (known != answers.end()) return known->second;
    wanted = {b, nodes};
    throw Missing();
}
double ClueFinder::value(const Board& b, Move m, int nodes) {
    const Board after = played(b, {m});
    if (is_over(after)) return after.in_check() ? 1 : 0.5;
    return 1 - points(ask(after, nodes).score);
}
double ClueFinder::lead_on(const Board& b, int nodes, Move* rival) {
    double other = -1;
    for (std::size_t i = 1; i < moves.size(); ++i) {
        if (!is_legal(b, moves[i])) continue;
        const double v = value(b, moves[i], nodes);
        if (v > other) { other = v; if (rival) *rival = moves[i]; }
    }
    return other < 0 ? 1 : value(b, moves[0], nodes) - other;
}

void ClueFinder::choose() {
    moves.clear();
    if (given.size() < 2 || is_over(start)) return;
    moves = {given[0]};
    const double top = value(start, given[0], LOOK);
    real = 0;
    for (std::size_t i = 1; i < given.size() && int(moves.size()) <= RIVALS; ++i) {
        const double less = top - value(start, given[i], LOOK);
        if (less < -AHEAD) { moves.clear(); return; }  // it isn't even the best one
        if (less < AHEAD) continue;
        if (moves.size() == 1 || less < real) real = less;
        moves.push_back(given[i]);
    }
}

void ClueFinder::find() {
    found.clear();
    choose();
    if (moves.size() < 2) return;
    const std::vector<Change> all = changes(start, moves[0]);
    std::vector<Clue> sure;
    for (std::size_t i = 0; i < all.size(); ++i) {
        reached = std::max(reached, double(i) / double(all.size()));
        const Change& c = all[i];
        if (lead_on(c.b, GLANCE) > -TURNS / 2) continue;
        Clue clue;
        clue.at = c.at, clue.instead = c.to, clue.changed = c.b, clue.best = moves[0];
        clue.lead = lead_on(c.b, LOOK, &clue.rival);
        if (clue.lead > -TURNS) continue;
        const Board after = played(c.b, {moves[0]});
        if (is_over(after)) continue;
        const PlanLine& reply = ask(after, LOOK);
        if (reply.moves.empty()) continue;
        clue.answer = reply.moves[0];
        const Board now = played(start, {moves[0]});
        clue.how = role(start, now, c, moves[0], clue.answer, clue.about);
        clue.replies = {clue.answer};
        // Or is it their next move that shows it?
        if (clue.how == Clue::NONE && type_of(start.piece_on(c.at)) != KING && reply.moves.size() > 2 && is_legal(now, clue.answer)) {
            const Board then = played(now, {clue.answer});
            if (is_legal(then, reply.moves[1])) {
                clue.how = role(start, played(then, {reply.moves[1]}), c, Move(), reply.moves[2], clue.about);
                clue.replies = first_of(reply.moves, 3);
            }
        }
        // It says that the answer works only without it: so it has to be bad now.
        if (clue.how == Clue::GUARDS || clue.how == Clue::COVERS || (clue.how != Clue::NONE && clue.replies.size() > 1))
            if (points(ask(now, LOOK).score) - value(now, clue.answer, LOOK) < FAILS) clue.how = Clue::NONE;
        if (clue.how == Clue::NONE) continue;
        const double least = clue.how == Clue::TARGET || clue.how == Clue::KING ? CLEAR : TURNS;
        if (clue.lead > -least) continue;
        clue.sure = value(c.b, moves[0], CONFIRM) - value(c.b, clue.rival, CONFIRM);
        if (clue.sure > -least) continue;
        clue.text = words(start, clue);
        clue.squares = square_bb(clue.at) | square_bb(clue.about) | (c.to != NO_SQUARE ? square_bb(c.to) : 0);
        sure.push_back(clue);
    }
    std::stable_sort(sure.begin(), sure.end(), [](const Clue& a, const Clue& b) { return a.lead < b.lead; });
    found = std::move(sure);
}
