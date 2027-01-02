#include "swaps.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

#include "dream.h"
#include "explain.h"
#include "imbalance.h"
#include "move_facts.h"
#include "patterns.h"
#include "plan_why.h"
#include "recap.h"
#include "setup.h"
#include "squares.h"
#include "words.h"

namespace {
int count_of(Bitboard b) { return std::popcount(b); }
bool is_minor(PieceType t) { return t == KNIGHT || t == BISHOP; }
bool is_light(Square s) { return (file_of(s) + rank_of(s)) % 2 != 0; }
double material(const Board& b, Color us) {
    double sum = 0;
    constexpr double VALUE[] = {1, 3, 3, 5, 9};
    for (const PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN}) sum += VALUE[int(t)] * (count_of(b.pieces(us, t)) - count_of(b.pieces(opposite(us), t)));
    return sum;
}
Dream dream_of(const Swap& s) {
    Dream d;
    d.kind = Dream::TRADE, d.piece = s.own, d.from = s.from, d.to = s.to, d.steps = s.steps;
    return d;
}
std::string pair_text(PieceType t) { return std::string(word_of(t)) + "s"; }
}  // namespace

std::vector<Swap> swaps_of(const Board& b) {
    std::vector<Swap> all;
    const Color us = b.side_to_move(), them = opposite(us);
    for (const PieceType x : {QUEEN, ROOK, BISHOP, KNIGHT})
        for (const PieceType y : {QUEEN, ROOK, BISHOP, KNIGHT}) {
            if (x != y && !(is_minor(x) && is_minor(y))) continue;
            // The pair that is closest to meeting; if several are, in the order of
            // the squares as their own side sees them.
            std::vector<Swap> pairs;
            for (Bitboard p = b.pieces(us, x); p;) {
                const Square from = pop_lsb(p);
                for (Bitboard q = b.pieces(them, y); q;) {
                    const Square to = pop_lsb(q);
                    // (Bishops of different colors never meet.)
                    if (x == BISHOP && y == BISHOP && is_light(from) != is_light(to)) continue;
                    Swap s;
                    s.own = x, s.theirs = y, s.from = from, s.to = to, s.steps = meet_in(b, from, to);
                    pairs.push_back(s);
                }
            }
            const int turn = us == WHITE ? 0 : 56;
            std::sort(pairs.begin(), pairs.end(), [&](const Swap& p, const Swap& q) { return std::array{p.steps, int(p.from) ^ turn, int(p.to) ^ turn} < std::array{q.steps, int(q.from) ^ turn, int(q.to) ^ turn}; });
            for (Swap& s : pairs) {
                if (s.steps > pairs[0].steps) break;
                const auto then = dreamed(b, dream_of(s));
                // Nothing may hang because of it: then that would count, and not the trade.
                if (!then || then->in_check() || is_over(*then)) continue;
                bool hangs = false;
                for (const Color c : {WHITE, BLACK}) hangs |= (loose_pieces(*then, c) & ~loose_pieces(b, c)) != 0;
                if (hangs) continue;
                s.after = *then;
                all.push_back(s);
                break;
            }
        }
    return all;
}

std::optional<Board> evened(const Board& b, const Swap& s) {
    Setup x = setup_of(b);
    const Color more = material(b, WHITE) > 0 ? WHITE : BLACK, less = opposite(more);
    std::vector<PieceType> instead;  // pieces that the others have for it
    for (const PieceType t : {QUEEN, ROOK, BISHOP, KNIGHT})
        for (int n = count_of(b.pieces(less, t)) - count_of(b.pieces(more, t)); n > 0; --n) instead.push_back(t);
    std::size_t used = 0;
    for (const PieceType t : {QUEEN, ROOK, BISHOP, KNIGHT, PAWN}) {
        int extra = count_of(b.pieces(more, t)) - count_of(b.pieces(less, t));
        for (Bitboard p = b.pieces(more, t) & ~square_bb(s.from) & ~square_bb(s.to); p && extra > 0; --extra)
            x.squares[pop_lsb(p)] = t != PAWN && used < instead.size() ? make_piece(more, instead[used++]) : NO_PIECE;
    }
    x.castling &= castling_possible(x);
    x.epSquare = NO_SQUARE;
    if (!setup_problem(x).empty()) return std::nullopt;
    Board o;
    if (!o.set_fen(setup_fen(x)) || o.in_check() || is_over(o)) return std::nullopt;
    for (const Color c : {WHITE, BLACK}) if (loose_pieces(o, c) & ~loose_pieces(b, c)) return std::nullopt;
    return o;
}

