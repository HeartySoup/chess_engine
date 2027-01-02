#include "move_facts.h"

#include <algorithm>
#include <bit>

#include "king_danger.h"
#include "movegen.h"
#include "search.h"
#include "squares.h"
#include "words.h"

namespace {

constexpr int VALUE[] = {100, 300, 300, 500, 900, 10000};
int value_of(const Board& b, Square s) { return VALUE[int(type_of(b.piece_on(s)))]; }

Bitboard attacks_from(const Board& b, Square s) { return piece_attacks(b.piece_on(s), s, b.occupied()); }
int room(const Board& b, Square s) {
    const Color c = color_of(b.piece_on(s));
    return std::popcount(attacks_from(b, s) & ~b.pieces(c) & ~pawn_attacks_of(b, opposite(c)));
}
bool is_slider(PieceType t) { return t == BISHOP || t == ROOK || t == QUEEN; }

// The squares a move passes over.
Bitboard path_of(const Board& b, Move m) {
    if (type_of(b.piece_on(m.from())) == KNIGHT) return square_bb(m.to());
    return between_bb(m.from(), m.to()) | square_bb(m.to());
}

// Does `us` get back what it gave, by the end of the line?
bool comes_back(const Board& after, const std::vector<Move>& next, Color us, int gave) {
    const auto material = [us](const Board& b) {
        int sum = 0;
        for (PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN}) sum += VALUE[int(t)] * (std::popcount(b.pieces(us, t)) - std::popcount(b.pieces(opposite(us), t)));
        return sum;
    };
    Board b = after;
    const int before = material(b);
    for (std::size_t i = 0; i < next.size() && i < 8; ++i) b.make_move(next[i]);
    return material(b) - before > -gave / 2 - 100;
}

struct Pin { Square piece, behind, by; };
// Pieces of `c` that can't leave without losing the king or the queen behind them.
std::vector<Pin> pins_on(const Board& b, Color c) {
    std::vector<Pin> all;
    for (Bitboard sliders = b.pieces(opposite(c)); sliders;) {
        const Square s = pop_lsb(sliders);
        const PieceType t = type_of(b.piece_on(s));
        if (!is_slider(t)) continue;
        for (Bitboard targets = b.pieces(c, KING) | (t == QUEEN ? 0 : b.pieces(c, QUEEN)); targets;) {
            const Square target = pop_lsb(targets);
            const Bitboard between = between_bb(s, target) & b.occupied();
            if (std::popcount(between) != 1 || !(between & b.pieces(c))) continue;
            if (!(piece_attacks(b.piece_on(s), s, b.occupied() & ~between) & square_bb(target))) continue;
            const Square pinned = lsb(between);
            if (type_of(b.piece_on(pinned)) == PAWN) continue;
            // It could just take the attacker, or go on attacking along the line.
            if (attacks_from(b, pinned) & square_bb(s)) continue;
            all.push_back({pinned, target, s});
        }
    }
    return all;
}

}  // namespace

int exchange(const Board& b, Square s, Color by, Bitboard without) {
    // A piece that is pinned to its king can't take part, unless it stays on that line.
    for (const Color c : {WHITE, BLACK})
        for (Bitboard p = b.pinned_pieces(c); p;) { const Square q = pop_lsb(p); if (!(line_bb(b.king_square(c), q) & square_bb(s))) without |= square_bb(q); }
    return exchange_on_paper(b, s, by, without);
}

int exchange_on_paper(const Board& b, Square s, Color by, Bitboard without) {
    if (b.piece_on(s) == NO_PIECE) return 0;
    Bitboard occ = b.occupied();
    int gain[40], n = 0;
    int onSquare = value_of(b, s);
    Color side = by;
    while (true) {
        const Bitboard attackers = b.attackers_to(s, occ) & occ & b.pieces(side) & ~without;
        if (!attackers) break;
        Square from = NO_SQUARE;
        for (PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN, KING})
            if (const Bitboard of = attackers & b.pieces(side, t)) { from = lsb(of); break; }
        // The king can't take what is protected.
        if (type_of(b.piece_on(from)) == KING && (b.attackers_to(s, occ & ~square_bb(from)) & occ & ~square_bb(from) & ~without & b.pieces(opposite(side)))) break;
        gain[n] = onSquare - (n ? gain[n - 1] : 0);
        ++n;
        onSquare = value_of(b, from);
        occ &= ~square_bb(from);
        side = opposite(side);
        if (n == 40) break;
    }
    if (!n) return 0;
    // From the end: each side may stop before its next capture.
    for (int i = n - 1; i > 0; --i) gain[i - 1] = -std::max(-gain[i - 1], gain[i]);
    return std::max(0, gain[0]);
}

