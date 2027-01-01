#include "use_strength.h"

#include <algorithm>
#include <bit>

#include "bitboard.h"
#include "move_facts.h"
#include "movegen.h"
#include "squares.h"
#include "words.h"

namespace {
constexpr int VALUE[] = {1, 3, 3, 5, 9, 100};
constexpr int OWN_MOVES = 4;   // of the line
constexpr std::size_t TOLD = 2;

Bitboard hits(const Board& b, Square s) {
    const Piece p = b.piece_on(s);
    return type_of(p) == PAWN ? pawn_attacks(color_of(p), s) : piece_attacks(p, s, b.occupied());
}
// Something worth going for: worth more than the piece that attacks it, or not well
// protected.
bool is_prey(const Board& b, Square s, PieceType by, Color us) {
    const PieceType type = type_of(b.piece_on(s));
    if (type == KING) return false;
    if (VALUE[type] > VALUE[by]) return true;
    return !(b.attackers_to(s) & b.pieces(opposite(us), PAWN)) && std::popcount(b.attackers_to(s) & b.pieces(us)) >= std::popcount(b.attackers_to(s) & b.pieces(opposite(us)));
}
bool takes_part(const Imbalance& i, PieceType t) {
    switch (i.kind) {
        case Imbalance::BETTER_MINORS: return t == KNIGHT || t == BISHOP;
        case Imbalance::BISHOP_PAIR: case Imbalance::LONE_BISHOP: return t == BISHOP;
        case Imbalance::BETTER_ROOKS: return t == ROOK;
        case Imbalance::BETTER_QUEEN: return t == QUEEN;
        case Imbalance::DEVELOPMENT: return t != PAWN && t != KING;
        default: return false;
    }
}
std::string bold(const Board& b, Move m) { return "**" + move_text(b, m) + "**"; }
std::string the_list(const Board& b, Bitboard s) {
    std::vector<std::string> all;
    // The most valuable first.
    for (const PieceType t : {QUEEN, ROOK, BISHOP, KNIGHT, PAWN}) for (Bitboard p = s & (b.pieces(WHITE, t) | b.pieces(BLACK, t)); p;) all.push_back("the " + piece_on_text(b, pop_lsb(p)));
    if (all.size() > 2) all.resize(2);
    return listed(all);
}
}  // namespace

std::optional<StrengthUse> use_strength(const Board& start, const std::vector<Move>& line, const Imbalance& i) {
    const Color us = start.side_to_move();
    if (i.good != us) return std::nullopt;
    StrengthUse all;
    Board now = start;
    std::string text;
    Bitboard known = 0;
    for (std::size_t k = 0; k < line.size() && k < 2 * OWN_MOVES; ++k) {
        const Move m = line[k];
        const PieceType type = type_of(now.piece_on(m.from()));
        if (k % 2 || !takes_part(i, type) || m.is_capture() || type == KING || all.steps.size() == TOLD) { now.make_move(m); continue; }
        const Bitboard before = hits(now, m.from());
        const std::string name = bold(now, m);
        now.make_move(m);
        if (exchange(now, m.to(), now.side_to_move()) > 0) continue;  // it's offered there: that's another story
        Bitboard prey = 0;
        for (Bitboard h = hits(now, m.to()) & ~before & now.pieces(opposite(us)); h;) if (const Square s = pop_lsb(h); is_prey(now, s, type, us)) prey |= square_bb(s);
        prey &= ~known;
        if (!prey) continue;
        known |= prey;
        const std::string what = the_list(now, prey);
        text += all.steps.empty() ? name + " goes for " + what : ", and " + name + " for " + what;
        all.steps.push_back({int(k), m, prey});
        all.squares |= prey | square_bb(m.to());
    }
    // One piece alone is no plan, and what only comes later mostly never comes.
    if (all.steps.size() < 2 || all.steps[0].index > 2) return std::nullopt;
    all.moves.assign(line.begin(), line.begin() + all.steps.back().index + 1);
    all.text = text + ".";
    return all;
}

std::optional<RookForTwo> rook_for_two(const Board& b) {
    const auto n = [&](PieceType t) { return std::popcount(b.pieces(WHITE, t)) - std::popcount(b.pieces(BLACK, t)); };
    const int rooks = n(ROOK), minors = n(KNIGHT) + n(BISHOP);
    if (n(QUEEN) || std::abs(rooks) != 1 || minors != -2 * rooks) return std::nullopt;
    return RookForTwo{rooks > 0 ? WHITE : BLACK, rooks > 0 ? n(PAWN) : -n(PAWN)};
}
std::string worth_text(const RookForTwo& r) {
    if (r.pawns <= 1) return "two pieces are usually worth more than that";
    if (r.pawns == 2) return "by itself that's about even";
    return "by itself that favors the rook";
}
RookForTwoWords rook_for_two_words(const Board& b, const std::vector<Move>& line, const RookForTwo& r, const std::vector<SwapStudent::Tried>& tried) {
    RookForTwoWords w;
    const Color us = b.side_to_move(), them = opposite(us);
    const bool mine = r.rook == us;
    const std::string they = name_of(them);
    const auto gain = [&](PieceType t) -> std::optional<double> {
        for (const auto& x : tried) if (x.own == t && x.theirs == t) return x.gain;
        return std::nullopt;
    };
    // The line trades them?
    const auto trades = [&](PieceType t) -> int {
        Board now = b;
        for (std::size_t i = 0; i + 1 < line.size() && i < 10; ++i) {
            if (line[i].is_capture() && type_of(now.piece_on(line[i].from())) == t && line[i].flag() != EP_CAPTURE && type_of(now.piece_on(line[i].to())) == t && line[i + 1].to() == line[i].to()) return int(i);
            now.make_move(line[i]);
        }
        return -1;
    };
    constexpr double NOTHING = 0.04;  // points
    const Color other = opposite(r.rook);
    const bool rooks = b.pieces(other, ROOK) != 0;
    const auto rook = gain(ROOK), queen = gain(QUEEN);
    w.name = mine ? "Your rook against two pieces" : "Your two pieces against the rook";
    w.good = true;
    bool little = false;
    if (mine) {
        if (rooks && rook && *rook >= NOTHING) w.text = "trade a pair of rooks if you can: then " + they + " has none left to stand up to yours.";
        else if (rooks && rook && *rook > -NOTHING / 4) w.text = "trading a pair of rooks changes little here.", little = true;  // (Each open file is worth about a third of a pawn to that side: 136 positions.)
        else if (!rooks) w.text = they + " has no rook left to stand up to yours: go for open files, and for pawns that only one piece protects.";
    } else {
        if (rooks && rook && *rook <= -NOTHING) w.text = "keep your rook on: without it, nothing of yours can stand up to " + they + "'s.";
        else if (!rooks) w.text = "attack one thing with both: a rook can protect it only once.";
    }
    if (queen && std::abs(*queen) < NOTHING && trades(QUEEN) >= 0) w.text = little ? "trading queens or a pair of rooks is fine, but it changes little here. Open files matter more." : w.text + (w.text.empty() ? "trading queens is fine: here that changes next to nothing." : " Trading queens is fine as well: here that changes next to nothing.");
    if (w.text.empty()) w.name.clear();
    return w;
}