// The shares were fitted to what Stockfish says about 6,111 trades (tools/
// swap_rules.py): each stands next to all the others there, and has the same sign
// in both halves of the games.
// Whose rooks or queen do more, and by what it can be seen on the board.
static std::string more_active(const Imbalance& i, Color us) {
    const bool own = i.good == us;
    std::string text = (own ? "yours " : name_of(opposite(us)) + "'s ") + (i.many ? "are" : "is") + " more active";
    if (!i.detail.empty()) text += ": " + to_you(i.detail, us);
    return text;
}
std::vector<SwapReason> swap_reasons(const Board& b, const Swap& s) {
    using R = SwapReason;
    std::vector<R> all;
    const Color us = b.side_to_move(), them = opposite(us);
    const std::string they = name_of(them);
    const bool queens = s.own == QUEEN, rooks = s.own == ROOK, minors = is_minor(s.own);
    const auto add = [&](R::Kind kind, double share, std::string text, Bitboard squares = 0) { if (share != 0 && !text.empty()) all.push_back({kind, share, std::move(text), squares}); };
    const auto upto = [](double x, double most) { return std::clamp(x, -most, most); };

    for (const Imbalance& i : balance_of(b).all) {
        const bool own = i.good == us;
        const double worth = own ? i.worth : -i.worth;
        if (i.kind == Imbalance::KING && queens) {
            add(R::KING, -0.0008 * upto(worth, 80), own ? they + "'s king is the weaker one, and an attack needs the queen" : "your king is the weaker one, and without the queen " + they + " can't attack it so easily", i.squares);
        }
        if (i.kind == Imbalance::BETTER_ROOKS && !minors)
            add(R::ROOKS, -(rooks ? 0.00045 : 0.0008) * upto(worth, 55), rooks ? more_active(i, us) : own ? "your rooks are the better ones, and rooks attack best together with the queen" : they + "'s rooks are the better ones, and rooks attack best together with the queen", i.squares);
        if (i.kind == Imbalance::SPACE && !minors)
            add(R::SPACE, -0.0009 * upto(worth, 30), own ? they + " has less room, and every trade gives the pieces that are left more air" : "you have less room, and every trade gives the pieces that are left more air", i.squares);
        if (i.kind == Imbalance::DEVELOPMENT && !i.detail.empty())
            add(R::DEVELOPMENT, -(minors ? 0.0006 : queens ? 0.0004 : 0.0003) * upto(worth, 60), own ? "you have more pieces in play, and each trade takes one of them off before the lead counts" : they + " has more pieces in play, and each trade takes one of them off", i.squares);
        if (i.kind == Imbalance::BETTER_QUEEN && queens)
            add(R::QUEEN, -0.0009 * upto(worth, 25), more_active(i, us), i.squares);
    }
    const double lead = material(b, us);
    // (On average it's no reason at all, so it has to be tested on this board.)
    if (std::abs(lead) >= 1 && s.material != Swap::NO) {
        std::string what = lead > 0 ? "you have more material" : they + " has more material", extra;
        bool many = false;
        for (const Imbalance& i : balance_of(b).all) if (i.kind == Imbalance::MATERIAL && (i.good == us) == (lead > 0)) extra = to_you(i.name.substr(0, i.name.find(" (")), us), many = i.many;
        if (extra.rfind("Your ", 0) == 0) extra[0] = 'y';
        if (s.material == Swap::DECIDES && !extra.empty()) add(R::MATERIAL, 0.02 * upto(lead, 5), "with " + std::string(queens ? "the queens" : rooks ? (count_of(b.pieces(us, ROOK)) == 1 && count_of(b.pieces(them, ROOK)) == 1 ? "the rooks" : "a pair of rooks") : "those two") + " gone, " + extra + (many ? " decide" : " decides") + " the game");
        else add(R::MATERIAL, 0.012 * upto(lead, 5), what + ", and the fewer pieces are left, the more that counts");
    }
    if (!minors) {
        const Bitboard at = aimed_at(b, them), here = aimed_at(b, us);
        const int n = count_of(at) - count_of(here);
        if (std::abs(n) >= 2) add(R::AIMED, -0.0095 * upto(n, 3), number_text(count_of(n > 0 ? at : here)) + (n > 0 ? " of your pieces look at " + they + "'s king" : " of " + they + "'s pieces look at your king"), n > 0 ? at : here);
    }
    if (rooks)
        if (const Bitboard mine = passed_pawns(b, us), others = passed_pawns(b, them); count_of(mine) != count_of(others)) {
            const bool own = count_of(mine) > count_of(others);
            const Bitboard p = own ? mine : others;
            add(R::PASSER, own ? 0.0055 : -0.0055, own ? "your passed pawn" + std::string(count_of(p) > 1 ? "s" : "") + " on " + squares_text(p) + " will be harder to stop with fewer rooks" : they + "'s passed pawn" + std::string(count_of(p) > 1 ? "s" : "") + " on " + squares_text(p) + " would be harder to stop with fewer rooks", p);
        }
    // What only concerns these two (dream.h counts it).
    for (const DreamFact& f : dream_facts(b, dream_of(s))) {
        using F = DreamFact;
        const double n = f.amount;
        switch (f.kind) {
            case F::T_QUEENS: add(R::KING, 0.0105 * upto(n, 2), f.text, f.squares); break;
            case F::T_ROOM: if (rooks || minors) add(R::ROOM, (rooks ? 0.0027 : 0.0065) * upto(n, 8), f.text, f.squares); break;
            case F::T_OWN_PAIR: add(R::PAIR, -0.043, "you'd give up your two bishops for it", f.squares); break;
            case F::T_THEIR_PAIR: add(R::PAIR, 0.033, f.text, f.squares); break;
            case F::T_THEIR_POST: add(R::POST, 0.028, f.text, f.squares); break;
            case F::T_OWN_POST: add(R::POST, -0.016, f.text, f.squares); break;
            case F::T_COLOR: add(R::COLOR, 0.0055 * upto(n, 6), f.text, f.squares); break;
            case F::T_AT_THEM: if (minors && (f.squares & ~square_bb(s.to))) add(R::AIMED, -0.0125 * upto(n, 3), f.text, f.squares); break;
            case F::T_AT_YOU: if (minors && (f.squares & ~square_bb(s.from))) add(R::AIMED, 0.008 * upto(n, 3), f.text, f.squares); break;
            case F::T_THEIR_BAD: add(R::BAD, -0.0105 * upto(n, 3), f.text, f.squares); break;
            case F::T_OWN_BAD: add(R::BAD, 0.006 * upto(n, 3), f.text, f.squares); break;
            default: break;
        }
    }
    std::stable_sort(all.begin(), all.end(), [](const R& x, const R& y) { return std::abs(x.share) > std::abs(y.share); });
    return all;
}

