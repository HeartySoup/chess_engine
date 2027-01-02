#include "balance_story.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <optional>

#include "label_links.h"
#include "move_facts.h"
#include "movegen.h"
#include "review.h"
#include "setup.h"
#include "squares.h"
#include "words.h"

namespace {

constexpr int VALUE[] = {100, 300, 300, 500, 900, 10000};
constexpr int A_PAWN = 90, MOST = 600;  // centipawns
constexpr Bitboard LIGHT = 0x55AA55AA55AA55AAULL;
int count_of(Bitboard b) { return std::popcount(b); }
Bitboard attacks_from(const Board& b, Square s) { return piece_attacks(b.piece_on(s), s, b.occupied()); }
bool game_over(const Board& b) {
    MoveList legal;
    generate_legal_moves(b, legal);
    return legal.size() == 0 || b.is_insufficient_material();
}
bool is_legal(const Board& b, Move m) {
    MoveList legal;
    generate_legal_moves(b, legal);
    return std::find(legal.begin(), legal.end(), m) != legal.end();
}

// The position, if it's one: and no other than before, in that nothing new hangs.
std::optional<Board> board_of(const Board& before, Setup s) {
    s.castling &= castling_possible(s);
    s.epSquare = NO_SQUARE;
    if (!setup_problem(s).empty()) return std::nullopt;
    Board b;
    if (!b.set_fen(setup_fen(s)) || b.in_check()) return std::nullopt;
    for (const Color c : {WHITE, BLACK}) if (loose_pieces(b, c) & ~loose_pieces(before, c)) return std::nullopt;
    return b;
}
std::optional<Board> removed(const Board& b, Bitboard squares) {
    Setup s = setup_of(b);
    while (squares) s.squares[pop_lsb(squares)] = NO_PIECE;
    return board_of(b, s);
}
// For a weak pawn, the comparison is a healthy one gone.
std::vector<Board> without_healthy(const Board& b, const Imbalance& i) {
    std::vector<Board> all;
    for (Bitboard p = b.pieces(opposite(i.good), PAWN) & ~i.squares; p && all.size() < 3;)
        if (const auto o = removed(b, square_bb(pop_lsb(p)))) all.push_back(*o);
    return all;
}

// If the line starts with an exchange or an answer to a check: how many moves
// until that is over? (0 also if it never is.)
std::size_t quiet_after(const Board& start, const std::vector<Move>& line) {
    Board at = start;
    for (std::size_t i = 0; i < line.size() && i <= 6; ++i) {
        if (!at.in_check() && !line[i].is_capture()) return i;
        at.make_move(line[i]);
    }
    return 0;
}

struct Step {
    const Board &at, &after;
    Move m;
    Color us;
    Move reply;  // the answer, or none
};
struct Does { std::string text; bool weak = false; };  // weak: too little to tell about a later move

// Pieces of `t`'s kind and more: trades it off, if it's taken back.
bool trades(const Step& t) {
    if (!t.m.is_capture() || t.m.flag() == EP_CAPTURE) return false;
    const int gives = VALUE[int(type_of(t.at.piece_on(t.m.from())))], takes = VALUE[int(type_of(t.at.piece_on(t.m.to())))];
    return takes >= 300 && gives == takes && !t.reply.is_null() && t.reply.to() == t.m.to();
}
// Goes next to an equal piece, so that it can be traded. Which one? None: 0.
Bitboard offers(const Step& t) {
    const Square to = t.m.to();
    const PieceType mover = type_of(t.after.piece_on(to));
    if (mover == PAWN || mover == KING || t.m.is_capture() || t.after.in_check()) return 0;
    Bitboard equal = t.after.pieces(opposite(t.us), mover);
    if (mover == KNIGHT || mover == BISHOP) equal = t.after.pieces(opposite(t.us), KNIGHT) | t.after.pieces(opposite(t.us), BISHOP);
    equal &= attacks_from(t.after, to) & ~attacks_from(t.at, t.m.from());
    if (!equal || exchange(t.after, to, opposite(t.us)) >= A_PAWN) return 0;
    return square_bb(lsb(equal));
}
int room_at(const Board& b, Square s) { return count_of(attacks_from(b, s) & ~b.pieces(color_of(b.piece_on(s))) & ~pawn_attacks_of(b, opposite(color_of(b.piece_on(s))))); }
Bitboard around(Square k) { return king_attacks(k) | square_bb(k); }

// The side to move has the imbalance: how does the move use it?
Does uses(const Step& t, const Imbalance& i) {
    const Color us = t.us, them = opposite(us);
    const Square to = t.m.to(), from = t.m.from();
    const PieceType mover = type_of(t.at.piece_on(from));
    const std::string piece = word_of(mover);
    const bool safe = exchange(t.after, to, them) < A_PAWN;
    const Square king = t.at.king_square(them);
    // A pawn move that opens the position.
    const Bitboard pawns = t.at.pieces(PAWN);
    const bool opens = mover == PAWN && t.m.is_capture() && type_of(t.at.piece_on(to)) == PAWN;
    const bool lever = mover == PAWN && !t.m.is_capture() && (pawn_attacks(us, to) & t.at.pieces(them, PAWN));
    switch (i.kind) {
        case Imbalance::MATERIAL:
            if (trades(t)) return {"trades pieces: the fewer are left, the more it counts"};
            if (const Bitboard o = offers(t)) return {"offers to trade " + std::string(mover == QUEEN ? "queens" : mover == ROOK ? "rooks" : "pieces") + ": the fewer pieces are left, the more it counts"};
            return {};
        case Imbalance::LONE_BISHOP: case Imbalance::BISHOP_PAIR: {
            const std::string shade = i.color == LIGHT ? "light" : "dark";
            if (i.color) {
                // Squares of its color that no pawn can guard any more.
                Board later = t.after;
                if (!t.reply.is_null()) later.make_move(t.reply);
                const Bitboard fresh = holes(later, them) & ~holes(t.at, them) & i.color;
                if (fresh) return {std::string(t.reply.is_null() || (holes(t.after, them) & fresh) ? "leaves " : "makes " + name_of(them) + " weaken ") + squares_text(fresh)
                    + (count_of(fresh) > 1 ? ": " + shade + " squares, which only this bishop controls" : ": a " + shade + " square, and only this bishop controls those"), true};
                if (mover != PAWN && mover != KING && mover != BISHOP && safe && (square_bb(to) & i.color & holes(t.at, them)))
                    return {"puts the " + piece + " on a " + shade + " square, where no bishop can chase it"};
            }
            if (mover == BISHOP && (square_bb(from) & i.squares) && !t.m.is_capture()) {
                if (count_of(attacks_from(t.after, to) & around(king)) > count_of(attacks_from(t.at, from) & around(king))) return {"aims it at the king"};
                if (count_of(attacks_from(t.after, to) & ~t.after.pieces(us)) >= count_of(attacks_from(t.at, from) & ~t.at.pieces(us)) + 3) return {"gives the bishop a longer diagonal"};
                if ((t.at.attackers_to(from) & (t.at.pieces(them, KNIGHT) | t.at.pieces(them, BISHOP) | t.at.pieces(them, PAWN))) && safe) return {i.kind == Imbalance::BISHOP_PAIR ? "keeps both bishops" : "keeps the bishop"};
            }
            if (i.kind == Imbalance::BISHOP_PAIR && opens) return {"opens lines for the bishops"};
            if (i.kind == Imbalance::BISHOP_PAIR && lever) return {"wants to open lines for the bishops"};
            return {};
        }
        case Imbalance::BAD_BISHOP: {
            const Square next = Square(int(to) + (us == WHITE ? 8 : -8));
            const Bitboard bishop = i.squares & t.at.pieces(them, BISHOP), color = bishop & LIGHT ? LIGHT : ~LIGHT;
            if (mover == PAWN && !t.m.is_capture() && (t.at.pieces(them, PAWN) & square_bb(next) & color)) return {"blocks one more pawn on the bishop's color"};
            if (trades(t) && !(square_bb(to) & bishop)) return {"trades pieces, and the bad bishop stays"};
            return {};
        }
        case Imbalance::BETTER_ROOKS:
            if (mover == ROOK && safe && !t.m.is_capture()) {
                if (relative_rank(us, to) >= 5 && relative_rank(us, from) < 5) return {"brings the rook in on " + square_to_string(to)};
                if (!(file_bb(file_of(to)) & pawns) && file_of(to) != file_of(from)) return {(file_bb(file_of(to)) & t.at.pieces(us, ROOK) & ~square_bb(from) ? "doubles the rooks on the open " : "takes the open ") + file_text(file_of(to))};
                if (count_of(attacks_from(t.after, to) & ~t.after.pieces(us)) >= count_of(attacks_from(t.at, from) & ~t.at.pieces(us)) + 4) return {"gives the rook more to do"};
            }
            if (opens) for (Bitboard r = t.at.pieces(us, ROOK); r;) if (file_of(pop_lsb(r)) == file_of(from)) return {"opens the " + file_text(file_of(from)) + " for the rook"};
            return {};
        case Imbalance::BETTER_MINORS:
            if ((mover == KNIGHT || mover == BISHOP) && safe && !t.m.is_capture()) {
                if (is_outpost(t.at, us, to)) return {"puts the " + piece + " where no pawn can chase it away"};
                if (count_of(attacks_from(t.after, to) & ~t.after.pieces(us)) >= count_of(attacks_from(t.at, from) & ~t.at.pieces(us)) + 3) return {"makes the " + piece + " stronger still"};
                if ((t.at.attackers_to(from) & (t.at.pieces(them, KNIGHT) | t.at.pieces(them, BISHOP))) && (square_bb(from) & i.squares)) return {"moves the " + piece + " out of reach of the " + piece_on_text(t.at, lsb(t.at.attackers_to(from) & (t.at.pieces(them, KNIGHT) | t.at.pieces(them, BISHOP)))) + ", so it can't be traded"};
            }
            return {};
        case Imbalance::BETTER_QUEEN:
            if (mover == QUEEN && safe) return {t.after.in_check() ? "gives check with her" : count_of(attacks_from(t.after, to) & around(king)) > count_of(attacks_from(t.at, from) & around(king)) ? "brings her closer to the king" : "", false};
            return {};
        case Imbalance::PASSED_PAWN:
            if (i.squares & square_bb(from)) return {"pushes it"};
            for (Bitboard p = i.squares; p;) {
                const Square s = pop_lsb(p), next = Square(int(s) + (us == WHITE ? 8 : -8));
                if (to == next && t.m.is_capture()) return {"takes what stands in its way"};
                if (to != next && !(t.after.pieces(us) & square_bb(next)) && count_attackers(t.after, next, us) > count_attackers(t.at, next, us)) return {"supports its next step", true};
            }
            return {};
        case Imbalance::PAWNS:
            if (i.squares & square_bb(to)) return {"takes " + std::string(count_of(i.squares) > 1 ? "one of them" : "it")};
            if (weak_pawns(t.at, them) & i.squares)
                for (Bitboard p = i.squares; p;) {
                    const Square s = pop_lsb(p);
                    if (count_attackers(t.after, s, us) > count_attackers(t.at, s, us) && (attacks_from(t.after, to) & square_bb(s))) return {count_of(i.squares) > 1 ? "attacks the one on " + square_to_string(s) : "attacks it"};
                }
            return {};
        case Imbalance::SPACE:
            if (mover == PAWN && !t.m.is_capture() && relative_rank(us, to) >= 4 && file_of(to) >= 2 && file_of(to) <= 5 && safe) return {"takes even more"};
            return {};
        case Imbalance::DEVELOPMENT:
            if (opens) return {"opens the position before " + name_of(them) + " has caught up"};
            if (lever) return {"wants to open the position before " + name_of(them) + " has caught up"};
            if (mover != PAWN && mover != KING && safe)
                for (Bitboard p = attacks_from(t.after, to) & t.after.pieces(them) & ~t.after.pieces(PAWN) & ~t.after.pieces(KING) & ~attacks_from(t.at, from); p;) {
                    const Square s = pop_lsb(p);
                    if (exchange(t.after, s, us) >= A_PAWN) return {"attacks the " + piece_on_text(t.after, s) + ", so " + name_of(them) + " has no time to catch up"};
                }
            if ((mover == KNIGHT || mover == BISHOP) && relative_rank(us, from) == 0 && relative_rank(us, to) > 0) return {"brings out one more piece"};
            return {};
        case Imbalance::KING: {
            if (const Bitboard now = attacks_from(t.after, to) & king_attacks(king) & ~t.after.pieces(us), fresh = now & ~attacks_from(t.at, from); mover != PAWN && mover != KING && fresh && count_of(attacks_from(t.after, to) & around(king)) >= count_of(attacks_from(t.at, from) & around(king)) + 1)
                return {count_of(fresh) == 1 && (fresh & t.after.pieces(them)) ? "attacks the " + piece_on_text(t.after, lsb(fresh)) + ", right next to it" : "aims the " + piece + " at " + squares_text(fresh) + ", right next to it"};
            if (mover == PAWN && std::abs(file_of(to) - file_of(king)) <= 1 && relative_rank(us, to) >= 3) return {"sends a pawn to open lines there"};
            return {};
        }
        case Imbalance::ACTIVE_KING:
            if (mover == KING) return {"brings the king further in"};
            return {};
        default: return {};
    }
}

// The other side has it: what does the move do about it?
Does answers_to(const Step& t, const Imbalance& i) {
    const Color us = t.us, them = opposite(us);
    const Square to = t.m.to(), from = t.m.from();
    const PieceType mover = type_of(t.at.piece_on(from));
    const Bitboard there = square_bb(to);
    const bool takesPiece = t.m.is_capture() && t.m.flag() != EP_CAPTURE && type_of(t.at.piece_on(to)) != PAWN;
    // Taken for less, it isn't a trade.
    const bool wins = takesPiece && exchange(t.at, to, us) >= A_PAWN;
    const bool lever = mover == PAWN && !t.m.is_capture() && (pawn_attacks(us, to) & t.at.pieces(them, PAWN));
    switch (i.kind) {
        case Imbalance::MATERIAL:
            if (t.m.is_capture() && exchange(t.at, to, us) >= A_PAWN) return {"wins some of it back"};
            return {};
        case Imbalance::BISHOP_PAIR:
            if (takesPiece && (there & i.squares)) return {wins ? "takes one of them" : "trades one of them off"};
            if (offers(t) & i.squares) return {"offers to trade one of them"};
            return {};
        case Imbalance::LONE_BISHOP:
            if (takesPiece && (there & i.squares)) return {wins ? "takes it" : "trades it off"};
            if (offers(t) & i.squares) return {"offers to trade it"};
            return {};
        case Imbalance::BAD_BISHOP: {
            const Bitboard bishop = i.squares & t.at.pieces(us, BISHOP);
            if (takesPiece && mover == BISHOP && (square_bb(from) & bishop)) return {"trades it off"};
            if (bishop && !(square_bb(from) & bishop) && count_of(attacks_from(t.after, lsb(bishop)) & ~t.after.pieces(us)) >= count_of(attacks_from(t.at, lsb(bishop)) & ~t.at.pieces(us)) + 2) return {"gives it some air"};
            if (square_bb(from) & bishop && count_of(attacks_from(t.after, to) & ~t.after.pieces(us)) >= count_of(attacks_from(t.at, from) & ~t.at.pieces(us)) + 2) return {"brings it out"};
            return {};
        }
        case Imbalance::BETTER_ROOKS:
            if (takesPiece && (there & i.squares)) return {wins ? "takes a rook" : "trades a rook off"};
            if (mover == ROOK && !t.m.is_capture() && !(file_bb(file_of(to)) & t.at.pieces(PAWN)) && file_of(to) != file_of(from))
                return {(file_bb(file_of(to)) & i.squares ? "puts a rook against it on the " : "takes the open ") + file_text(file_of(to))};
            if (offers(t) & i.squares) return {"offers to trade rooks"};
            if (mover == ROOK && !t.m.is_capture() && room_at(t.after, to) >= room_at(t.at, from) + 3) return {"gives the own rook more to do"};
            return {};
        case Imbalance::BETTER_MINORS:
            if (takesPiece && (there & i.squares)) return {wins ? "takes " + std::string(count_of(i.squares) > 1 ? "one of them" : "it") : "trades " + std::string(count_of(i.squares) > 1 ? "one of them" : "it") + " off"};
            if (mover == PAWN && (pawn_attacks(us, to) & i.squares & ~pawn_attacks(us, from))) return {"chases the " + piece_on_text(t.at, lsb(pawn_attacks(us, to) & i.squares)) + " away"};
            if (offers(t) & i.squares) return {"offers to trade it"};
            if ((mover == KNIGHT || mover == BISHOP) && !t.m.is_capture() && room_at(t.after, to) >= room_at(t.at, from) + 2) return {"gives the own " + piece_on_text(t.at, from) + " more to do"};
            return {};
        case Imbalance::BETTER_QUEEN:
            if (takesPiece && (there & i.squares) && mover == QUEEN) return {"trades her off"};
            if (mover == QUEEN && !t.m.is_capture() && count_of(attacks_from(t.after, to) & ~t.after.pieces(us)) >= count_of(attacks_from(t.at, from) & ~t.at.pieces(us)) + 4) return {"makes the own queen active, too"};
            if (attacks_from(t.after, to) & i.squares && mover != QUEEN && mover != KING) return {"attacks her"};
            if (mover == QUEEN && (offers(t) & i.squares)) return {"offers to trade her"};
            return {};
        case Imbalance::PASSED_PAWN:
            if (there & i.squares) return {"takes it"};
            for (Bitboard p = i.squares; p;) {
                const Square s = pop_lsb(p), next = Square(int(s) + (them == WHITE ? 8 : -8));
                if (to == next) return {"stands in its way"};
                if (attacks_from(t.after, to) & square_bb(s)) return {"attacks it"};
            }
            return {};
        case Imbalance::PAWNS:
            if (square_bb(from) & i.squares) return {t.m.is_capture() ? "trades " + std::string(count_of(i.squares) > 1 ? "one of them" : "it") + " off" : "moves " + std::string(count_of(i.squares) > 1 ? "one of them" : "it") + " on"};
            for (Bitboard p = i.squares; p;) {
                const Square s = pop_lsb(p);
                if (count_attackers(t.at, s, them) >= count_attackers(t.at, s, us) && count_attackers(t.at, s, them) && count_attackers(t.after, s, us) > count_attackers(t.at, s, us)) return {"protects " + std::string(count_of(i.squares) > 1 ? "the one on " + square_to_string(s) : "it")};
            }
            return {};
        case Imbalance::SPACE:
            if (lever) return {"attacks the pawns that take it"};
            if (trades(t)) return {"trades pieces, so that less space hurts less"};
            if (offers(t)) return {"offers a trade: with fewer pieces, less space hurts less"};
            return {};
        case Imbalance::DEVELOPMENT:
            if ((t.m.flag() == KING_CASTLE || t.m.flag() == QUEEN_CASTLE)) return {"catches up by castling"};
            if ((mover == KNIGHT || mover == BISHOP) && relative_rank(us, from) == 0 && relative_rank(us, to) > 0) return {"catches up by one piece"};
            return {};
        case Imbalance::KING:
            if ((t.m.flag() == KING_CASTLE || t.m.flag() == QUEEN_CASTLE)) return {"brings it to safety"};
            if (takesPiece && mover == QUEEN && type_of(t.at.piece_on(to)) == QUEEN) return {"trades the queens, and the danger is gone"};
            if (takesPiece && (attacks_from(t.at, to) & around(t.at.king_square(us)))) return {"takes a piece that aims at it"};
            if (mover == QUEEN && offers(t)) return {"offers to trade the queens"};
            return {};
        case Imbalance::ACTIVE_KING:
            if (mover == KING && !t.at.in_check()) {
                const auto middle = [](Square s) { return std::min(file_of(s), 7 - file_of(s)) + std::min(rank_of(s), 7 - rank_of(s)); };
                if (middle(to) > middle(from)) return {"brings the own king out, too"};
            }
            return {};
        default: return {};
    }
}

// "a, b and c", and does that many weigh or weighs?
struct Names { std::string text; bool many = false; double worth = 0; };
Names names_of(const std::vector<Imbalance>& all) {
    std::vector<std::string> names;
    Names n;
    for (const Imbalance& i : all) names.push_back(i.name), n.many = i.many, n.worth += i.worth;
    n.text = listed(names);
    n.many = n.many || all.size() > 1;
    return n;
}

}  // namespace

