#include "key_target.h"

#include <bit>
#include <cstdlib>

#include "bitboard.h"
#include "move_facts.h"
#include "movegen.h"
#include "setup.h"
#include "squares.h"
#include "words.h"

namespace {
constexpr int VALUE[] = {1, 3, 3, 5, 9, 0};
constexpr std::size_t FAR = 14;  // so many half moves of the line are looked at

int many(Bitboard b) { return std::popcount(b); }
Bitboard hits(const Board& b, Square s) { return piece_attacks(b.piece_on(s), s, b.occupied()); }
int material(const Board& b, Color us) {
    int all = 0;
    for (Bitboard p = b.occupied(); p;) { const Square s = pop_lsb(p); all += (color_of(b.piece_on(s)) == us ? 1 : -1) * VALUE[type_of(b.piece_on(s))]; }
    return all;
}
std::optional<Board> changed(const Board& b, Color toMove, Square add = NO_SQUARE, Piece what = NO_PIECE) {
    Setup x = setup_of(b);
    if (add != NO_SQUARE) x.squares[add] = what;
    if (toMove != x.sideToMove || add != NO_SQUARE) x.epSquare = NO_SQUARE;
    x.sideToMove = toMove, x.castling &= castling_possible(x);
    Board o;
    if (!o.set_fen(setup_fen(x))) return std::nullopt;
    return o;
}
// The pieces of the side to move that would look at `s` after one quiet move, without
// being lost there. The king doesn't count.
std::vector<KeyTarget::Way> ways_to(const Board& b, Square s) {
    std::vector<KeyTarget::Way> all;
    MoveList legal;
    generate_legal_moves(b, legal);
    for (const Move m : legal) {
        const PieceType type = type_of(b.piece_on(m.from()));
        if (type == KING || type == PAWN || m.is_capture() || m.to() == s || (hits(b, m.from()) & square_bb(s))) continue;
        if (std::any_of(all.begin(), all.end(), [&](const auto& w) { return w.from == m.from(); })) continue;
        Board then = b;
        then.make_move(m);
        if ((hits(then, m.to()) & square_bb(s)) && exchange(then, m.to(), then.side_to_move()) <= 0) all.push_back({m.from(), m});
    }
    return all;
}
// Where a pawn would guard it.
std::vector<Square> guards_of(const Board& b, Color owner, Square s) {
    std::vector<Square> all;
    for (const int side : {-1, 1}) {
        const int f = file_of(s) + side, q = int(s) + (owner == WHITE ? -8 : 8) + side;
        if (f >= 0 && f < 8 && q >= 8 && q < 56 && b.piece_on(Square(q)) == NO_PIECE) all.push_back(Square(q));
    }
    return all;
}
}  // namespace

int KeyTarget::balance() const { return many(attackers) + int(join.size()) - many(guards) - int(help.size()); }

std::vector<KeyTarget> targets_of(const Board& b, Color side) {
    std::vector<KeyTarget> all;
    if (b.in_check()) return all;
    const Color owner = opposite(side);
    const auto ours = changed(b, side), theirs = changed(b, owner);
    if (!ours || !theirs) return all;
    const Square king = b.king_square(owner);
    for (Bitboard p = b.pieces(owner, PAWN); p;) {
        KeyTarget t;
        t.square = pop_lsb(p), t.side = side;
        const Bitboard to = b.attackers_to(t.square);
        t.attackers = to & b.pieces(side), t.guards = to & b.pieces(owner);
        if (t.guards & b.pieces(PAWN)) continue;
        t.never = true;
        for (Bitboard q = b.pieces(owner, PAWN); q;) {
            const Square s = pop_lsb(q);
            if (std::abs(file_of(s) - file_of(t.square)) == 1 && relative_rank(owner, s) < relative_rank(owner, t.square)) t.never = false;
        }
        t.cover = std::abs(file_of(king) - file_of(t.square)) <= 1 && std::abs(rank_of(king) - rank_of(t.square)) <= 2 && relative_rank(owner, t.square) > relative_rank(owner, king);
        t.king = !(t.guards & b.pieces(KING)) && (king_attacks(t.square) & king_attacks(king) & ~b.pieces(owner));
        t.join = ways_to(*ours, t.square), t.help = ways_to(*theirs, t.square);
        all.push_back(std::move(t));
    }
    return all;
}