SwapWords swap_words(const Board& b, const Swap& s) {
    SwapWords w;
    const Color us = b.side_to_move(), them = opposite(us);
    const std::string they = name_of(them);
    const bool want = s.gain > 0;
    // The reasons that point the same way: two at most, and not two of a kind.
    for (const SwapReason& r : swap_reasons(b, s)) {
        if ((r.share > 0) != want || std::abs(r.share) < 0.004 || w.because.size() == 2) continue;
        const auto same = [](SwapReason::Kind k) { return k == SwapReason::ROOM || k == SwapReason::QUEEN ? SwapReason::ROOKS : k == SwapReason::AIMED ? SwapReason::KING : k; };
        if (std::any_of(w.because.begin(), w.because.end(), [&](const SwapReason& o) { return same(o.kind) == same(r.kind); })) continue;
        w.because.push_back(r);
    }
    if (w.because.empty()) return w;  // nothing to see that explains it
    const bool one = !is_minor(s.own) && count_of(b.pieces(us, s.own)) == 1 && count_of(b.pieces(them, s.own)) == 1;
    const std::string mine = piece_on_text(b, s.from), other = piece_on_text(b, s.to);
    if (is_minor(s.own)) w.name = want ? "Trade your " + mine + " for the " + other : "Don't trade your " + mine + " for the " + other;
    else w.name = want ? (one ? "Trade " + pair_text(s.own) : "Trade a pair of " + pair_text(s.own)) : "Keep the " + pair_text(s.own) + " on";
    std::vector<std::string> why;
    for (const SwapReason& r : w.because) why.push_back(r.text), w.squares |= r.squares;
    w.text = why[0] + (why.size() > 1 ? ". And " + why[1] : "") + ".";
    // What it would come to, if that has another name.
    const int now = state_of(s.now), then = state_of(s.then);
    const bool decided = s.material == Swap::DECIDES && std::any_of(w.because.begin(), w.because.end(), [](const SwapReason& r) { return r.kind == SwapReason::MATERIAL; });
    if (!decided && now != then && std::abs(now) != 5 && std::abs(then) != 5) {
        const std::string without = s.own == QUEEN ? "Without the queens " : is_minor(s.own) ? "With those two gone " : one ? "Without the rooks " : "With a pair of rooks less ";
        // "Without the queens you'd be a bit better" sounds like a gain, if you're winning now.
        w.text += " " + without + (then == 0 ? now > 0 ? "your lead would be gone" : "it would be about equal"
                                   : then > 0 ? now > then ? then == 1 ? std::string("little of your lead would be left") : std::string("you'd be better by less than now") : std::string("you'd be ") + state_text(then)
                                   : now < then ? they + " would only be " + state_text(-then) : they + " would be " + state_text(-then)) + ".";
    }
    w.squares |= square_bb(s.from) | square_bb(s.to);
    return w;
}