std::vector<Board> without(const Board& b, const Imbalance& i) {
    std::vector<Board> all;
    const Color c = i.good, them = opposite(c);
    const auto off = [&](Bitboard squares) { if (const auto o = removed(b, squares)) all.push_back(*o); };
    const auto as_many = [&](Bitboard kind) { return count_of(b.pieces(WHITE) & kind) == count_of(b.pieces(BLACK) & kind) && (b.pieces(WHITE) & kind); };
    const Bitboard minors = b.pieces(KNIGHT) | b.pieces(BISHOP);
    switch (i.kind) {
        case Imbalance::BETTER_ROOKS: if (as_many(b.pieces(ROOK))) off(b.pieces(ROOK)); break;
        case Imbalance::BETTER_QUEEN: case Imbalance::KING: if (as_many(b.pieces(QUEEN))) off(b.pieces(QUEEN)); break;
        case Imbalance::BETTER_MINORS: if (as_many(minors)) off(minors); break;
        case Imbalance::BAD_BISHOP:  // traded for each knight or bishop of the other side
            for (Bitboard p = b.pieces(c) & minors; p;) off((i.squares & b.pieces(them, BISHOP)) | square_bb(pop_lsb(p)));
            break;
        case Imbalance::BISHOP_PAIR: case Imbalance::LONE_BISHOP:
            for (Bitboard p = i.squares; p;) {
                Setup s = setup_of(b);
                s.squares[pop_lsb(p)] = make_piece(c, KNIGHT);
                if (const auto o = board_of(b, s)) all.push_back(*o);
            }
            break;
        case Imbalance::PASSED_PAWN: case Imbalance::PAWNS:
            for (Bitboard p = i.squares; p && all.size() < 3;) off(square_bb(pop_lsb(p)));
            break;
        default: break;
    }
    return all;
}

