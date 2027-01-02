#include "sacrifice.h"
#include "board_labels.h"
#include "king_view.h"

#include <algorithm>
#include <bit>
#include <cstdlib>

#include "line_words.h"
#include "move_facts.h"
#include "movegen.h"
#include "squares.h"
#include "words.h"

namespace {

bool starts(const std::string& s, const char* with) { return s.rfind(with, 0) == 0; }
int worth(PieceType t) {
    constexpr int VALUE[] = {100, 300, 300, 500, 900, 0};
    return VALUE[int(t)];
}
int balance(const Board& b, Color us) {
    int sum = 0;
    for (PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN}) sum += worth(t) * (std::popcount(b.pieces(us, t)) - std::popcount(b.pieces(opposite(us), t)));
    return sum;
}
std::string some(int n, PieceType t) {
    constexpr const char* NUMBERS[] = {"no", "a", "two", "three", "four", "five", "six", "seven", "eight"};
    return std::string(NUMBERS[std::min(n, 8)]) + " " + word_of(t) + (n > 1 ? "s" : "");
}
// "a bishop for two pawns": what `c` has less at the end, for what the other
// side has less. Equal trades don't count, nor does a bishop for a knight.
std::string deal_text(const Board& was, const Board& is, Color c) {
    int net[5];
    for (PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN})
        net[int(t)] = std::popcount(was.pieces(c, t)) - std::popcount(is.pieces(c, t)) - std::popcount(was.pieces(opposite(c), t)) + std::popcount(is.pieces(opposite(c), t));
    for (int t : {KNIGHT, BISHOP}) {
        const int other = t == KNIGHT ? BISHOP : KNIGHT, both = std::min(std::max(net[t], 0), std::max(-net[other], 0));
        net[t] -= both, net[other] += both;
    }
    std::vector<std::string> gave, got;
    bool piece = false;
    for (PieceType t : {QUEEN, ROOK, BISHOP, KNIGHT, PAWN}) {
        if (net[int(t)] > 0) gave.push_back(some(net[int(t)], t)), piece = piece || t != PAWN;
        if (net[int(t)] < 0) got.push_back(some(-net[int(t)], t));
    }
    return !piece ? "" : listed(gave) + (got.empty() ? "" : " for " + listed(got));
}
std::string bold(const Board& at, const std::vector<Move>& line, std::size_t first, std::size_t end) {
    return "**" + line_to_san(at, {line.begin() + first, line.begin() + end}) + "**";
}
// "queen on h6, knight on g3 and bishop on b3"
std::string all_on(const Board& b, Bitboard pieces) {
    std::vector<std::string> all;
    for (PieceType t : {QUEEN, ROOK, BISHOP, KNIGHT})
        for (Bitboard p = pieces & (b.pieces(WHITE, t) | b.pieces(BLACK, t)); p;) all.push_back(piece_on_text(b, pop_lsb(p)));
    return listed(all);
}

// The pawns that a king hides behind: on its file and the ones next to it, one
// or two steps ahead.
Bitboard cover(const Board& b, Color c, Square king) {
    Bitboard near = 0;
    const int f = file_of(king), r = relative_rank(c, king);
    for (Bitboard p = b.pieces(c, PAWN); p;) {
        const Square s = pop_lsb(p);
        const int up = relative_rank(c, s) - r;
        if (std::abs(file_of(s) - f) <= 1 && up >= 1 && up <= 2) near |= square_bb(s);
    }
    return near;
}
// Pieces of `c` (no pawns, no king) that are close to `king`: they reach a square
// next to it, or stand two steps away, or see much of the squares around it.
Bitboard close_to(const Board& b, Color c, Square king) {
    Bitboard found = 0, zone = 0;
    const Bitboard ring = king_attacks(king) | square_bb(king);
    for (Bitboard a = ring; a;) zone |= king_attacks(pop_lsb(a));
    for (Bitboard p = b.pieces(c) & ~b.pieces(c, PAWN) & ~b.pieces(c, KING); p;) {
        const Square s = pop_lsb(p);
        const Bitboard sees = piece_attacks(b.piece_on(s), s, b.occupied());
        if ((sees & ring) || (zone & square_bb(s)) || std::popcount(sees & zone) >= 3) found |= square_bb(s);
    }
    return found;
}
int reach(const Board& b, Color c) {
    int n = 0;
    for (Bitboard p = b.pieces(c) & ~b.pieces(c, PAWN) & ~b.pieces(c, KING); p;) {
        const Square s = pop_lsb(p);
        n += std::popcount(piece_attacks(b.piece_on(s), s, b.occupied()) & ~b.pieces(c));
    }
    return n;
}

}  // namespace

