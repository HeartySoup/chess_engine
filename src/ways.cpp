#include "ways.h"

#include <algorithm>
#include <bit>

#include "imbalance.h"
#include "line_words.h"
#include "recap.h"
#include "movegen.h"
#include "squares.h"
#include "words.h"

namespace {
int count_of(Bitboard b) { return std::popcount(b); }
std::string bold(const Board& b, Move m) { return "**" + move_text(b, m) + "**"; }
constexpr Bitboard LIGHT = 0x55AA55AA55AA55AAULL;
bool two_bishops(const Board& b, Color c) { return (b.pieces(c, BISHOP) & LIGHT) && (b.pieces(c, BISHOP) & ~LIGHT); }
std::string low(std::string s) { return s.rfind("You", 0) == 0 ? "y" + s.substr(1) : s; }  // in the middle of a sentence
Bitboard alone(const Board& b, Color c) {
    Bitboard all = 0;
    for (Bitboard p = b.pieces(c, PAWN); p;) { const Square s = pop_lsb(p); if (is_isolated(b, c, s)) all |= square_bb(s); }
    return all;
}
}  // namespace

std::vector<std::pair<Way::Reason, std::string>> differences(const Board& start, Way::Job job, Move best, Move other, Bitboard* squares) {
    const Color us = start.side_to_move(), them = opposite(us);
    const Board good = played(start, {best}), bad = played(start, {other});
    std::vector<std::pair<Way::Reason, std::string>> all;
    const auto show = [&](Bitboard b) { if (squares) *squares |= b; };
    const auto pawns_on = [&](const Board& b, int f) { return b.pieces(us, PAWN) & file_bb(f); };
    if (job == Way::TAKE_BACK) {
        bool twice = false;
        for (int f = 0; f < 8 && !twice; ++f)
            if (const Bitboard p = pawns_on(bad, f); count_of(p) > 1 && count_of(p) > count_of(pawns_on(good, f)) && count_of(p) > count_of(pawns_on(start, f))) {
                all.push_back({Way::DOUBLED, "leaves you with two pawns on the " + file_text(f) + ", and neither of them can protect the other"});
                show(p), twice = true;
            }
        // (Of pawns that weren't alone before.)
        if (const Bitboard p = alone(bad, us) & ~alone(good, us) & ~alone(start, us); p && count_of(alone(bad, us)) > count_of(alone(good, us))) {
            const bool many = count_of(p) > 1;
            all.push_back({Way::ALONE, "leaves your " + std::string(many ? "pawns on " : "pawn on ") + squares_text(p) + " without a pawn next to " + (many ? "them" : "it") + ", so only pieces can protect " + (many ? "them" : "it") + " from now on"});
            show(p);
        }
    }
    const Terms kept = terms_of(good, us), lost = terms_of(bad, us);
    const Square king = start.king_square(us);
    if (job != Way::THREAT && lost[terms::KING_BARE] > kept[terms::KING_BARE]) {
        if (type_of(start.piece_on(other.from())) == PAWN && std::abs(file_of(king) - file_of(other.from())) <= 1) {
            all.push_back({Way::COVER, "takes the pawn on " + square_to_string(other.from()) + " away from your king, which needs it for cover"});
            show(square_bb(other.from()) | square_bb(king));
        } else if (type_of(start.piece_on(other.from())) == KING) {
            all.push_back({Way::COVER, "puts your king on " + square_to_string(other.to()) + ", where it has fewer pawns around it"});
            show(square_bb(other.to()));
        }
    }
    if (job == Way::CHECK) {
        const Bitboard p = bad.pinned_pieces(us) & ~good.pinned_pieces(us) & ~bad.pieces(PAWN);
        if (p && count_of(bad.pinned_pieces(us)) > count_of(good.pinned_pieces(us))) {
            all.push_back({Way::PINNED, "leaves your " + piece_on_text(bad, lsb(p)) + " pinned to the king"});
            show(p);
        }
    }
    // What the best one has, and the other one hasn't.
    const std::string name = bold(start, best);
    if (job == Way::TAKE_BACK) {
        const auto opened = [&](const Board& b) {
            Bitboard rooks = 0;
            for (Bitboard r = b.pieces(us, ROOK); r;) { const Square s = pop_lsb(r); if (!(file_bb(file_of(s)) & b.pieces(PAWN)) && (file_bb(file_of(s)) & start.pieces(PAWN))) rooks |= square_bb(s); }
            return rooks;
        };
        if (const Bitboard r = opened(good) & ~opened(bad)) {
            all.push_back({Way::FILE, "*" + name + " opens the " + file_text(file_of(lsb(r))) + " for your rook"});
            show(file_bb(file_of(lsb(r))));
        }
        const Bitboard middle = square_bb(D4) | square_bb(E4) | square_bb(D5) | square_bb(E5);
        if (type_of(start.piece_on(best.from())) == PAWN && (middle & square_bb(best.to())) && type_of(start.piece_on(other.from())) != PAWN) {
            all.push_back({Way::CENTER, "*" + name + " puts a pawn in the center, on " + square_to_string(best.to())});
            show(square_bb(best.to()));
        }
    } else if (best.is_capture() && !other.is_capture()) {
        if (two_bishops(start, them) && !two_bishops(good, them)) {
            all.push_back({Way::PAIR, "*" + name + " also takes one of " + name_of(them) + "'s two bishops off the board"});
            show(square_bb(best.to()));
        } else if (job == Way::CHECK && (start.checkers() & square_bb(best.to()))) {
            all.push_back({Way::TAKES, "*" + name + " gets rid of the piece that gives the check"});
            show(square_bb(best.to()));
        }
    }
    return all;
}