BalanceStory::Reason use_of(const Board& start, const std::vector<Move>& line, const Imbalance& i) {
    BalanceStory::Reason r;
    r.what = i;
    const Color us = start.side_to_move();
    Board at = start;
    for (std::size_t n = 0; n < line.size() && int(n) < 2 * LINK_MOVES; ++n) {
        const Move m = line[n];
        Board after = at;
        after.make_move(m);
        if (n % 2 == 0) {
            const Step t{at, after, m, us, n + 1 < line.size() ? line[n + 1] : Move()};
            const Does d = i.good == us ? uses(t, i) : answers_to(t, i);
            if (!d.text.empty() && !(d.weak && n)) {
                r.when = int(n / 2);
                r.moves = {m};
                r.use = (n ? "then " : "") + move_text(at, m) + " " + d.text;
                return r;
            }
        }
        at = after;
        // What it was about has moved or is gone.
        if (i.squares && (i.squares & (square_bb(m.from()) | square_bb(m.to())))) break;
    }
    return r;
}

BalanceStudent::BalanceStudent(const Board& start_, const std::vector<Move>& line_, LineScore score_) : start(start_), line(line_), score(score_) {
    try { study(); finished = true; } catch (const Missing&) {}
}

const PlanLine& BalanceStudent::ask(const Board& at, int nodes) {
    const auto known = answers.find(at.fen() + "|" + std::to_string(nodes));
    if (known != answers.end()) return known->second;
    wanted = {at, nodes};
    throw Missing();
}