static std::optional<Board> without_queens(const Board& b) {
    if (!b.pieces(WHITE, QUEEN) || count_of(b.pieces(WHITE, QUEEN)) != count_of(b.pieces(BLACK, QUEEN))) return std::nullopt;
    Setup x = setup_of(b);
    for (Bitboard q = b.pieces(QUEEN); q;) x.squares[pop_lsb(q)] = NO_PIECE;
    x.epSquare = NO_SQUARE;
    Board o;
    if (!setup_problem(x).empty() || !o.set_fen(setup_fen(x)) || is_over(o)) return std::nullopt;
    return o;
}
SwapStudent::SwapStudent(const Board& b) : start(b), wanted(b) {
    try { study(); finished = true; } catch (const Missing&) {}
}
LineScore SwapStudent::ask(const Board& at, int nodes) {
    const auto known = answers.find(at.fen() + "|" + std::to_string(nodes));
    if (known != answers.end()) return known->second.score;
    wanted = at, size = nodes;
    throw Missing();
}
void SwapStudent::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    answers[wanted.fen() + "|" + std::to_string(size)] = lines.empty() ? PlanLine() : lines[0];
    try { study(); finished = true; } catch (const Missing&) {}
}
void SwapStudent::study() {
    found.clear(), seen.clear(), onBoard.reset();
    if (is_over(start) || start.in_check()) return;
    if (const auto off = without_queens(start)) {
        const LineScore with = ask(start, LOOK), then = ask(*off, LOOK);
        const double d = win_chances(with) - (off->side_to_move() == start.side_to_move() ? win_chances(then) : 1 - win_chances(then));
        if (!with.mateIn) onBoard = start.side_to_move() == WHITE ? d : -d;
    }
    std::vector<Swap> all = swaps_of(start);
    std::erase_if(all, [](const Swap& s) { return is_minor(s.own) && s.steps > MEETS; });
    if (all.empty()) return;
    const LineScore quick = ask(start, LOOK);
    if (quick.mateIn) return;  // (nobody thinks of trades then)
    for (Swap& s : all) s.now = quick, s.then = ask(s.after, LOOK), s.gain = points(s.then) - points(s.now), seen.push_back({s.own, s.theirs, s.gain});
    const auto tactic = [](const Swap& s) { return s.own != QUEEN && (s.then.mateIn || std::abs(s.then.cp - s.now.cp) > TACTIC); };
    std::erase_if(all, [&](const Swap& s) { return std::abs(s.gain) < MATTERS || tactic(s); });
    std::stable_sort(all.begin(), all.end(), [](const Swap& x, const Swap& y) { return (x.own == QUEEN) != (y.own == QUEEN) ? x.own == QUEEN : std::abs(x.gain) > std::abs(y.gain); });
    // A longer look has to say the same.
    if (all.size() > 4) all.resize(4);
    for (Swap& s : all) {
        const LineScore now = ask(start, SURE), then = ask(s.after, SURE);
        const double gain = points(then) - points(now);
        if (gain * s.gain <= 0 || std::abs(gain) < MATTERS) continue;
        s.now = now, s.then = then, s.gain = gain;
        if (tactic(s)) continue;
        // Is it because somebody has more? With even material it wouldn't matter then.
        if (const double lead = material(start, start.side_to_move()); std::abs(lead) >= 1 && lead * gain > 0)
            if (const auto same = evened(start, s))
                for (const Swap& x : swaps_of(*same)) {
                    if (x.own != s.own || x.theirs != s.theirs) continue;
                    const double ended = points(ask(x.after, LOOK)), still = ended - points(ask(*same, LOOK));
                    const double has = lead > 0 ? points(then) - 0.5 : 0.5 - points(then), without = lead > 0 ? ended - 0.5 : 0.5 - ended;
                    if (std::abs(state_of(then)) >= 3 && has > 0 && without < has / 2) s.material = Swap::DECIDES;
                    else if ((gain > 0 ? still : -still) < std::abs(gain) / 2) s.material = Swap::COUNTS;
                }
        found.push_back(s);
    }
}