TargetInLine in_line(const Board& b, const KeyTarget& t, const std::vector<Move>& line) {
    TargetInLine all;
    Board now = b;
    Square at = t.square;
    const int before = material(b, t.side);
    for (std::size_t i = 0; i < line.size() && i < FAR; ++i) {
        const Move m = line[i];
        const bool mine = now.side_to_move() == t.side, saw = mine && (hits(now, m.from()) & square_bb(at));
        if (mine && m.to() == at && m.is_capture()) {
            all.taken = int(i);
            now.make_move(m);
            if (i + 1 < line.size()) now.make_move(line[i + 1]);
            all.won = material(now, t.side) > before;
            break;
        }
        if (!mine && m.from() == at) at = m.to();
        now.make_move(m);
        if (mine && !saw && (hits(now, m.to()) & square_bb(at))) all.hits.push_back({int(i), m});
    }
    return all;
}

bool is_told(const Board& start, const KeyTarget& t, const std::vector<Move>& line) {
    const TargetInLine l = in_line(start, t, line);
    return l.taken >= 0 || !l.hits.empty();
}

std::vector<KeyTarget> told_targets(const Board& start, const std::vector<KeyTarget>& all, const std::vector<Move>& line) {
    std::vector<KeyTarget> told;
    for (const KeyTarget& t : all) if (is_told(start, t, line)) told.push_back(t);
    std::stable_partition(told.begin(), told.end(), [&](const KeyTarget& t) { return in_line(start, t, line).taken >= 0; });
    return told;
}

TargetWords target_words(const Board& b, const KeyTarget& t, const std::vector<Move>& line) {
    TargetWords w;
    const Color us = b.side_to_move();
    const bool mine = t.side == us;
    const std::string at = square_to_string(t.square), they = name_of(opposite(us));
    w.name = mine ? "Key target: the pawn on " + at : "Your weak point: the pawn on " + at;
    w.squares = square_bb(t.square);
    // Who protects it.
    if (!t.guards) w.why = "nothing protects it";
    else if (many(t.guards) == 1) w.why = "only the " + (t.guards & b.pieces(KING) ? std::string("king") : piece_on_text(b, lsb(t.guards))) + " protects it";
    else {
        std::vector<std::string> names;
        for (Bitboard g = t.guards; g;) { const Square s = pop_lsb(g); names.push_back(type_of(b.piece_on(s)) == KING ? std::string("king") : piece_on_text(b, s)); }
        w.why = "the " + listed(names) + " have to protect it";
    }
    // (The best a strong player can say of a target: nobody can come to help.)
    if (t.never && t.king && t.help.empty()) w.why += t.guards ? ", and only the king can still come to help" : ", and only the king can come to help";
    else if (t.never && t.help.empty()) w.why += ", and nobody can come to help";
    else if (t.never) w.why += ", and no pawn ever can";
    // Who can go for it.
    std::vector<std::string> can;
    for (Bitboard a = t.attackers; a;) can.push_back(piece_on_text(b, pop_lsb(a)));
    const std::size_t there = can.size();
    for (const auto& j : t.join) can.push_back(piece_on_text(b, j.from));
    if (can.size() >= 2 && int(can.size()) > many(t.guards) + int(t.help.size())) {
        const std::string whose = mine ? "Your " : they + "'s ";
        w.why += ". " + whose + listed(can) + (there == can.size() ? (can.size() == 2 ? " both" : " all") + std::string(" attack it") : (can.size() == 2 ? " can both" : " can all") + std::string(" go for it"));
        for (const auto& j : t.join) w.squares |= square_bb(j.from);
        w.squares |= t.attackers;
    }
    // What the test said.
    w.why += ".";
    w.proof = "With a pawn on " + square_to_string(t.guard) + " to guard it, " + (t.gain >= 0.6 * t.lead ? "most of " : "a good part of ") + (mine ? "your" : they + "'s") + " lead would be gone.";
    // What the line does.
    const TargetInLine l = in_line(b, t, line);
    const auto told = [&](int i) {
        Board x = b;
        for (int k = 0; k < i; ++k) x.make_move(line[std::size_t(k)]);
        return "**" + move_text(x, line[std::size_t(i)]) + "**";
    };
    if (!mine) return w;
    if (!l.hits.empty() && l.hits[0].first <= 2) {
        w.how = told(l.hits[0].first) + (l.hits[0].first ? " goes for it" : " goes straight for it");
        w.first = l.hits[0].first == 0;
        if (l.taken > 0 && l.won) w.how += ", and " + told(l.taken) + " wins it";
        else if (l.hits.size() > 1 && l.hits[1].first <= 6) w.how += ", and " + told(l.hits[1].first) + " joins in";
        w.how += ".";
    } else if (l.taken == 0) w.how = told(0) + " takes it.", w.first = true;
    else if (l.taken > 0 && l.won) w.how = told(l.taken) + " wins it.";
    if (!w.how.empty()) w.moves.assign(line.begin(), line.begin() + std::max(l.won ? l.taken : 0, l.hits.empty() ? 0 : l.hits[0].first) + 1);
    return w;
}