void BalanceStudent::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    answers[wanted.at.fen() + "|" + std::to_string(wanted.nodes)] = lines.empty() ? PlanLine() : lines[0];
    try { study(); finished = true; } catch (const Missing&) {}
}

double BalanceStudent::progress() const { return finished ? 1 : std::min(0.95, double(answers.size()) / 14); }

int BalanceStudent::worth(const Board& at, int nodes) {
    if (game_over(at)) return at.in_check() ? (at.side_to_move() == WHITE ? -MOST : MOST) : 0;
    const LineScore s = ask(at, nodes).score;
    const int cp = s.mateIn ? (s.mateIn > 0 ? MOST : -MOST) : std::clamp(s.cp, -MOST, MOST);
    return at.side_to_move() == WHITE ? cp : -cp;
}

double BalanceStudent::weighs(const Board& b, const Imbalance& i, int nodes) {
    const std::vector<Board> gone = without(b, i);
    if (gone.empty()) return -1;
    double before = 0, after = 0;
    if (i.kind == Imbalance::PAWNS) {
        const std::vector<Board> healthy = without_healthy(b, i);
        if (healthy.empty()) return -1;
        for (const Board& o : healthy) before += double(worth(o, nodes)) / double(healthy.size());
    } else {
        before = worth(b, nodes);
    }
    for (const Board& o : gone) after += double(worth(o, nodes)) / double(gone.size());
    return std::max(0.0, i.good == WHITE ? before - after : after - before);
}