WayFinder::WayFinder(const Board& start_, const std::vector<Move>& line_, Move threat_) : start(start_), line(line_), threat(threat_) {
    try { compare(); finished = true; } catch (const Missing&) {}
}
void WayFinder::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    answers[wanted.at.fen() + "|" + std::to_string(wanted.nodes)] = lines.empty() ? PlanLine() : lines[0];
    try { compare(); finished = true; } catch (const Missing&) {}
}
double WayFinder::after(Move m, int nodes) {
    const Board b = played(start, {m});
    if (is_over(b)) return b.in_check() ? 1 : 0.5;
    return 1 - points(ask(b, nodes).score);
}
const PlanLine& WayFinder::ask(const Board& b, int nodes) {
    const auto known = answers.find(b.fen() + "|" + std::to_string(nodes));
    if (known != answers.end()) return known->second;
    wanted = {b, nodes};
    throw Missing();
}

// `again`: after so many half-moves it's thought through once more. What is
// there every time isn't only an accident of one line.
std::vector<Move> WayFinder::goes_on(Move m, int again) {
    const Board b = played(start, {m});
    if (is_over(b)) return {m};
    std::vector<Move> all = joined(m, ask(b, LOOK).moves);
    if (again && int(all.size()) > again) {
        all.resize(again);
        const Board there = played(start, all);
        if (!is_over(there)) for (const Move x : ask(there, AGAIN).moves) all.push_back(x);
    }
    std::vector<Move> end = to_quiet_end(start, {all.begin(), all.begin() + std::min<std::ptrdiff_t>(SOON, std::ptrdiff_t(all.size()))});
    if (is_quiet(played(start, end))) return end;
    // In the middle of an exchange nobody can count: a bit further, then.
    for (std::size_t i = end.size(); i < all.size() && i < SOON + FURTHER; ++i) {
        end.push_back(all[i]);
        if (is_quiet(played(start, end))) return end;
    }
    return {};
}