std::optional<TargetPlan> target_plan(const Board& b, const KeyTarget& t, const std::vector<Move>& line) {
    if (t.side != b.side_to_move()) return std::nullopt;
    const Color owner = opposite(t.side);
    const TargetInLine l = in_line(b, t, line);
    if (l.hits.empty() || l.hits[0].first > 4) return std::nullopt;  // (what is just taken is no plan)
    TargetPlan p;
    const std::string at = square_to_string(t.square), they = name_of(owner);
    const auto told = [&](int i) {
        Board x = b;
        for (int k = 0; k < i; ++k) x.make_move(line[std::size_t(k)]);
        return "**" + move_text(x, line[std::size_t(i)]) + "**";
    };
    p.squares = square_bb(t.square);
    p.goal = (l.won ? "Win the pawn on " : "Go for the pawn on ") + at + ". " + told(l.hits[0].first) + " attacks it";
    int last = l.hits[0].first;
    Bitboard used = square_bb(l.hits[0].second.from());
    // (Every move once: the one that takes it may be one that came closer before.)
    for (std::size_t i = 1; i < l.hits.size() && i < 3 && l.hits[i].first <= 8; ++i) p.goal += (i + 1 < l.hits.size() && i < 2 && l.hits[i + 1].first <= 8) || (l.won && l.taken > 0) ? ", " + told(l.hits[i].first) + " joins in" : " and " + told(l.hits[i].first) + " joins in", last = l.hits[i].first, used |= square_bb(l.hits[i].second.from());
    if (l.won && l.taken > 0) p.goal += ", and " + told(l.taken) + " takes it", last = std::max(last, l.taken);
    p.goal += ".";
    // Who else could.
    std::vector<std::string> more;
    for (const auto& j : t.join) if (!(square_bb(j.from) & used) && more.size() < 2) more.push_back(piece_on_text(b, j.from) + " (by way of " + square_to_string(j.move.to()) + ")");
    if (!more.empty()) p.goal += " Your " + listed(more) + " can join.";
    p.moves.assign(line.begin(), line.begin() + last + 1);
    p.why = target_words(b, t, line).proof;
    // What changes without it.
    const int f = file_of(t.square);
    std::vector<std::string> all;
    if (t.cover) {
        const bool alone = !(b.pieces(owner, PAWN) & file_bb(f) & ~square_bb(t.square));
        all.push_back(alone ? "nothing covers " + they + "'s king on the " + file_text(f) + " any more" : they + "'s king has one pawn less in front of it");
    }
    Bitboard freed = pawn_attacks(owner, t.square) & ~b.pieces(t.side) & ~b.pieces(owner);
    for (Bitboard q = freed; q;) {
        const Square s = pop_lsb(q);
        // (Only what no other pawn covers.)
        if (std::popcount(pawn_attacks(t.side, s) & b.pieces(owner, PAWN)) > 1) freed &= ~square_bb(s);
    }
    if (freed) all.push_back("your pieces can use " + squares_text(freed));
    if (!all.empty()) p.gain = "With it gone, " + listed(all) + ".";
    return p;
}