std::vector<Move> takers(const Board& b, Square at) {
    MoveList legal;
    generate_legal_moves(b, legal);
    std::vector<Move> all;
    for (Move m : legal) if (m.to() == at && m.is_capture() && m.flag() != EP_CAPTURE) all.push_back(m);
    const auto price = [&](Move m) { const int v = worth(type_of(b.piece_on(m.from()))); return v ? v : 10000; };  // the king last
    std::stable_sort(all.begin(), all.end(), [&](Move x, Move y) { return price(x) < price(y); });
    return all;
}

bool gives_up(const Board& b, Move m) {
    if (m.is_promotion()) return false;
    const int takes = m.flag() == EP_CAPTURE ? 100 : m.is_capture() ? worth(type_of(b.piece_on(m.to()))) : 0;
    const Board after = played(b, {m});
    // A bishop for two pawns is one. A pawn has to be left for nothing, and with
    // something else on top: else every gambit would be one.
    return exchange(after, m.to(), after.side_to_move()) - takes >= (type_of(b.piece_on(m.from())) == PAWN ? 150 : 100);
}

std::string route_text(const Board& b, const std::vector<Move>& line) {
    const std::vector<Move> whole = to_quiet_end(b, line);
    const Color us = b.side_to_move();
    std::vector<int> has;
    Board at = b;
    for (Move m : whole) at.make_move(m), has.push_back(balance(at, us) - balance(b, us));
    if (has.empty()) return "";
    // The first own move after which all of it is there, and stays.
    for (std::size_t i = 0; i < whole.size(); i += 2) {
        if (has[i] < has.back()) continue;
        bool stays = true;
        for (std::size_t j = i; j < has.size(); ++j) stays = stays && has[j] >= has.back();
        if (!stays) continue;
        return i == 0 || i > 4 ? "" : bold(played(b, {whole[0]}), whole, 1, i + 1);
    }
    return "";
}