// The difference can't be seen at once: then play both of them on, and count
// the pieces. (Better rooks, a safer king or a lead in development at the end of
// one line were there in the next one only half of the time: see ways.h.)
bool WayFinder::look_later(Way& way) {
    if (way.loss < CLEAR) return false;
    const Color us = start.side_to_move();
    const auto count = [&](const std::vector<Move>& moves, std::optional<Imbalance>* what) {
        double sum = 0;
        for (const Imbalance& i : balance_of(played(start, moves)).all)
            if (i.kind == Imbalance::MATERIAL) { sum += i.good == us ? i.worth : -i.worth; if (what) *what = i; }
        return sum;
    };
    std::optional<Imbalance> with, without;
    const std::vector<Move> a = goes_on(way.best, 0), z = goes_on(way.other, 0);
    if (a.empty() || z.empty()) return false;
    const double good = count(a, &with), bad = count(z, &without);
    way.holds = good - bad;
    if (way.holds < SHOWS) return false;
    // It has to be there again whenever it's thought through once more.
    for (const int again : {1, 3, 5}) {
        const std::vector<Move> x = goes_on(way.best, again), y = goes_on(way.other, again);
        if (x.empty() || y.empty()) return false;
        way.holds = std::min(way.holds, count(x, nullptr) - count(y, nullptr));
        if (way.holds < SHOWS) return false;
    }
    // Something they have after the other move, or else something you have after
    // this one. (But not what is there both ways, only more of it.)
    const bool theirs = without && without->good != us && good > bad / 2, mine = with && with->good == us && bad < good / 2;
    if (!theirs && !mine) return false;
    way.have = !theirs;
    way.what = theirs ? *without : *with;
    way.after = theirs ? z : a;
    way.reasons = {Way::LATER};
    way.squares = way.what.squares;
    return true;
}

void WayFinder::compare() {
    found.reset();
    if (line.empty()) return;
    const Move best = line[0];
    const Color us = start.side_to_move();
    MoveList legal;
    generate_legal_moves(start, legal);
    std::vector<Move> others;
    Way way;
    way.best = best;
    const bool took = start.moves_made() > 0 && !start.last_move().is_null() && start.last_move().is_capture();
    if (took && best.is_capture() && best.to() == start.last_move().to()) {
        way.job = Way::TAKE_BACK;
        for (Move m : legal) if (m != best && m.is_capture() && m.to() == best.to()) others.push_back(m);
    } else if (start.in_check()) {
        way.job = Way::CHECK;
        for (Move m : legal) if (m != best) others.push_back(m);
    } else if (!threat.is_null()) {
        way.job = Way::THREAT;
        for (Move m : legal) if (m != best) others.push_back(m);
    }
    // Only those with a reason that can be seen are worth the time.
    if (others.empty()) return;
    const double first = after(best, GLANCE);
    std::vector<std::pair<double, Move>> close;
    for (Move m : others) if (const double p = after(m, GLANCE); first - p < MUCH) close.push_back({p, m});
    std::stable_sort(close.begin(), close.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    if (int(close.size()) > CLOSEST) close.resize(CLOSEST);
    if (close.empty()) return;
    const double sure = after(best, LOOK);
    if (sure > 0.95 || sure < 0.08) return;  // decided: then it hardly matters
    for (const auto& [glance, m] : close) {
        const double loss = sure - after(m, LOOK);
        if (loss < WORSE || loss > MUCH || (found && found->loss <= loss)) continue;
        way.other = m, way.loss = loss, way.squares = 0;
        const auto why = differences(start, way.job, best, m, &way.squares);
        const std::string does = way.job == Way::TAKE_BACK ? " takes back as well" : way.job == Way::CHECK ? " gets out of check as well" : " deals with it as well";
        std::string text = bold(start, m) + does;
        way.reasons.clear();
        if (why.empty()) {
            if (!look_later(way)) continue;
            const std::string thing = to_you(way.what.name, us);
            way.text = text + ", but play it on and you see the difference. **" + line_to_san(start, way.after) + "** ends with " + low(thing) + ". " +
                       (way.have ? "After " + bold(start, m) + " you don't get that." : "After " + bold(start, best) + " that doesn't happen.");
            found = way;
            continue;
        }
        bool but = false, lasting = false;
        for (const auto& [reason, words] : why) {
            if (way.reasons.size() == 2) break;
            // Doubled pawns are mostly alone, too: once is enough.
            if (reason == Way::ALONE && !way.reasons.empty() && way.reasons[0] == Way::DOUBLED) continue;
            if (words[0] == '*') text += (but ? ". " : ", but ") + words.substr(1);
            else text += (but ? ". It also " : ", but it ") + words;
            but = true;
            lasting = lasting || reason == Way::DOUBLED || reason == Way::ALONE;
            way.reasons.push_back(reason);
        }
        text += ".";
        if (lasting && way.job == Way::TAKE_BACK) text += " Pawns never go back, so that stays for the rest of the game.";
        way.text = text;
        found = way;
    }
}