bool BalanceStudent::is_reason(const Board& b, const Imbalance& i) {
    const double less = weighs(b, i, LOOK);
    // Nothing to try: then the average has to be enough, if it isn't small.
    if (less < 0) return i.worth >= 15;
    return less >= (i.kind == Imbalance::KING ? DROP_KING : DROP);
}

// Is the best move only good because of it? Then it isn't any more once it's gone.
void BalanceStudent::why_it_works(BalanceStory::Reason& r) {
    if (r.what.good != start.side_to_move() || r.what.kind == Imbalance::PAWNS || r.what.kind == Imbalance::PASSED_PAWN) return;
    const Move best = line[0];
    // To attack or take the very piece says nothing: of course it has to be there.
    if (r.when != 0) {
        Board after = start;
        after.make_move(best);
        const Bitboard gone = r.what.kind == Imbalance::BETTER_ROOKS ? start.pieces(ROOK) : r.what.kind == Imbalance::BETTER_MINORS ? start.pieces(KNIGHT) | start.pieces(BISHOP)
            : r.what.kind == Imbalance::KING || r.what.kind == Imbalance::BETTER_QUEEN ? start.pieces(QUEEN) : r.what.squares;
        if ((attacks_from(after, best.to()) | square_bb(best.to())) & gone & start.pieces(opposite(start.side_to_move()))) return;
    }
    int tried = 0;
    for (const Board& b : without(start, r.what)) {
        if (b.piece_on(best.from()) != start.piece_on(best.from()) || !is_legal(b, best)) continue;
        Board after = b;
        after.make_move(best);
        const int sign = start.side_to_move() == WHITE ? 1 : -1;
        if (points_for_score(sign * worth(b, SURE)) - points_for_score(sign * worth(after, SURE)) < NEEDS) return;
        ++tried;
    }
    if (!tried) return;
    const char* gone = r.what.kind == Imbalance::BETTER_ROOKS ? "without the rooks" : r.what.kind == Imbalance::BETTER_MINORS ? "without the knights and bishops"
        : r.what.kind == Imbalance::KING || r.what.kind == Imbalance::BETTER_QUEEN ? "without the queens" : r.what.kind == Imbalance::BAD_BISHOP ? "with that bishop traded" : "with a knight instead of the bishop";
    r.because = std::string(gone) + ", " + move_text(start, best) + " wouldn't be good";
}