Bitboard loose_pieces(const Board& b, Color c) {
    Bitboard loose = 0;
    for (Bitboard p = b.pieces(c) & ~b.pieces(c, KING); p;) {
        const Square s = pop_lsb(p);
        if (exchange(b, s, opposite(c)) >= 90) loose |= square_bb(s);
    }
    return loose;
}

std::vector<MoveFact> move_facts(const Board& before, Move m, const std::vector<Move>& next, Move last) {
    std::vector<MoveFact> facts;
    const auto add = [&](MoveFact::Kind kind, double weight, std::string text, Bitboard squares) { facts.push_back({kind, weight, std::move(text), squares}); };
    const auto told = [&](MoveFact::Kind kind) { return std::any_of(facts.begin(), facts.end(), [&](const MoveFact& f) { return f.kind == kind; }); };
    const Color us = before.side_to_move(), them = opposite(us);
    const Square from = m.from(), to = m.to();
    const PieceType mover = type_of(before.piece_on(from));
    Board after = before;
    after.make_move(m);
    const PieceType now = type_of(after.piece_on(to));
    const std::string me = std::string("the ") + word_of(mover);
    const Move answer = next.empty() ? Move() : next[0];
    const bool takenBack = !answer.is_null() && answer.to() == to && answer.is_capture();

    // What it does at once.
    MoveList legal;
    generate_legal_moves(after, legal);
    if (after.in_check()) {
        if (legal.size() == 0) { add(MoveFact::MATE, 1000, "is checkmate", square_bb(after.king_square(them))); return facts; }
        add(MoveFact::CHECK, 25, "gives check", square_bb(after.king_square(them)));
    }
    if (m.is_promotion()) add(MoveFact::PROMOTES, 500, std::string("gets a new ") + word_of(now), square_bb(to));
    const bool back = !last.is_null() && last.is_capture() && last.to() == to && m.is_capture();
    if (m.is_capture()) {
        const Square at = m.flag() == EP_CAPTURE ? make_square(file_of(to), rank_of(from)) : to;
        const std::string victim = piece_on_text(before, at);
        const int won = exchange(before, at, us), worth = value_of(before, at);
        const PieceType v = type_of(before.piece_on(at));
        if (back && takenBack && v == QUEEN && mover == QUEEN) add(MoveFact::TRADES, 82, "trades queens", square_bb(to));
        else if (back) add(MoveFact::TAKES_BACK, 90, std::string("takes back the ") + word_of(v), square_bb(to));
        else if (takenBack && VALUE[int(mover)] == worth) add(MoveFact::TRADES, 82, v == mover ? std::string("trades ") + word_of(v) + "s" : std::string("trades ") + me + " for the " + victim, square_bb(to));
        else if (takenBack && worth > VALUE[int(mover)]) add(MoveFact::WINS, 200, "wins the " + victim + " for " + me, square_bb(to));
        else if (won >= 90) add(MoveFact::WINS, 100 + won / 5.0, "wins the " + victim, square_bb(to));
        else if (takenBack && !comes_back(after, next, us, VALUE[int(mover)] - worth)) add(MoveFact::TAKES, 100, "gives up " + me + " for the " + victim, square_bb(to));
        else if (won >= worth && !before.is_attacked(to, them)) add(MoveFact::WINS, 100 + worth / 5.0, "takes the " + victim + ", which nothing protected", square_bb(to));
        else add(MoveFact::TAKES, 80, "takes the " + victim, square_bb(to));
    }
    if (m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE) {
        add(MoveFact::CASTLES, 45, "brings the king to safety", square_bb(to));
        std::stable_sort(facts.begin(), facts.end(), [](const auto& a, const auto& b) { return a.weight > b.weight; });
        return facts;
    }

    // What could be taken now, and what no longer.
    const Bitboard theirLoose = loose_pieces(before, them), theirLooseNow = loose_pieces(after, them);
    Bitboard fresh = theirLooseNow & ~theirLoose & ~square_bb(to);
    Bitboard direct = 0;
    // (A piece that is taken back at once attacks nothing any more.)
    for (Bitboard t = takenBack ? 0 : fresh; t;) {
        const Square s = pop_lsb(t);
        if (attacks_from(after, to) & square_bb(s)) direct |= square_bb(s);
    }
    if (direct) {
        double most = 0;
        for (Bitboard t = direct; t;) most = std::max(most, double(value_of(after, pop_lsb(t))));
        add(MoveFact::ATTACKS, 50 + most / 12 + (std::popcount(direct) > 1 ? 40 : 0), "attacks " + the_pieces(after, direct), direct);
    }
    // A line opened by leaving: another piece attacks through the empty square.
    if (const Bitboard behind = fresh & ~direct) {
        Bitboard opened = 0;
        Square by = NO_SQUARE;
        for (Bitboard t = behind; t;) {
            const Square s = pop_lsb(t);
            for (Bitboard a = after.attackers_to(s) & after.pieces(us) & ~before.attackers_to(s); a;) {
                const Square w = pop_lsb(a);
                if (w != to && is_slider(type_of(after.piece_on(w)))) { by = w; opened |= square_bb(s); }
            }
        }
        if (opened && type_of(after.piece_on(by)) == QUEEN && (opened & after.pieces(them, QUEEN))) add(MoveFact::OFFERS_TRADE, 42, "opens the line between the queens", opened | square_bb(by));
        else if (opened) add(MoveFact::ATTACKS, 60, "opens the way for " + the_piece(after, by) + " to attack " + the_pieces(after, opened), opened | square_bb(by));
    }
    const Bitboard ourLoose = loose_pieces(before, us), ourLooseNow = loose_pieces(after, us);
    if ((ourLoose & square_bb(from)) && !(ourLooseNow & square_bb(to)) && !m.is_capture()) {
        const Bitboard attackers = before.attackers_to(from) & before.pieces(them);
        add(MoveFact::SAVES, 85, "gets " + me + " away from " + (attackers ? the_piece(before, lsb(attackers)) + ", which was attacking it" : "danger"), square_bb(to) | attackers);
    }
    if (Bitboard saved = ourLoose & ~ourLooseNow & ~square_bb(from)) {
        Bitboard protects = 0, blocked = 0;
        for (Bitboard t = saved; t;) {
            const Square s = pop_lsb(t);
            if (after.piece_on(s) != before.piece_on(s)) continue;
            if ((attacks_from(after, to) & square_bb(s)) && !(attacks_from(before, from) & square_bb(s))) protects |= square_bb(s);
            else if (before.attackers_to(s) & before.pieces(them) & ~after.attackers_to(s) & ~square_bb(to)) blocked |= square_bb(s);
        }
        if (protects) add(MoveFact::PROTECTS, 75, "protects " + the_pieces(after, protects) + ", which was under attack", protects);
        if (blocked) add(MoveFact::BLOCKS, 72, "blocks the attack on " + the_pieces(after, blocked), blocked | square_bb(to));
    }
    if (before.in_check() && !m.is_capture()) {
        if (mover == KING) add(MoveFact::SAVES, 26, "gets the king out of check", square_bb(to));
        else add(MoveFact::BLOCKS, 70, "blocks the check", square_bb(to));
    }

    // Pins.
    const std::vector<Pin> theirPins = pins_on(before, them), ourPins = pins_on(before, us), ourPinsNow = pins_on(after, us);
    for (const Pin& p : pins_on(after, them)) {
        const bool old = std::any_of(theirPins.begin(), theirPins.end(), [&](const Pin& o) { return o.piece == p.piece && o.behind == p.behind; });
        if (!old && p.by == to) add(MoveFact::PINS, 55, "pins the " + piece_on_text(after, p.piece) + " to the " + word_of(type_of(after.piece_on(p.behind))), square_bb(p.piece) | square_bb(p.behind));
    }
    for (const Pin& p : ourPins) {
        const bool still = std::any_of(ourPinsNow.begin(), ourPinsNow.end(), [&](const Pin& n) { return n.piece == p.piece; });
        if (!still && p.piece != from && before.piece_on(p.piece) == after.piece_on(p.piece) && !(m.is_capture() && to == p.by))
            add(MoveFact::UNPINS, 45, "frees the " + piece_on_text(after, p.piece) + " from the pin", square_bb(p.piece) | square_bb(p.by));
    }

    // Pawns.
    if (mover == PAWN && !m.is_promotion()) {
        const Bitboard hit = pawn_attacks(us, to) & after.pieces(them, PAWN);
        if (hit && !m.is_capture()) add(MoveFact::CHALLENGES, 48, "challenges the " + std::string(std::popcount(hit) > 1 ? "pawns on " : "pawn on ") + squares_text(hit), hit);
        if (is_passed(after, us, to)) add(MoveFact::PASSED_PAWN, 40 + 8 * relative_rank(us, to), relative_rank(us, to) >= 5 ? "brings the passed pawn close to becoming a queen" : "moves the passed pawn on", square_bb(to));
        else if (relative_rank(us, to) >= 4 && file_of(to) >= 2 && file_of(to) <= 5 && !m.is_capture() && !hit)
            add(MoveFact::SPACE, 34, "gains space, and takes " + squares_text(pawn_attacks(us, to)) + " away from " + name_of(them) + "'s pieces", square_bb(to) | pawn_attacks(us, to));
        // Squares that it guards now: whom does that keep out? Only where that hurts, in our half.
        Bitboard kept = 0, whom = 0;
        for (Bitboard t = pawn_attacks(us, to) & ~pawn_attacks_of(before, us) & ~after.occupied(); t;) {
            const Square s = pop_lsb(t);
            if (relative_rank(us, s) > 4 || relative_rank(us, s) < 2) continue;
            const Bitboard minors = after.attackers_to(s) & (after.pieces(them, KNIGHT) | after.pieces(them, BISHOP));
            if (minors && relative_rank(us, s) <= 3) {
                kept |= square_bb(s);
                whom |= minors;
            }
            // The pawn that wanted to go there.
            // It only wants to if another pawn can take back there.
            if (!(pawn_attacks(us, s) & after.pieces(them, PAWN))) continue;
            const int step = us == WHITE ? 8 : -8;
            const Square one = Square(s + step), two = Square(s + 2 * step);
            Square pawn = NO_SQUARE;
            if (after.piece_on(one) == make_piece(them, PAWN)) pawn = one;
            else if (after.piece_on(one) == NO_PIECE && relative_rank(them, two) == 1 && after.piece_on(two) == make_piece(them, PAWN)) pawn = two;
            if (pawn != NO_SQUARE && relative_rank(us, s) == 4 && !m.is_capture() && see_at_least(before, m, 0))
                add(MoveFact::HOLDS_BACK, 30, "makes it harder for " + name_of(them) + " to push the pawn on " + square_to_string(pawn) + " to " + square_to_string(s), square_bb(s) | square_bb(pawn));
        }
        if (kept) {
            std::vector<std::string> who;
            if (whom & after.pieces(KNIGHT)) who.push_back("knight");
            if (whom & after.pieces(BISHOP)) who.push_back("bishop");
            add(MoveFact::KEEPS_OUT, 33, "keeps " + name_of(them) + "'s " + listed(who) + " out of " + squares_text(kept), kept | whom);
        }
        // Can the king get off the back rank now?
        const Square k = after.king_square(us);
        const Bitboard home = us == WHITE ? RANK_1_BB : RANK_8_BB;
        if ((square_bb(k) & home) && (king_attacks(k) & square_bb(from)) && (after.pieces(them, ROOK) | after.pieces(them, QUEEN)) && !(king_attacks(k) & ~home & ~before.pieces(us)))
            add(MoveFact::ESCAPE_SQUARE, 22, "gives the king a square to escape to, so there's no mate on the back rank", square_bb(from));
    }

    // A pawn next to their king takes a square away from it: who guards that one?
    {
        Bitboard seen = 0;
        if (const std::string does = clamp_move(before, m, &seen); !does.empty()) add(MoveFact::KING_SQUARE, 47, does, seen);
    }

    // Lines for the own bishops, rooks and queen.
    for (Bitboard p = before.pieces(us) & ~square_bb(from); p;) {
        const Square s = pop_lsb(p);
        if (!is_slider(type_of(before.piece_on(s))) || after.piece_on(s) != before.piece_on(s)) continue;
        const int more = room(after, s) - room(before, s);
        // Along the back rank that only means something for the two rooks.
        const bool sideways = type_of(before.piece_on(s)) != BISHOP && rank_of(s) == rank_of(from) && relative_rank(us, s) == 0;
        if (sideways) {
            const Bitboard others = after.pieces(us, ROOK) & ~square_bb(s) & ~square_bb(to);
            if (type_of(before.piece_on(s)) == ROOK && (attacks_from(after, s) & others) && !(attacks_from(before, s) & others) && mover != ROOK && !told(MoveFact::CONNECTS))
                add(MoveFact::CONNECTS, 27, "connects the rooks", square_bb(s) | others);
        } else if (more >= 3 && (attacks_from(before, s) & square_bb(from)))
            add(MoveFact::OPENS, 24 + 2 * more, "opens a line for the " + piece_on_text(after, s), square_bb(s) | (attacks_from(after, s) & ~attacks_from(before, s)));
    }

    // Where the piece stands now.
    const Bitboard home = us == WHITE ? RANK_1_BB : RANK_8_BB;
    if (mover != PAWN && mover != KING) {
        if (!m.is_capture() && mover != KNIGHT && !takenBack) {
            for (Bitboard t = attacks_from(after, to) & after.pieces(them, mover) & ~attacks_from(before, from); t;) {
                const Square s = pop_lsb(t);
                if (after.is_attacked(to, us) && exchange(after, to, them) == 0 && !(direct & square_bb(s))) { add(MoveFact::OFFERS_TRADE, 42, std::string("offers to trade ") + word_of(mover) + "s", square_bb(s) | square_bb(to)); break; }
            }
        }
        if (takenBack && !m.is_capture() && VALUE[int(mover)] == VALUE[int(type_of(after.piece_on(answer.from())))])
            add(MoveFact::OFFERS_TRADE, 44, std::string("offers to trade ") + (type_of(after.piece_on(answer.from())) == mover ? std::string(word_of(mover)) + "s" : me + " for the " + piece_on_text(after, answer.from())), square_bb(to));
        if (mover == ROOK && file_of(from) != file_of(to)) {
            const Bitboard file = file_bb(file_of(to));
            if (!(file & after.pieces(PAWN))) add(MoveFact::OPEN_FILE, 40, "takes the open " + file_text(file_of(to)), file);
            else if (!(file & after.pieces(us, PAWN))) add(MoveFact::OPEN_FILE, 32, "puts the rook on the half-open " + file_text(file_of(to)) + ", against the pawn on " + squares_text(us == WHITE ? square_bb(lsb(file & after.pieces(PAWN))) : square_bb(Square(63 - std::countl_zero(file & after.pieces(PAWN))))), file);
        }
        if ((mover == KNIGHT || mover == BISHOP) && is_outpost(after, us, to) && relative_rank(us, to) >= 4 && !takenBack)
            add(MoveFact::OUTPOST, 50, "puts " + me + " where no pawn can ever chase it away", square_bb(to));
        if ((mover == KNIGHT || mover == BISHOP) && (square_bb(from) & home) && !(square_bb(to) & home) && before.game_phase() >= 18 && !m.is_capture())
            add(MoveFact::DEVELOPS, 26, "brings " + me + " into the game", square_bb(to));
        const int was = room(before, from), is = room(after, to);
        if (is >= was + 3 && !m.is_capture()) add(MoveFact::MORE_ROOM, 14 + (is - was), "gives " + me + " more to do: " + std::to_string(is) + " squares to go to instead of " + std::to_string(was), square_bb(to) | (attacks_from(after, to) & ~after.pieces(us)));
    }
    if (mover == KING && before.game_phase() <= 10 && !before.in_check() && !m.is_capture()) {
        const auto center = [](Square s) { return std::max(std::abs(2 * file_of(s) - 7), std::abs(2 * rank_of(s) - 7)); };
        if (center(to) < center(from) || relative_rank(us, to) > relative_rank(us, from)) add(MoveFact::ACTIVE_KING, 28, "brings the king closer to the action", square_bb(to));
    }

    // What it's good for later: the own moves that follow.
    Board b = after;
    bool sameOn = !m.is_capture() && !before.in_check() && !(ourLoose & square_bb(from));
    Square at = to;
    std::vector<Square> route;
    Board arrived;  // when it gets there
    for (std::size_t i = 0; i < next.size() && i < 6; ++i) {
        const Move n = next[i];
        if (i % 2 == 0) {  // theirs
            if (n.to() == at) sameOn = false;
            b.make_move(n);
            // Chased away or in check: then it isn't on its way, it has to go.
            if (b.in_check() || (sameOn && (loose_pieces(b, us) & square_bb(at)))) sameOn = false;
            continue;
        }
        const PieceType t = type_of(b.piece_on(n.from()));
        const bool castles = n.flag() == KING_CASTLE || n.flag() == QUEEN_CASTLE;
        if (n.from() == at && t == mover) {
            // The same piece goes on.
            if (sameOn && (mover == KNIGHT || mover == BISHOP || mover == KING) && !n.is_capture()) route.push_back(n.to()), arrived = b, arrived.make_move(n);
            else sameOn = false;
            at = n.to();
        } else if (i <= 3 && before.piece_on(n.from()) == b.piece_on(n.from())) {
            Bitboard path = castles ? between_bb(n.from(), n.flag() == KING_CASTLE ? Square(n.from() + 3) : Square(n.from() - 4)) : path_of(b, n);
            if (path & square_bb(from)) {
                if (castles) add(MoveFact::MAKES_ROOM, 40, "makes room for castling", square_bb(n.to()));
                else if (n.to() != to && (t != PAWN || file_of(n.from()) == file_of(from))) add(MoveFact::MAKES_ROOM, 46 - 4.0 * double(i), std::string("makes room for ") + the_piece(b, n.from()) + " to go to " + square_to_string(n.to()), square_bb(n.from()) | square_bb(n.to()));
            } else if (!castles && !n.is_capture() && (attacks_from(after, to) & square_bb(n.to())) && !(before.piece_on(from) != NO_PIECE && (attacks_from(before, from) & square_bb(n.to()))) &&
                       (before.attackers_to(n.to()) & before.pieces(them)) && mover != KING) {
                add(MoveFact::SUPPORTS, 47 - 4.0 * double(i), "supports " + the_piece(b, n.from()) + " going to " + square_to_string(n.to()), square_bb(n.from()) | square_bb(n.to()));
            }
        }
        b.make_move(n);
    }
    const auto far = [](Square x, Square y) { return std::max(std::abs(file_of(x) - file_of(y)), std::abs(rank_of(x) - rank_of(y))); };
    // (A minor piece that goes back later had no such idea.)
    if (!route.empty() && route.back() != to && (mover == KING || relative_rank(us, route.back()) >= relative_rank(us, to)) && far(from, route.back()) >= 2 && (mover == KNIGHT || route.size() == 1)) {
        std::string text = "is on the way to " + square_to_string(route.back());
        if (route.size() > 1) text += " (by way of " + square_to_string(route[0]) + ")";
        if (const std::string there = arrival_text(before, arrived, route.back()); !there.empty()) text += ", " + there;
        add(MoveFact::ON_ITS_WAY, 43, text, square_bb(route.back()));
    }
    std::stable_sort(facts.begin(), facts.end(), [](const auto& a, const auto& b) { return a.weight > b.weight; });
    return facts;
}