TargetFinder::TargetFinder(const Board& b) : start(b), wanted(b) {
    try { study(); finished = true; } catch (const Missing&) {}
}
void TargetFinder::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    const LineScore s = lines.empty() ? LineScore{} : lines[0].score;
    answers[wanted.fen() + "|" + std::to_string(size)] = s.mateIn ? (s.mateIn > 0 ? 3000 : -3000) : s.cp;
    try { study(); finished = true; } catch (const Missing&) {}
}
int TargetFinder::ask(const Board& at, int nodes) {
    const auto it = answers.find(at.fen() + "|" + std::to_string(nodes));
    if (it != answers.end()) return it->second;
    wanted = at, size = nodes;
    throw Missing{};
}
void TargetFinder::study() {
    found.clear();
    if (start.in_check()) return;
    MoveList legal;
    generate_legal_moves(start, legal);
    if (!legal.size()) return;
    const Color us = start.side_to_move();
    const int now = ask(start, LOOK);
    if (std::abs(now) > DECIDED) return;
    for (const Color side : {us, opposite(us)}) {
        if ((side == us ? now : -now) < BETTER) continue;
        const std::vector<KeyTarget> all = targets_of(start, side);
        const Color owner = opposite(side);
        if (all.empty() || many(start.pieces(owner, PAWN)) >= 8) continue;
        // What a pawn more for them on `s` costs the side that goes for it.
        const auto costs = [&](Square s, int nodes) -> std::optional<int> {
            const auto with = changed(start, us, s, make_piece(owner, PAWN));
            if (!with || with->in_check()) return std::nullopt;
            return (side == us ? 1 : -1) * (ask(start, nodes) - ask(*with, nodes));
        };
        // Elsewhere: one on each file, at home if there is room.
        std::vector<Square> places;
        for (int f = 0; f < 8; ++f)
            for (const int r : {1, 2}) {
                const Square q = Square(f + 8 * (owner == WHITE ? r : 7 - r));
                const bool guards = std::any_of(all.begin(), all.end(), [&](const KeyTarget& t) { const auto g = guards_of(start, owner, t.square); return std::find(g.begin(), g.end(), q) != g.end(); });
                if (start.piece_on(q) == NO_PIECE && !guards) { places.push_back(q); break; }
            }
        const auto elsewhere = [&](int nodes) -> std::optional<int> {
            std::vector<int> each;
            for (const Square q : places) if (const auto c = costs(q, nodes)) each.push_back(*c);
            if (each.size() < 3) return std::nullopt;
            std::sort(each.begin(), each.end());
            return each[each.size() / 2];
        };
        const auto usual = elsewhere(LOOK);
        if (!usual) continue;
        std::vector<KeyTarget> best;
        for (KeyTarget t : all) {
            std::optional<int> least;
            for (const Square q : guards_of(start, owner, t.square))
                if (const auto c = costs(q, LOOK); c && (!least || *c < *least)) least = c, t.guard = q;
            if (!least) continue;
            t.gain = *least - *usual;
            if (t.gain >= GAIN) best.push_back(t);
        }
        std::stable_sort(best.begin(), best.end(), [](const KeyTarget& x, const KeyTarget& y) { return x.gain > y.gain; });
        if (int(best.size()) > MOST) best.resize(MOST);
        // And again with a longer look.
        for (KeyTarget& t : best) {
            const auto again = costs(t.guard, SURE), others = elsewhere(SURE / 2);
            if (!again || !others || *again - *others < GAIN) continue;
            t.gain = std::min(t.gain, *again - *others);
            // A small one is harder to believe: a third look.
            if (t.gain < CLEAR) {
                const auto third = costs(t.guard, LONG), rest = elsewhere(LONG / 2);
                if (!third || !rest || *third - *rest < GAIN) continue;
                t.gain = std::min(t.gain, *third - *rest);
            }
            t.lead = (side == us ? 1 : -1) * ask(start, SURE);
            found.push_back(t);
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const KeyTarget& x, const KeyTarget& y) { return x.gain > y.gain; });
}
