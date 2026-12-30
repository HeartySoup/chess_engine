#include "dream.h"

#include <algorithm>
#include <bit>
#include <cmath>

#include "line_words.h"
#include "move_facts.h"
#include "movegen.h"
#include "setup.h"
#include "squares.h"

namespace {
constexpr int MOST = 1500;
int count_of(Bitboard b) { return std::popcount(b); }
double points_of(int cp) { return points({cp, 0}); }

std::optional<Board> board_of(Setup s, Color turn) {
    s.sideToMove = turn;
    s.castling &= castling_possible(s);
    s.epSquare = NO_SQUARE;
    if (!setup_problem(s).empty()) return std::nullopt;
    Board b;
    if (!b.set_fen(setup_fen(s)) || b.in_check()) return std::nullopt;
    return b;
}
// Nothing hangs that didn't before: else it's about that, and not about the wish.
bool calm(const Board& before, const Board& b, Bitboard moved) {
    for (const Color c : {WHITE, BLACK}) if (loose_pieces(b, c) & ~loose_pieces(before, c) & ~moved) return false;
    return true;
}
std::optional<Board> placed(const Board& b, Square from, Square to, Color turn) {
    Setup s = setup_of(b);
    s.squares[to] = s.squares[from];
    s.squares[from] = NO_PIECE;
    return board_of(s, turn);
}
}  // namespace

int meet_in(const Board& b, Square a, Square z) {
    const auto hits = [](const Board& at, Square from, Square to) { return bool(piece_attacks(at.piece_on(from), from, at.occupied()) & square_bb(to)); };
    if (hits(b, a, z) || hits(b, z, a)) return 0;
    for (const auto& [from, to] : {std::pair{a, z}, std::pair{z, a}}) {
        const Bitboard gone = b.occupied() & ~square_bb(from);
        for (Bitboard t = piece_attacks(b.piece_on(from), from, b.occupied()) & ~b.occupied(); t;) {
            const Square q = pop_lsb(t);
            if ((piece_attacks(b.piece_on(from), q, gone | square_bb(q)) & square_bb(to)) && !way_to(b, from, q, 1).empty()) return 1;
        }
    }
    return 2;
}
std::vector<Square> way_to(const Board& b, Square from, Square to, int most) {
    const Piece piece = b.piece_on(from);
    if (piece == NO_PIECE) return {};
    const Color us = color_of(piece), them = opposite(us);
    const Bitboard gone = b.occupied() & ~square_bb(from), bad = pawn_attacks_of(b, them);
    std::vector<Square> before(SQUARE_NB, NO_SQUARE);
    Bitboard seen = square_bb(from), edge = seen;
    for (int n = 0; n < most && edge; ++n) {
        Bitboard next = 0;
        for (Bitboard e = edge; e;) {
            const Square s = pop_lsb(e);
            for (Bitboard t = piece_attacks(piece, s, gone) & ~gone & ~bad & ~seen & ~next; t;) {
                const Square q = pop_lsb(t);
                // Is it safe there? (On the board as it is, but for this piece.)
                const auto there = placed(b, from, q, us);
                if (type_of(piece) == KING ? bool(b.attackers_to(q, gone) & b.pieces(them)) : there && exchange(*there, q, them) > 0) continue;
                next |= square_bb(q);
                before[q] = s;
            }
        }
        seen |= next;
        if (next & square_bb(to)) {
            std::vector<Square> way;
            for (Square s = to; s != from; s = before[s]) way.insert(way.begin(), s);
            return way;
        }
        edge = next;
    }
    return {};
}

bool is_sure(const Dream& d) {
    if (d.kind == Dream::TRADE) return d.steps <= Dreamer::MEETS && std::abs(d.after - d.before) <= Dreamer::TACTIC && (d.gain > 0 ? d.gain >= Dreamer::TRADE_WANTED : -d.gain >= Dreamer::TRADED) && d.gain * d.special > 0 && std::abs(d.special) >= Dreamer::SPECIAL;
    return d.reached && std::min(d.gain, d.confirmed) >= Dreamer::WORTH && d.cost <= 0.03;
}

bool is_fair(const Dream& d) { return is_sure(d) || (d.kind != Dream::TRADE && d.reached && std::min(d.gain, d.confirmed) >= Dreamer::FAIR && d.cost <= 0.03); }

Dreamer::Dreamer(const Board& start_, const std::vector<Move>& line_) : start(start_), line(line_), us(start_.side_to_move()) {
    try { dream(); finished = true; } catch (const Missing&) {}
}

// The first position in the line where nothing hangs and nothing has to be done
// at once.
void Dreamer::settle() {
    if (settled >= 0) return;
    Board b = start;
    for (int k = 0; k <= FORCED; k += 2) {
        if (k > 0) {
            if (int(line.size()) < k) return;
            b.make_move(line[k - 2]), b.make_move(line[k - 1]);
        }
        if (is_over(b)) return;
        if (b.in_check()) continue;
        // Something can be taken: that's still part of it, unless the engine sees
        // no point in it, either, some moves on.
        const bool hangs = loose_pieces(b, us) || loose_pieces(b, opposite(us));
        if (hangs && (k < 2 || int(line.size()) <= k || line[k].is_capture() || line[k - 1].is_capture())) continue;
        Board free = b;
        free.make_null_move();
        if (free.in_check() || is_over(free)) continue;
        if (points_of(worth(b, LOOK)) - points_of(worth(pass_from(b), LOOK)) > URGENT) continue;
        settled = k;
        start = b;
        make_wishes();
        return;
    }
}