std::string arrival_text(const Board& now, const Board& there, Square s) {
    const Piece piece = there.piece_on(s);
    if (piece == NO_PIECE) return "";
    const Color us = color_of(piece), them = opposite(us);
    const PieceType mover = type_of(piece);
    if ((mover == KNIGHT || mover == BISHOP) && is_outpost(there, us, s)) return "where no pawn can chase it away";
    const auto guards = [&](Square t) { return std::popcount(there.attackers_to(t) & there.pieces(them)); };
    Square best = NO_SQUARE;
    int most = 0;
    for (Bitboard p = attacks_from(there, s) & there.pieces(them) & ~there.pieces(them, KING); p;) {
        const Square t = pop_lsb(p);
        const int prey = VALUE[int(type_of(there.piece_on(t)))];
        if (prey <= VALUE[int(mover)] && guards(t)) continue;  // protected well enough
        if (now.piece_on(t) != there.piece_on(t)) continue;    // it isn't there yet: nobody could follow that
        if (prey > most) most = prey, best = t;
    }
    if (best != NO_SQUARE) return "where it attacks the " + piece_on_text(there, best);
    const Bitboard near_ = attacks_from(there, s) & king_attacks(there.king_square(them));
    if (mover != KING && mover != PAWN && std::popcount(near_) >= 2 && now.king_square(them) == there.king_square(them)) return "where it aims at " + squares_text(near_) + ", next to " + name_of(them) + "'s king";
    return "";
}