void BalanceStudent::study() {
    found = {};
    if (line.empty() || game_over(start)) return;
    const Color us = start.side_to_move();
    const int cp = score.mateIn ? 0 : us == WHITE ? score.cp : -score.cp, size = std::abs(cp);
    if (score.mateIn) return;  // a mate needs no other reason
    const Color better = cp >= 0 ? WHITE : BLACK, other = opposite(better);
    const std::string who = name_of(better) + (size < 75 ? " is a little better" : size < 150 ? " is clearly better" : " is winning");
    const bool equal = size < 30;

    // In the middle of an exchange, count afterwards.
    Board at = start;
    const std::size_t moves = quiet_after(start, line);
    found.first.assign(line.begin(), line.begin() + moves);
    for (Move m : found.first) at.make_move(m);

    const Balance balance = balance_of(at);
    const double sum = better == WHITE ? balance.sum : -balance.sum;
    // What counts for each side, the most important first.
    std::vector<Imbalance> has[COLOR_NB];
    int tried[COLOR_NB] = {};
    for (const Imbalance& i : balance.all) {
        if (i.worth < LEAST || has[i.good].size() == 2 || tried[i.good] == 4) continue;
        ++tried[i.good];
        if (is_reason(at, i)) has[i.good].push_back(i);
        else found.idle.push_back(i);
    }
    std::vector<Imbalance>&mine = has[better], &theirs = has[other];
    const auto weight = [](const std::vector<Imbalance>& all) { double w = 0; for (const Imbalance& i : all) w += i.worth; return w; };

    // Whoever is better may only get it with the next moves: what do they bring?
    const auto brings = [&]() -> std::optional<Imbalance> {
        const std::vector<Move> all = to_quiet_end(start, {line.begin(), line.begin() + std::min<std::size_t>(line.size(), 10)});
        if (all.size() <= moves) return std::nullopt;
        Board end = start;
        for (Move m : all) end.make_move(m);
        int looked = 0;
        for (const Imbalance& i : balance_of(end).all) {
            if (i.good != better || i.worth < 15) continue;
            double had = 0;
            for (const Imbalance& o : balance.all) if (o.kind == i.kind) had += o.good == better ? o.worth : -o.worth;
            if (i.worth < had + 15) continue;
            if (++looked > 2) break;
            if (is_reason(end, i)) return i;
        }
        return std::nullopt;
    };

    // Better, and nothing that weighs much says why? Then it's something small
    // that is there, or else it only comes with the next moves.
    bool small = false;
    // From which of these moves on is it there, and stays?
    const auto since = [&](const std::vector<Move>& all, const Imbalance& i) {
        std::size_t from = all.size();
        Board back = start;
        for (Move m : all) back.make_move(m);
        while (from > 0) {
            back.undo_move();
            const Balance then = balance_of(back);
            if (std::none_of(then.all.begin(), then.all.end(), [&](const Imbalance& o) { return o.kind == i.kind && o.good == i.good && o.name == i.name && o.detail == i.detail; })) break;
            --from;
        }
        return std::vector<Move>(all.begin(), all.begin() + std::ptrdiff_t(from));
    };
    // The exchange that is on brings it.
    if (!equal && moves && !mine.empty() && mine[0].kind != Imbalance::MATERIAL && !mine[0].detail.empty())
        if (std::vector<Move> after = since(found.first, mine[0]); !after.empty()) found.coming = BalanceStory::Coming{mine[0], std::move(after)};
    if (!equal && mine.empty()) {
        for (const Imbalance& i : balance.all) {
            if (i.good != better || i.kind == Imbalance::MATERIAL || i.worth < LEAST || i.detail.empty()) continue;
            if (weighs(at, i, SURE) < std::max<double>(DROP_SMALL, SHARE * size)) continue;
            mine.push_back(i);
            small = true;
            break;
        }
        // (What comes sooner is easier to see.)
        for (const std::size_t far : {4, 8}) {
            if (!mine.empty() || found.coming) break;
            const std::vector<Move> all = to_quiet_end(start, {line.begin(), line.begin() + std::min<std::size_t>(line.size(), far)});
            Board end = start;
            for (Move m : all) end.make_move(m);
            const auto much = [&](const Balance& of, Imbalance::Kind kind) { double w = 0; for (const Imbalance& o : of.all) if (o.kind == kind) w += o.good == better ? o.worth : -o.worth; return w; };
            int looked = 0;
            for (const Imbalance& i : balance_of(end).all) {
                if (i.good != better || i.worth < 15 || (i.detail.empty() && i.kind != Imbalance::MATERIAL)) continue;
                if (i.worth < much(balance_of(start), i.kind) + 15) continue;
                if (++looked > 2) break;
                if (weighs(end, i, LOOK) >= 0 ? !is_reason(end, i) : i.worth < 25) continue;
                if (std::vector<Move> after = since(all, i); !after.empty()) found.coming = BalanceStory::Coming{i, std::move(after)};
                break;
            }
        }
    }

    if (equal) {
        // Whoever has more material is named last: what makes up for it?
        const auto material = [](const std::vector<Imbalance>& all) { return std::any_of(all.begin(), all.end(), [](const Imbalance& i) { return i.kind == Imbalance::MATERIAL; }); };
        const bool swap = material(has[BLACK]) ? false : material(has[WHITE]) ? true : weight(has[WHITE]) > weight(has[BLACK]);
        const std::vector<Imbalance>&makes = has[swap ? BLACK : WHITE], &up = has[swap ? WHITE : BLACK];
        found.explained = std::abs(sum) < 60;
        if (makes.empty() && up.empty()) found.verdict = "About equal: neither side has anything important that the other hasn't.";
        else if (makes.empty() || up.empty()) {
            const std::vector<Imbalance>& all = up.empty() ? makes : up;
            found.verdict = found.explained ? "About equal. " + name_of(all[0].good) + " has a little on its side: " + names_of(all).text + "."
                                            : "About equal, in spite of " + names_of(all).text + ": the next moves make up for it.";
        } else {
            const Names m = names_of(makes);
            found.verdict = "About equal: " + m.text + (m.many ? " make up for " : " makes up for ") + names_of(up).text + ".";
        }
    } else {
        // What the others have can only be told as less if it is less.
        if (theirs.size() > 1 && weight(theirs) >= weight(mine)) theirs.pop_back();
        const bool outweighs = !mine.empty() && weight(mine) > weight(theirs);
        // (From 250 on it's won, and how much more the engine gives needs no reason of its own.)
        const int counts = std::min(size, 250);
        const bool all = outweighs && sum >= 0.5 * counts, some = outweighs && sum >= 0.2 * counts;
        found.explained = all;
        const Names m = names_of(mine), t = names_of(theirs);
        if (all && theirs.empty()) found.verdict = who + " because of " + m.text + ".";
        else if (all) found.verdict = who + ": " + m.text + (m.many ? " weigh more than " : " weighs more than ") + t.text + ".";
        else {
            const std::optional<Imbalance> next = brings();
            if (outweighs && !some) {
                // It helps, but doesn't account for the score.
                found.verdict = who + ". " + m.text + (m.many ? " are" : " is") + " only a small part of that: "
                    + (!next ? "it's about the next moves." : next->kind == Imbalance::MATERIAL ? "the best moves win " + std::string(sum > 60 ? "more." : "material.") : "the best moves bring " + next->name + ".");
            } else {
                found.verdict = who + (some ? ", partly because of " + m.text : !theirs.empty() ? ", in spite of " + t.text : "");
                if (!next) found.verdict += some ? ". The rest is in the next moves." : ": it's about the next moves.";
                else if (next->kind == Imbalance::MATERIAL) found.verdict += std::string(some ? ". The best moves win " : ": the best moves win ") + (sum > 60 ? "more" : "material") + ".";
                else found.verdict += (some ? ". The best moves add " : ": the best moves bring ") + next->name + ".";
            }
        }
    }
    if (moves) {
        const std::string way = moves <= 2 ? line_to_san(start, found.first) : "the exchange that starts with " + move_text(start, line[0]);
        found.counted = "after " + way;
    }

    // The side whose reasons decide it comes first.
    for (const std::vector<Imbalance>* side : {&mine, &theirs})
        for (const Imbalance& i : *side) {
            BalanceStory::Reason r;
            r.what = i;
            if (!moves) r = use_of(start, line, i);
            else {
                // It may be what the exchange is for.
                const Balance now = balance_of(start);
                const bool had = std::any_of(now.all.begin(), now.all.end(), [&](const Imbalance& o) { return o.kind == i.kind && o.good == i.good && o.name == i.name; });
                if (had) r = use_of(start, line, i);
                else if (i.good == us) r.use = move_text(start, line[0]) + " starts the exchange that brings this about", r.moves = {line[0]}, r.when = 0;
            }
            r.small = small && side == &mine;
            if (!moves) why_it_works(r);
            found.reasons.push_back(r);
        }
    // Something smaller that the best move is built on? Only if it's proven.
    if (!moves)
        for (const Imbalance& i : balance.all) {
            if (i.good != us || i.worth < 3 || std::any_of(found.reasons.begin(), found.reasons.end(), [&](const BalanceStory::Reason& r) { return r.what.kind == i.kind && r.what.good == us; })) continue;
            BalanceStory::Reason r = use_of(start, line, i);
            if (r.when == 0) why_it_works(r);
            if (r.because.empty()) continue;
            found.reasons.push_back(r);
            break;
        }
}