void Dreamer::make_wishes() {
    const Color them = opposite(us);
    {
        const auto wish = [&](Dream d, const std::optional<Board>& b) { if (b && !is_over(*b)) wishes.push_back({d, *b}); };
        const bool endgame = !start.pieces(QUEEN) && start.game_phase() <= 10;
        const Bitboard bad = pawn_attacks_of(start, them);
        for (Bitboard p = start.pieces(us) & ~start.pieces(us, PAWN); p;) {
            const Square from = pop_lsb(p);
            const PieceType piece = type_of(start.piece_on(from));
            if (piece == KING && !endgame) continue;
            for (Bitboard t = ~start.occupied() & ~bad; t;) {
                const Square to = pop_lsb(t);
                if (piece == BISHOP && (file_of(from) + rank_of(from) + file_of(to) + rank_of(to)) % 2) continue;
                const auto b = placed(start, from, to, them);
                if (!b || exchange(*b, to, them) > 0 || !calm(start, *b, square_bb(to))) continue;
                const std::vector<Square> way = way_to(start, from, to, 4);
                if (way.empty()) continue;
                Dream d;
                d.piece = piece, d.from = from, d.to = to, d.steps = int(way.size());
                wish(d, b);
            }
        }
        for (Bitboard p = start.pieces(us, PAWN); p;) {
            const Square from = pop_lsb(p);
            const int up = us == WHITE ? 8 : -8;
            for (int n = 1; n <= 3; ++n) {
                const int to = int(from) + n * up;
                if (to < 0 || to > 63 || relative_rank(us, Square(to)) > 6 || start.piece_on(Square(to)) != NO_PIECE) break;
                const auto b = placed(start, from, Square(to), them);
                if (!b || !calm(start, *b, square_bb(Square(to)))) continue;
                Dream d;
                d.kind = Dream::PAWN, d.piece = PAWN, d.from = from, d.to = Square(to);
                d.steps = relative_rank(us, from) == 1 && n > 1 ? n - 1 : n;
                wish(d, b);
            }
        }
        for (const PieceType a : {KNIGHT, BISHOP, ROOK, QUEEN})
            for (const PieceType o : {KNIGHT, BISHOP, ROOK, QUEEN}) {
                if (a != o && (a == ROOK || a == QUEEN || o == ROOK || o == QUEEN)) continue;
                for (Bitboard mine = start.pieces(us, a); mine;) {
                    const Square from = pop_lsb(mine);
                    for (Bitboard theirs = start.pieces(them, o); theirs;) {
                        const Square to = pop_lsb(theirs);
                        // Bishops on squares of different colors never meet.
                        if (a == BISHOP && o == BISHOP && (file_of(from) + rank_of(from) + file_of(to) + rank_of(to)) % 2) continue;
                        Setup s = setup_of(start);
                        s.squares[from] = s.squares[to] = NO_PIECE;
                        const auto b = board_of(s, us);
                        if (!b || !calm(start, *b, 0)) continue;
                        Dream d;
                        d.kind = Dream::TRADE, d.piece = a, d.from = from, d.to = to, d.steps = meet_in(start, from, to);
                        wish(d, b);
                    }
                }
            }
    }
}

const PlanLine& Dreamer::ask(const Board& at, int nodes) {
    const auto known = answers.find(at.fen() + "|" + std::to_string(nodes));
    if (known != answers.end()) return known->second;
    wanted = {at, nodes};
    throw Missing();
}
void Dreamer::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    answers[wanted.at.fen() + "|" + std::to_string(wanted.nodes)] = lines.empty() ? PlanLine() : lines[0];
    try { dream(); finished = true; } catch (const Missing&) {}
}
double Dreamer::progress() const { return finished ? 1 : std::min(0.95, double(answers.size()) / double(wishes.size() + 70)); }

int Dreamer::worth(const Board& at, int nodes) {
    if (is_over(at)) return at.in_check() ? (at.side_to_move() == us ? -MOST : MOST) : 0;
    const LineScore s = ask(at, nodes).score;
    const int cp = s.mateIn ? (s.mateIn > 0 ? MOST : -MOST) : std::clamp(s.cp, -MOST, MOST);
    return at.side_to_move() == us ? cp : -cp;
}