std::vector<SmallFact> small_facts(const Board& before, Move m) {
    std::vector<SmallFact> all;
    const Color us = before.side_to_move(), them = opposite(us);
    const Square from = m.from(), to = m.to();
    const PieceType mover = type_of(before.piece_on(from));
    if (m.is_capture() || m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE || m.is_promotion() || before.in_check()) return all;
    Board after = before;
    after.make_move(m);
    const std::string me = word_of(mover), they = name_of(them);
    const Bitboard was = attacks_from(before, from), is = attacks_from(after, to);
    const auto add = [&](SmallFact::Kind kind, const std::string& text, Bitboard squares) { all.push_back({kind, text, squares}); };
    const auto times = [](const Board& b, Square s, Color c) { return std::popcount(b.attackers_to(s) & b.pieces(c)); };

    // One more protector for something that needs it.
    for (Bitboard p = is & ~was & after.pieces(us) & ~after.pieces(us, KING); p;) {
        const Square s = pop_lsb(p);
        const int attackers = times(before, s, them);
        if (!attackers || times(before, s, us) > attackers) continue;
        add(SmallFact::GUARDS, "protects the " + piece_on_text(after, s) + (times(before, s, us) ? " once more" : ""), square_bb(s));
        break;
    }
    const Square king = after.king_square(them);
    const Bitboard ring = king_attacks(king) | square_bb(king);
    if (mover != KING && mover != PAWN && std::popcount(is & ring) >= std::max(2, std::popcount(was & ring) + 2))
        add(SmallFact::AT_KING, "aims the " + me + " at " + squares_text(is & king_attacks(king) & ~after.pieces(us)) + ", next to " + they + "'s king", is & ring);
    for (Bitboard p = is & ~was & after.pieces(them) & ~after.pieces(them, KING); p;) {
        const Square s = pop_lsb(p);
        if (times(after, s, us) < times(after, s, them)) continue;
        add(SmallFact::PRESSES, "puts pressure on the " + piece_on_text(after, s), square_bb(s));
        break;
    }
    if (is_slider(mover)) {
        // Behind one piece there's a bigger one.
        const Bitboard big = after.pieces(them, KING) | (mover == QUEEN ? 0 : after.pieces(them, QUEEN));
        for (Bitboard p = big; p;) {
            const Square s = pop_lsb(p);
            if (!(piece_attacks(after.piece_on(to), to, 0) & square_bb(s)) || (piece_attacks(before.piece_on(from), from, 0) & square_bb(s))) continue;
            const Bitboard way = between_bb(to, s) & after.occupied();
            if (std::popcount(way) != 1) continue;
            add(SmallFact::FACES, "puts the " + me + " on the same line as " + they + "'s " + word_of(type_of(after.piece_on(s))), square_bb(s) | between_bb(to, s));
            break;
        }
    }
    if (mover != PAWN && mover != KING) {
        const int had = room(before, from), has = room(after, to);
        if (has >= had + 4) add(SmallFact::ROOM, "gives the " + me + " more to do: " + std::to_string(has) + " squares to go to instead of " + std::to_string(had), is & ~after.pieces(us));
    }
    if (mover == KNIGHT || mover == BISHOP || mover == PAWN) {
        const Bitboard center = (RANK_1_BB << 24 | RANK_1_BB << 32) & (file_bb(3) | file_bb(4));
        const Bitboard now = is & center;
        if (std::popcount(now) == 2 && std::popcount(was & center) == 0) add(SmallFact::CENTER, "takes control of " + squares_text(now) + " in the center", now);
    }
    if (const Bitboard center = (RANK_1_BB << 24 | RANK_1_BB << 32) & (file_bb(3) | file_bb(4)); mover == PAWN && (center & square_bb(to)))
        add(SmallFact::STAKES, "puts a pawn in the center, where it covers " + squares_text(is), is | square_bb(to));
    // Another piece sees more.
    for (Bitboard p = after.pieces(us) & ~square_bb(to); p;) {
        const Square s = pop_lsb(p);
        if (!is_slider(type_of(after.piece_on(s))) || !(attacks_from(before, s) & square_bb(from)) || room(after, s) < room(before, s) + 3) continue;
        const bool rank = rank_of(s) == rank_of(from), file = file_of(s) == file_of(from);
        add(SmallFact::FREES, std::string(rank ? relative_rank(us, s) == 0 ? "clears the back rank" : "clears the rank" : file ? "opens the file" : "opens the diagonal") + " for the " + piece_on_text(after, s), attacks_from(after, s) & ~after.pieces(us));
        break;
    }
    std::stable_sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.kind < b.kind; });
    return all;
}