Sacrifice sacrifice_of(const Board& b, const std::vector<Move>& line, LineScore score) {
    Sacrifice s;
    const Color giver = b.side_to_move(), taker = opposite(giver);
    const std::string gives = name_of(giver), takes = name_of(taker);
    // The price: until nobody takes at once any more.
    std::size_t paid = 2;
    Board at = played(b, {line[0], line[1]});
    while (paid < line.size() && line[paid].is_capture()) at.make_move(line[paid++]);
    // (Counted when it's cheapest: after the whole exchange it may be even.)
    s.price = deal_text(b, at, giver);
    s.squares = square_bb(line[0].to());
    if (balance(at, giver) - balance(b, giver) > -100) s.price = deal_text(b, played(b, {line[0], line[1]}), giver);
    const Board first = played(b, {line[0]});

    if (score.mateIn > 0) {
        s.why = Sacrifice::MATE;
        const std::size_t shown = std::min<std::size_t>(line.size(), score.mateIn <= 2 ? 2 * score.mateIn + 1 : 3);
        s.reason = " Taking it loses to a mating attack: " + bold(first, line, 1, shown) + (score.mateIn <= 2 ? "." : ", and it's checkmate in " + std::to_string(score.mateIn - 1) + " more.");
        s.lesson = "Checkmate ends the game, so it doesn't matter how much it costs.";
        return s;
    }

    // One check after the other, and it's even: then nobody gets anywhere.
    if (std::abs(score.cp) <= 10 && line.size() >= 7) {
        std::size_t checks = 2;
        for (std::size_t i = 2; i < line.size() && checks == i; i += 2)
            if (played(b, {line.begin(), line.begin() + i + 1}).in_check()) checks = i + 2;
        if (checks >= 8) {
            s.reason = " But then come the checks, and they don't stop: " + bold(first, line, 1, 7) + ". That's a draw by repetition.";
            s.lesson = "Checking forever saves many games that would be lost otherwise.";
            return s;
        }
    }

    // Does it come back?
    const std::vector<Move> whole = to_quiet_end(b, {line.begin(), line.begin() + std::min<std::size_t>(line.size(), 9)});
    std::vector<int> has;
    at = b;
    for (Move m : whole) at.make_move(m), has.push_back(balance(at, giver) - balance(b, giver));
    std::size_t back = 0;
    if (!has.empty() && has.back() >= -50)
        for (std::size_t i = 2; i < whole.size() && !back; i += 2) {
            bool stays = has[i] >= -50;
            for (std::size_t j = i; j < has.size(); ++j) stays = stays && has[j] >= std::min(-50, has.back());
            if (stays) back = i;
        }
    const auto comes_back = [&] {
        s.why = Sacrifice::BACK;
        const std::string won = has.back() >= 100 ? tell(b, whole, 0).won : "";
        s.reason = " But look a bit further: after " + bold(first, whole, 1, back + 1);
        if (starts(won, "wins ")) s.reason += (has[back] < has.back() ? " it's more than back. In the end " : " ") + gives + " has won " + won.substr(5) + ".";
        else s.reason += " " + gives + " has it back.";
        s.lesson = "Before you count what a move costs, look at what can be taken in the next moves.";
        for (std::size_t i = 2; i <= back; i += 2) s.squares |= square_bb(whole[i].to());
    };
    // (Only if it's forced: a quiet move on the way, and it's just how the engine
    // happens to go on.)
    for (std::size_t i = 2; i < back; i += 2)
        if (!whole[i].is_capture() && !played(b, {whole.begin(), whole.begin() + i + 1}).in_check()) back = 0;
    if (back && back <= 4) { comes_back(); return s; }

    // A pawn that was about to become a queen is worth a lot more than a pawn.
    if (line[0].is_capture() && line[0].flag() != EP_CAPTURE && type_of(b.piece_on(line[0].to())) == PAWN && relative_rank(taker, line[0].to()) >= 5) {
        const int steps = 7 - relative_rank(taker, line[0].to());
        s.reason = " But that pawn was only " + std::string(steps == 1 ? "one step" : "two steps") + " away from becoming a queen.";
        s.lesson = "What a piece is worth depends on what it's about to do.";
        return s;
    }

    // What happens to the king? Two moves of each side at most.
    std::vector<std::size_t> ends{std::min<std::size_t>(3, line.size())};
    if (line.size() >= 5 && !is_over(played(b, {line.begin(), line.begin() + 4}))) {
        const Board next = played(b, {line.begin(), line.begin() + 5});
        if (next.in_check() || line[4].is_capture() || played(b, {line.begin(), line.begin() + 3}).in_check()) ends.push_back(5);
    }
    for (const std::size_t end : ends) {
        const Board then = played(b, {line.begin(), line.begin() + end});
        const Square was = b.king_square(taker), is = then.king_square(taker);
        const Bitboard had = cover(b, taker, was), left = cover(then, taker, is);
        const Bitboard gone = had & ~then.pieces(taker, PAWN);
        const Bitboard near = close_to(then, giver, is), help = close_to(then, taker, is);
        const int away = relative_rank(taker, is) - relative_rank(taker, was);
        const bool out = is != was && away >= 1;
        const bool open = gone && std::popcount(had) >= 2 && std::popcount(left) < std::popcount(had) && std::popcount(left) <= 1;
        const bool stuck = is != was && b.castling_rights() != then.castling_rights() && (file_of(is) >= 3 && file_of(is) <= 5);
        // (An attack needs a queen, or many pieces. Without that rule, and for a
        // king that was in the open before, it was often not the reason.)
        const bool force = std::popcount(near) >= 3 || (std::popcount(near) == 2 && (near & then.pieces(giver, QUEEN)));
        if ((out || open || stuck) && force && relative_rank(taker, was) <= 1) {
            s.why = Sacrifice::KING;
            s.reason = " What " + gives + " gets for it is an attack on " + takes + "'s king: after " + bold(first, line, 1, end);
            if (out) s.reason += " it has been pulled out to " + square_to_string(is) + (left ? ", away from most of its pawns" : ", with no pawns in front of it");
            else if (open) {
                s.reason += std::popcount(gone) == 1 ? " the pawn on " + squares_text(gone) + " is gone from in front of it" : " the pawns on " + squares_text(gone) + " are gone from in front of it";
                s.reason += left ? ", and only the one on " + squares_text(left) + " is left" : ", and there's none left";
                // A pawn that is pinned is hardly cover either.
                if (std::popcount(left) == 1)
                    for (const Pin& p : pins_on(then, taker)) {
                        const Bitboard loses = pawn_attacks(taker, p.piece) & (file_bb(file_of(is)) | neighbour_files(is)) & ~line_bb(p.by, p.behind);
                        if (square_bb(p.piece) != left || !loses) continue;
                        s.reason += ". That one is pinned by the " + piece_on_text(then, p.by) + ", so it doesn't guard " + squares_text(loses);
                        s.squares |= square_bb(p.by) | loses;
                        break;
                    }
            } else s.reason += " it can't castle any more, and it's stuck in the middle";
            s.reason += ". " + gives + "'s " + all_on(then, near) + " aim at it";
            if (!help) s.reason += ", and none of " + takes + "'s pieces is close enough to help";
            else if (std::popcount(help) < std::popcount(near)) s.reason += ", and only " + takes + "'s " + all_on(then, help) + (std::popcount(help) > 1 ? " are" : " is") + " there to help";
            s.reason += ".";
            // Where exactly does it hurt then?
            if (const KingView v = king_view(then, taker); v.spot != NO_SQUARE) s.reason += " The spot to hit is " + square_to_string(v.spot) + ": " + spot_text(then, v) + ".", s.squares |= v.squares;
            s.lesson = "That's material for king safety: extra pieces only help once there's time to use them, and a king without cover has to be saved first.";
            s.squares |= had | square_bb(is) | near;
            return s;
        }
    }
    if (back) { comes_back(); return s; }

    // A passed pawn far up, or simply better pieces.
    const std::size_t end = ends.back();
    const Board then = played(b, {line.begin(), line.begin() + end});
    Bitboard runs = 0;
    for (Bitboard p = then.pieces(giver, PAWN); p;) {
        const Square q = pop_lsb(p);
        const Bitboard ahead = ahead_of(giver, q) & (file_bb(file_of(q)) | neighbour_files(q));
        const bool passed = !(ahead & then.pieces(taker, PAWN));
        const bool before = (b.pieces(giver, PAWN) & square_bb(q)) && !(ahead & b.pieces(taker, PAWN));
        if (passed && !before && relative_rank(giver, q) >= 4) runs |= square_bb(q);
    }
    const int mine = reach(then, giver), yours = reach(then, taker);
    if (runs) {
        const Square q = lsb(runs);
        s.reason = " What " + gives + " gets for it is the passed pawn on " + square_to_string(q) + ": after " + bold(first, line, 1, end) + " no pawn can stop it any more, so a piece has to.";
        s.lesson = "A passed pawn far up the board can be worth a piece, because it ties one down.";
        s.squares |= runs;
    } else if (2 * mine >= 3 * yours) {
        s.reason = " What " + gives + " gets for it is activity: after " + bold(first, line, 1, end) + " its pieces reach " + std::to_string(mine) + " squares, and " + takes + "'s only " + std::to_string(yours) + ".";
        s.lesson = "A piece that can't do anything hardly counts, so active pieces can make up for missing ones.";
    }
    return s;
}