void Dreamer::dream() {
    found.clear();
    tried.clear();
    settle();
    if (wishes.empty()) return;
    // A trade leaves the move with the side; anything else is compared with
    // doing nothing.
    const Board idle = pass_from(start);
    const int glances[] = {worth(idle, GLANCE), worth(start, GLANCE)}, nows[] = {worth(idle, 2 * LOOK), worth(start, 2 * LOOK)};
    const int now = nows[1];
    if (std::abs(now) >= MOST) return;
    std::vector<std::pair<Dream, const Board*>> all;
    for (const auto& [wish, b] : wishes) {
        Dream d = wish;
        const int glance = glances[wish.kind == Dream::TRADE];
        d.before = glance, d.after = worth(b, GLANCE), d.gain = points_of(d.after) - points_of(glance);
        all.push_back({d, &b});
    }
    std::stable_sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.first.gain > b.first.gain; });
    for (const auto& [d, b] : all) tried.push_back(d);
    for (const Dream::Kind kind : {Dream::PIECE, Dream::PAWN, Dream::TRADE}) {
        std::vector<Dream> best;
        std::map<Square, int> same;  // not only one piece
        for (const auto& [d, b] : all) {
            if (d.kind != kind || (kind == Dream::TRADE && d.steps > MEETS) || int(best.size()) == LONGER || (kind != Dream::TRADE && same[d.from]++ >= 2)) continue;
            Dream longer = d;
            longer.before = nows[kind == Dream::TRADE], longer.after = worth(*b, LOOK), longer.gain = points_of(longer.after) - points_of(longer.before);
            best.push_back(longer);
        }
        if (kind == Dream::TRADE && !best.empty()) {
            // The worst one, too: that's a trade to stay away from. And what trades
            // are worth here in general.
            std::vector<std::pair<Dream, const Board*>> trades;
            for (const auto& t : all) if (t.first.kind == kind) trades.push_back(t);
            const double usual = trades[trades.size() / 2].first.gain;
            std::erase_if(trades, [](const auto& t) { return t.first.steps > MEETS; });
            if (int(trades.size()) > LONGER) {
                Dream worst = trades.back().first;
                worst.before = nows[1], worst.after = worth(*trades.back().second, LOOK), worst.gain = points_of(worst.after) - points_of(worst.before);
                best.push_back(worst);
            }
            for (Dream& t : best) t.special = t.gain - usual;
        }
        std::stable_sort(best.begin(), best.end(), [](const Dream& a, const Dream& b) { return a.gain > b.gain; });
        for (int i = 0; i < int(best.size()) && kind != Dream::TRADE; ++i) if (i < TRY && best[i].gain > 0) play_for(best[i]);
        found.insert(found.end(), best.begin(), best.end());
    }
}

void Dreamer::play_for(Dream& d) {
    Board b = start;
    Square at = d.from;
    int own = 0;
    // (Not just "did they take there": en passant takes a pawn from the side.)
    const auto stands = [&](Square s) { return b.piece_on(s) != NO_PIECE && color_of(b.piece_on(s)) == us; };
    while (!is_over(b)) {
        if (b.side_to_move() != us) {
            const PlanLine& reply = ask(b, PLAY);
            if (reply.moves.empty()) break;
            const Move m = reply.moves[0];
            d.line.push_back(m);
            b.make_move(m);
            if (!stands(at)) return;  // taken
            if (at == d.to) { d.reached = true; break; }
            continue;
        }
        if (own++ == MOVES) return;
        // The next step, if the way is still free.
        const std::vector<Square> way = d.kind == Dream::PAWN ? std::vector<Square>() : way_to(b, at, d.to, 4);
        MoveList legal;
        generate_legal_moves(b, legal);
        Move step;
        for (Move m : legal) {
            if (m.from() != at || m.is_capture()) continue;
            if (d.kind == Dream::PAWN ? relative_rank(us, m.to()) <= relative_rank(us, d.to) && (step.is_null() || relative_rank(us, m.to()) > relative_rank(us, step.to())) : !way.empty() && m.to() == way[0]) step = m;
        }
        const PlanLine& best = ask(b, PLAY);
        if (best.moves.empty()) return;
        Move m = best.moves[0];
        if (!step.is_null() && step != m) {
            Board after = b;
            after.make_move(step);
            if (points_of(worth(after, PLAY)) >= points_of(worth(b, PLAY)) - STEP) m = step;
        }
        if (m.from() == at) at = m.to(), d.moves.push_back(m);
        // A rook moves along when the king castles.
        else if (m.flag() == KING_CASTLE && at == Square(m.to() + 1)) at = Square(m.to() - 1);
        else if (m.flag() == QUEEN_CASTLE && at == Square(m.to() - 2)) at = Square(m.to() + 1);
        d.line.push_back(m);
        b.make_move(m);
        if (!stands(at)) return;
    }
    if (!d.reached) return;
    d.cost = points_of(worth(start, 2 * LOOK)) - points_of(worth(b, LOOK));
    if (!is_fair(d)) return;
    if (const std::optional<Board> there = dreamed(start, d)) {
        // It's going to be told, so it's worth a longer look: is it still that good?
        const int before = worth(pass_from(start), CONFIRM), after = worth(*there, CONFIRM);
        d.confirmed = points_of(after) - points_of(before);
        // One more move, where the wish has come true.
        const Board again = pass_from(*there);
        if (there->in_check() || again.in_check() || is_over(again)) return;
        const PlanLine& then = ask(again, LOOK);
        d.next = then.moves, d.nextScore = then.score;
    }
}
