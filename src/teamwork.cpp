#include "teamwork.h"

#include <algorithm>
#include <cmath>

#include "bitboard.h"
#include "dream.h"
#include "line_words.h"
#include "move_facts.h"
#include "movegen.h"
#include "notation.h"
#include "patterns.h"
#include "plan_why.h"
#include "setup.h"
#include "squares.h"
#include "words.h"

namespace {
constexpr int MATE = 3000;

// With some pieces on other squares, and the same side to move.
std::optional<Board> moved(const Board& b, const std::vector<std::pair<Square, Square>>& pieces) {
    Setup s = setup_of(b);
    for (const auto& [from, to] : pieces) {
        if (s.squares[to] != NO_PIECE) return {};
        s.squares[to] = s.squares[from], s.squares[from] = NO_PIECE;
    }
    s.castling &= castling_possible(s);
    s.epSquare = NO_SQUARE;
    Board there;
    if (!setup_problem(s).empty() || !there.set_fen(setup_fen(s)) || is_over(there)) return {};
    return there;
}
// Would it attack something at once that is worth more, or that nobody protects?
// Then it's a tactic that is worth something there, and not that it's awake.
bool strikes(const Board& b, Square from, Square to) {
    const Piece p = b.piece_on(from);
    const Color us = color_of(p), them = opposite(us);
    const Bitboard gone = b.occupied() & ~square_bb(from);
    for (Bitboard t = piece_attacks(p, to, gone) & b.pieces(them); t;) {
        const Square s = pop_lsb(t);
        const PieceType hit = type_of(b.piece_on(s));
        if (hit == KING || (hit != PAWN && (int(hit) > int(type_of(p)) && !(type_of(p) == KNIGHT && hit == BISHOP))) || !(b.attackers_to(s, gone) & b.pieces(them))) return true;
    }
    return false;
}
int aiming(const Board& b, Color c, Square king) {
    const Bitboard ring = king_attacks(king) | square_bb(king);
    int n = 0;
    for (Bitboard p = b.pieces(c) & ~b.pieces(PAWN) & ~b.pieces(KING); p;) {
        const Square s = pop_lsb(p);
        n += (piece_attacks(b.piece_on(s), s, b.occupied()) & ring) != 0;
    }
    return n;
}
constexpr int VALUE[] = {100, 300, 300, 500, 900, 0};
int material(const Board& b, Color c) {
    int n = 0;
    for (Bitboard p = b.pieces(c); p;) n += VALUE[int(type_of(b.piece_on(pop_lsb(p))))];
    return n;
}

// One game, followed piece by piece: `now` says where each piece of the start
// stands in the end (NO_SQUARE: taken).
struct Followed {
    std::vector<Square> now = std::vector<Square>(SQUARE_NB, NO_SQUARE);
    std::vector<int> when = std::vector<int>(SQUARE_NB, 0);  // the own move that took it, or after which it left
    std::vector<Bitboard> hit = std::vector<Bitboard>(SQUARE_NB, 0);  // own pieces (as at the start) that attacked it
    std::vector<int> profit = std::vector<int>(SQUARE_NB, 0);  // of taking it: less if it's taken back
    int net = 0;                                             // material won in the end
};
constexpr std::size_t PLIES = 12;
Followed follow(const Board& start, std::vector<Move> line) {
    if (line.size() > PLIES) line.resize(PLIES);
    line = to_quiet_end(start, line);
    const Color us = start.side_to_move(), them = opposite(us);
    Followed f;
    std::vector<Square> who(SQUARE_NB, NO_SQUARE);  // which piece of the start stands there
    for (Bitboard p = start.occupied(); p;) { const Square s = pop_lsb(p); who[s] = f.now[s] = s; }
    Board b = start;
    // Who attacks what, with the piece that has just come to `s`?
    const auto mark = [&](Square s) {
        const Piece p = b.piece_on(s);
        if (who[s] == NO_SQUARE) return;
        for (Bitboard t = (type_of(p) == PAWN ? pawn_attacks(us, s) : piece_attacks(p, s, b.occupied())) & b.pieces(them); t;) if (const Square at = who[pop_lsb(t)]; at != NO_SQUARE) f.hit[at] |= square_bb(who[s]);
    };
    for (Bitboard p = start.pieces(us); p;) mark(pop_lsb(p));
    const auto go = [&](Square from, Square to) {
        const Square one = who[from];
        who[from] = NO_SQUARE, who[to] = one;
        if (one != NO_SQUARE) f.now[one] = to;
    };
    for (std::size_t i = 0; i < line.size(); ++i) {
        const Move m = line[i];
        const Color side = b.side_to_move();
        const Square victim = m.flag() == EP_CAPTURE ? Square(int(m.to()) + (side == WHITE ? -8 : 8)) : m.to();
        if (m.is_capture() && who[victim] != NO_SQUARE) {
            const bool back = i + 1 < line.size() && line[i + 1].to() == m.to();
            f.profit[who[victim]] = VALUE[int(type_of(b.piece_on(victim)))] - (back ? VALUE[int(type_of(b.piece_on(m.from())))] : 0);
        }
        if (m.is_capture() && who[victim] != NO_SQUARE) f.now[who[victim]] = NO_SQUARE, f.when[who[victim]] = int(i) / 2 + 1, who[victim] = NO_SQUARE;
        const bool castles = type_of(b.piece_on(m.from())) == KING && std::abs(file_of(m.to()) - file_of(m.from())) == 2;
        if (side == them && who[m.from()] != NO_SQUARE && !f.when[who[m.from()]]) f.when[who[m.from()]] = int(i) / 2 + 1;
        go(m.from(), m.to());
        if (castles) { const bool shorter = file_of(m.to()) > file_of(m.from()); go(Square(int(m.from()) + (shorter ? 3 : -4)), Square(int(m.from()) + (shorter ? 1 : -1))); }
        b.make_move(m);
        if (side == us) mark(m.to());
    }
    f.net = (material(b, us) - material(b, them)) - (material(start, us) - material(start, them));
    return f;
}
bool brings(const Board& start, const Followed& f, Aim::Kind kind, Square at) {
    const Color us = start.side_to_move();
    const bool taken = f.now[at] == NO_SQUARE;
    switch (kind) {
        case Aim::WINS_PIECE: return taken && f.net >= 200 && f.profit[at] >= 200;
        case Aim::WINS_PAWN: return taken && f.net >= 80 && f.profit[at] >= 80;
        case Aim::DRIVES_OFF: return taken || relative_rank(us, f.now[at]) > 3;
        default: return false;
    }
}
}  // namespace

bool matters(const Sleepers& s) { return s.gain >= Waker::WORTH && s.points >= 0.05; }

Board awake(const Board& calm, const Sleepers& s) { return moved(calm, s.woken).value_or(calm); }

Bitboard asleep(const Board& b, Color c) {
    const int row = c == WHITE ? 0 : 56;
    Bitboard all = 0;
    const auto at = [&](int file, PieceType p) { return b.pieces(c, p) & square_bb(Square(row + file)); };
    all |= at(1, KNIGHT) | at(6, KNIGHT) | at(2, BISHOP) | at(5, BISHOP);
    for (int file : {0, 7})
        if (at(file, ROOK) && (file_bb(file) & b.pieces(c, PAWN)) && !(rook_attacks(Square(row + file), b.occupied()) & b.pieces(c, ROOK))) all |= at(file, ROOK);
    return all;
}

Waker::Waker(const Board& calm) : start(calm) {
    if (is_over(calm)) { finished = true; return; }
    find();
}

void Waker::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    int cp = 0;
    if (!lines.empty()) cp = lines[0].score.mateIn ? (lines[0].score.mateIn > 0 ? MATE : -MATE) : lines[0].score.cp;
    answers[wanted.at.fen() + "|" + std::to_string(wanted.nodes)] = cp;
    find();
}

int Waker::worth(const Board& b, int nodes) {
    const auto known = answers.find(b.fen() + "|" + std::to_string(nodes));
    if (known != answers.end()) return known->second;
    wanted = {b, nodes};
    throw Missing();
}

std::optional<Sleepers> Waker::wake(Color side) {
    const int sign = side == start.side_to_move() ? 1 : -1;
    Sleepers s;
    s.side = side;
    // Knights and bishops first: they are often what shuts the rook in.
    std::vector<Square> who;
    for (Bitboard p = asleep(start, side) & ~start.pieces(ROOK); p;) who.push_back(pop_lsb(p));
    for (Bitboard p = asleep(start, side) & start.pieces(ROOK); p;) who.push_back(pop_lsb(p));
    for (Square from : who) {
        if (int(s.woken.size()) == PIECES) break;
        const Board now = awake(start, s);
        Square place = NO_SQUARE;
        int best = -2 * MATE, moves = 0;
        for (Bitboard t = ~now.occupied(); t;) {
            const Square to = pop_lsb(t);
            const std::vector<Square> way = way_to(now, from, to, 2);
            if (way.empty() || strikes(now, from, to)) continue;
            std::vector<std::pair<Square, Square>> all = s.woken;
            all.push_back({from, to});
            const auto b = moved(start, all);
            if (!b) continue;
            if (const int cp = sign * worth(*b, GLANCE); cp > best) best = cp, place = to, moves = int(way.size());
        }
        if (place != NO_SQUARE) s.woken.push_back({from, place}), s.moves += moves;
    }
    if (s.woken.empty()) return {};
    const auto b = moved(start, s.woken);
    if (!b) return {};
    for (int nodes : {LOOK, CONFIRM}) {
        const int before = sign * worth(start, nodes), after = sign * worth(*b, nodes);
        const double points_more = points({after, 0}) - points({before, 0});
        if (nodes == LOOK || after - before < s.gain) s.gain = after - before;
        if (nodes == LOOK || points_more < s.points) s.points = points_more;
        if (!matters(s)) return {};
    }
    return s;
}

void Waker::find() {
    try {
        if (std::abs(worth(start, LOOK)) < DECIDED) {
            other = wake(opposite(start.side_to_move()));
            reached = 0.5;
            own = wake(start.side_to_move());
        }
        finished = true;
    } catch (const Missing&) {}
}

std::vector<Aim> find_aims(const Board& start, const std::vector<std::vector<Move>>& games) {
    std::vector<Aim> aims;
    if (games.size() < 3) return aims;
    const Color us = start.side_to_move(), them = opposite(us);
    std::vector<Followed> all;
    for (const std::vector<Move>& g : games) all.push_back(follow(start, g));
    const auto look_at = [&](Aim::Kind kind, Square at) {
        Aim a;
        a.kind = kind, a.at = at, a.soonest = int(PLIES);
        std::vector<int> attacks(SQUARE_NB, 0);
        int n = 0;
        for (const Followed& f : all) {
            if (!brings(start, f, kind, at)) continue;
            ++n;
            a.soonest = std::min(a.soonest, f.when[at]);
            for (Bitboard p = f.hit[at]; p;) ++attacks[pop_lsb(p)];
        }
        a.share = double(n) / int(all.size());
        if (a.share < (kind == Aim::DRIVES_OFF ? 0.75 : 1) || a.soonest > SOON + (kind == Aim::DRIVES_OFF)) return;
        for (int s = 0; s < SQUARE_NB; ++s) if (attacks[s] * 2 > n) a.team |= square_bb(Square(s));
        aims.push_back(a);
    };
    std::vector<Square> officers, pawns;
    for (Bitboard p = start.pieces(them) & ~start.pieces(KING); p;) { const Square s = pop_lsb(p); (type_of(start.piece_on(s)) == PAWN ? pawns : officers).push_back(s); }
    std::stable_sort(officers.begin(), officers.end(), [&](Square a, Square b) { return VALUE[int(type_of(start.piece_on(a)))] > VALUE[int(type_of(start.piece_on(b)))]; });
    for (Square s : officers) look_at(Aim::WINS_PIECE, s);
    for (Square s : officers) if (relative_rank(us, s) <= 3 && std::none_of(aims.begin(), aims.end(), [&](const Aim& a) { return a.at == s; })) look_at(Aim::DRIVES_OFF, s);
    for (Square s : pawns) look_at(Aim::WINS_PAWN, s);
    return aims;
}
bool brings(const Board& start, const std::vector<Move>& line, const Aim& aim) { return brings(start, follow(start, line), aim.kind, aim.at); }

std::vector<std::vector<Move>> good_answers(const std::vector<Move>& before, const std::vector<PlanLine>& after) {
    std::vector<std::vector<Move>> all;
    for (const PlanLine& l : after) {
        if (l.moves.empty() || points(after[0].score) - points(l.score) > GOOD_ANSWER) continue;
        all.push_back(before);
        all.back().insert(all.back().end(), l.moves.begin(), l.moves.end());
    }
    return all;
}
std::vector<Aim> holding(const Board& start, std::vector<Aim> aims, const std::vector<std::vector<Move>>& answers) {
    std::vector<Followed> all;
    for (const std::vector<Move>& a : answers) all.push_back(follow(start, a));
    std::erase_if(aims, [&](const Aim& a) { return all.empty() || !std::all_of(all.begin(), all.end(), [&](const Followed& f) { return brings(start, f, a.kind, a.at); }); });
    return aims;
}

double king_share(const Board& start, const std::vector<std::vector<Move>>& games) {
    const Color us = start.side_to_move(), them = opposite(us);
    int all = 0, at_king = 0;
    for (const std::vector<Move>& game : games) {
        Board b = start;
        for (std::size_t i = 0; i < game.size() && i < 10; ++i) {
            const Move m = game[i];
            if (i % 2 == 0 && !b.in_check() && !(i && game[i - 1].to() == m.to())) {
                const Square k = b.king_square(them);
                const Board after = played(b, {m});
                ++all;
                at_king += after.in_check() || aiming(after, us, k) > aiming(b, us, k) || (king_attacks(k) & square_bb(m.to()));
            }
            b.make_move(m);
        }
    }
    return all ? double(at_king) / all : 0;
}

std::string sleepers_text(const Board& calm, const Sleepers& s, Color you, int cp) {
    Bitboard who = 0;
    for (const auto& [from, to] : s.woken) who |= square_bb(from);
    const bool many = s.woken.size() > 1, own = s.side == you;
    const std::string list = yours(whats_on(calm, who));  // "your knight on b8 and rook on a8"
    const std::string moves = s.moves == 1 ? "one move" : "about " + number_text(s.moves) + " moves";
    // How much that matters depends on the lines: see lines_of (patterns.h).
    const Lines lines = calm.game_phase() >= 18 ? lines_of(calm) : Lines::BETWEEN;
    const std::string pawns = std::to_string(std::popcount(calm.pieces(PAWN))) + " pawns";
    // A pawn of yours that could open one right away. (Else both would be told: "closed", and
    // "these two can take each other".)
    Square own_take = NO_SQUARE;
    for (Bitboard p = calm.pieces(you, PAWN); p && !own;) if (const Square at = pop_lsb(p); pawn_attacks(you, at) & calm.pieces(s.side, PAWN)) own_take = at;
    if (own) return capital(list) + (many ? " aren't" : " isn't") + " playing yet, and you miss " + (many ? "them" : "it") + "." + (lines == Lines::OPEN ? " With only " + pawns + " left the lines are open, and then that hurts most." : "");
    const std::string open = lines == Lines::OPEN ? " With only " + pawns + " left the lines are open, and then that hurts most." : lines == Lines::CLOSED ? " Open a line for that: " + (own_take == NO_SQUARE ? std::string("so far the pawns keep the position closed.") : "your pawn on " + square_to_string(own_take) + " can take on " + square_to_string(lsb(pawn_attacks(you, own_take) & calm.pieces(s.side, PAWN))) + " already.") : "";
    std::string text = name_of(s.side) + "'s " + list.substr(5) + (many ? " aren't" : " isn't") + " playing yet";
    // Who has more in play at this moment? (Without the kings.)
    const auto playing = [&](Color c) { return std::popcount(calm.pieces(c) & ~calm.pieces(PAWN) & ~calm.pieces(KING) & ~asleep(calm, c)); };
    const int yours_ = playing(you), theirs = playing(s.side);
    if (yours_ > theirs) return text + ": at the moment " + number_text(yours_) + (yours_ > 1 ? " of your pieces are" : " of your pieces is") + " in play against " + number_text(theirs) + " of " + name_of(s.side) + "'s. That lasts for " + moves + "." + open;
    text += cp >= 50 && cp - s.gain < 30 ? ", and that is where most of your advantage comes from." : ".";
    return text + " " + name_of(s.side) + " needs " + moves + " to bring " + (many ? "them" : "it") + " in." + open;
}

namespace {
constexpr std::size_t LONGEST = 11;  // plies of the line

std::string bold(const Board& b, Move m) { return "**" + move_text(b, m) + "**"; }
Bitboard hits(const Board& b, Square s) {
    const Piece p = b.piece_on(s);
    return type_of(p) == PAWN ? pawn_attacks(color_of(p), s) : piece_attacks(p, s, b.occupied());
}
std::string kind_at(const Board& b, Square s) { return word_of(type_of(b.piece_on(s))); }

// A quiet move that attacks what stands on `at` and wins something there if it
// stays, and that isn't simply lost: with it, the piece can be chased away.
std::vector<Move> chasers(const Board& b, Square at, Color us) {
    std::vector<Move> all;
    if (b.side_to_move() != us && b.in_check()) return all;  // they can't just pass
    const Board mine = b.side_to_move() == us ? b : pass_from(b);
    if (is_over(mine) || mine.in_check() || exchange(mine, at, us) >= 100) return all;
    MoveList moves;
    generate_legal_moves(mine, moves);
    for (Move m : moves) {
        if (m.is_capture() || m.is_promotion() || type_of(mine.piece_on(m.from())) == KING) continue;
        const Board after = played(mine, {m});
        if ((hits(after, m.to()) & square_bb(at)) && exchange(after, at, us) >= 100 && exchange(after, m.to(), opposite(us)) <= 0) all.push_back(m);
    }
    return all;
}
struct Step { std::size_t at; std::string text; };
std::string told_together(const std::vector<std::string>& told) {
    std::string text;
    for (std::size_t i = 0; i < told.size(); ++i) text += (i ? i + 1 == told.size() ? (told.size() > 2 || told[0].find(", ") != std::string::npos ? ", and " : " and ") : ", " : "") + told[i];
    return text + ".";
}
// Several things that are won one after the other: that is one plan.
std::optional<TeamPlan> several(const Board& start, const std::vector<Move>& full, const std::vector<Board>& at, const std::vector<Aim>& aims) {
    const Color us = start.side_to_move(), them = opposite(us);
    const Followed f = follow(start, full);
    struct Won { std::size_t ply; Aim aim; };
    std::vector<Won> won;
    int worth = 0;
    for (const Aim& a : aims) {
        if ((a.kind != Aim::WINS_PIECE && a.kind != Aim::WINS_PAWN) || !brings(start, f, a.kind, a.at)) continue;
        const std::size_t ply = std::size_t(f.when[a.at] - 1) * 2;
        if (ply + 1 >= at.size()) continue;
        won.push_back({ply, a}), worth += f.profit[a.at];
    }
    std::sort(won.begin(), won.end(), [](const Won& a, const Won& b) { return a.ply < b.ply; });
    // (Not only the best move, and it all has to stay won.)
    if (won.size() < 2 || won.back().ply == 0 || f.net < worth * 8 / 10) return {};
    TeamPlan plan;
    Bitboard targets = 0;
    std::vector<std::string> told;
    for (const Won& w : won) {
        plan.squares |= square_bb(w.aim.at);
        plan.moves.push_back(full[w.ply]);
        plan.aims.push_back(w.aim);
        targets |= square_bb(w.aim.at);
        std::string text = bold(at[w.ply], full[w.ply]) + " takes the " + piece_on_text(at[w.ply], full[w.ply].to());
        // Why can't it be taken back? That is what holds the plan together.
        const Board& after = at[w.ply + 1];
        const Bitboard back = after.attackers_to(full[w.ply].to()) & after.pieces(them), held = back & after.pinned_pieces(them);
        if (held && held == back) text += " (" + whats_on(after, held) + " can't take back, because " + (std::popcount(held) > 1 ? "they're" : "it's") + " pinned to the king)";
        told.push_back(text);
    }
    const int behind = material(start, them) - material(start, us);
    plan.goal = std::string(behind >= 200 ? "Win your material back, one thing after another: " : "Win material, one thing after another: ") + whats_on(start, targets) + ".";
    if (behind >= 200) plan.why = "You're behind in material, so don't give " + name_of(them) + " time: each of your moves should take something or threaten something.";
    plan.together = told_together(told);
    return plan;
}
}  // namespace

std::optional<TeamPlan> team_plan(const Board& start, const std::vector<Move>& full, const std::vector<Aim>& aims) {
    const Color us = start.side_to_move(), them = opposite(us);
    const std::vector<Move> line(full.begin(), full.begin() + std::ptrdiff_t(std::min(full.size(), LONGEST)));
    std::vector<Board> at{start};
    for (Move m : line) { Board b = at.back(); b.make_move(m); at.push_back(b); }
    if (const auto plan = several(start, full, at, aims)) return plan;
    for (const Aim& aim : aims) {
        if (!brings(start, full, aim)) continue;
        // Where the target stands before each move, and what ends it.
        std::vector<Square> where{aim.at};
        std::size_t end = line.size();
        bool taken = false;
        for (std::size_t i = 0; i < line.size() && end == line.size(); ++i) {
            const Square s = where.back();
            if (i % 2 == 0 && line[i].to() == s) end = i, taken = true;
            else if (i % 2 && line[i].from() == s && aim.kind == Aim::DRIVES_OFF) end = i;
            else where.push_back(i % 2 && line[i].from() == s ? line[i].to() : s);
        }
        if (end == line.size() || end == 0) continue;
        TeamPlan plan;
        plan.aims = {aim}, plan.squares = square_bb(aim.at);
        const std::string target = piece_on_text(start, aim.at), name = kind_at(start, aim.at);
        std::vector<Step> steps;
        std::vector<std::size_t> part;  // the moves that belong to it
        const std::string takes = taken ? bold(at[end], line[end]) + " takes it" : "";
        if (taken) part.push_back(end);
        // Driven away: by whom?
        if (!taken) {
            const Square s = where.back();
            if (exchange(at[end], s, us) >= 100 && exchange(at[end - 1], s, us) < 100) part.push_back(end - 1), steps.push_back({end - 1, "chases it away"});
            else {
                const std::vector<Move> ways = chasers(at[end], s, us);
                if (ways.empty()) continue;
                const Move way = ways[0];
                const std::string by = "the " + piece_on_text(at[end], way.from()), there = square_to_string(way.to());
                std::size_t made = line.size();
                for (std::size_t i = 0; i < end && made == line.size(); i += 2) {
                    const std::vector<Move> before = chasers(at[i], where[i], us);
                    if (std::find(before.begin(), before.end(), way) == before.end()) {
                        const std::vector<Move> after = chasers(at[i + 1], where[i], us);
                        if (std::find(after.begin(), after.end(), way) != after.end()) made = i;
                    }
                }
                if (made == line.size()) continue;
                const Move m = line[made];
                const bool room = m.from() == way.to() || (between_bb(way.from(), way.to()) & square_bb(m.from()));
                steps.push_back({made, room ? "makes room for " + by + ": on " + there + " it attacks the " + name : m.to() == way.from() ? "brings the " + kind_at(at[end], way.from()) + " to " + square_to_string(way.from()) + ", and from there it can go on to " + there + " and attack the " + name
                                                                                                                               : "lets " + by + " go to " + there + " and attack the " + name});
                part.push_back(made);
                plan.squares |= square_bb(way.from()) | square_bb(way.to());
            }
        }
        // And what helps. From the back, as a move may only help another one.
        for (std::size_t i = end; i-- > 0;) {
            if (i % 2 || std::find(part.begin(), part.end(), i) != part.end() || at[i].in_check()) continue;
            const Move m = line[i];
            const Square t = where[i];
            const Board &before = at[i], &after = at[i + 1];
            std::string text;
            if (m.is_capture() && m.flag() != EP_CAPTURE && (hits(before, m.to()) & square_bb(t))) text = "takes the " + piece_on_text(before, m.to()) + ", which protected it";
            else if ((hits(after, m.to()) & square_bb(t)) && !(hits(before, m.from()) & square_bb(t))) text = "attacks it";
            else
                for (Bitboard p = after.pieces(us) & ~after.pieces(PAWN) & ~after.pieces(KING) & ~square_bb(m.to()); p && text.empty();) {
                    const Square s = pop_lsb(p);
                    if ((hits(after, s) & square_bb(t)) && !(hits(before, s) & square_bb(t))) text = "opens the line from the " + piece_on_text(after, s) + " to it";
                }
            for (std::size_t j : part) {
                if (!text.empty() || j <= i) continue;
                const Bitboard path = type_of(at[j].piece_on(line[j].from())) == KNIGHT ? 0 : between_bb(line[j].from(), line[j].to());
                if (line[j].from() == m.to()) text = "is on the way to " + bold(at[j], line[j]);
                else if ((path | square_bb(line[j].to())) & square_bb(m.from())) text = "makes room for " + bold(at[j], line[j]);
            }
            if (!text.empty()) part.push_back(i), steps.push_back({i, text});
        }
        // One move alone is no plan.
        if (steps.empty()) continue;
        std::sort(steps.begin(), steps.end(), [](const Step& a, const Step& b) { return a.at < b.at; });
        std::vector<std::string> told;
        for (const Step& s : steps) told.push_back(bold(at[s.at], line[s.at]) + " " + s.text), plan.moves.push_back(line[s.at]), plan.squares |= square_bb(line[s.at].to());
        if (taken) told.push_back(takes), plan.moves.push_back(line[end]);
        plan.together = told_together(told);
        plan.goal = aim.kind == Aim::DRIVES_OFF ? (taken ? "Get rid of the " + target + "." : "Drive the " + target + " away.") : "Win the " + target + ".";
        // Why that one?
        const std::string they = name_of(them);
        if (aim.kind == Aim::DRIVES_OFF) {
            Bitboard close = 0, over = 0;
            for (Bitboard p = start.pieces(them) & ~start.pieces(PAWN) & ~start.pieces(KING); p;) {
                const Square s = pop_lsb(p);
                if (hits(start, s) & (king_attacks(start.king_square(us)) | square_bb(start.king_square(us)))) close |= square_bb(s);
                if (relative_rank(us, s) <= 3) over |= square_bb(s);
            }
            if (close == square_bb(aim.at)) plan.why = "It's the only piece " + they + " has that is aimed at your king.";
            else if (close & square_bb(aim.at)) plan.why = "It's one of the " + number_text(std::popcount(close)) + " pieces " + they + " has that are aimed at your king.";
            else if (over == square_bb(aim.at)) plan.why = "It's the only piece " + they + " has in your half of the board.";
        } else plan.why = capital(who_protects(start, aim.at)) + ".";
        return plan;
    }
    return {};
}

std::string joining_text(const Board& start, const std::vector<Move>& line, Bitboard who) {
    Board b = start;
    std::vector<std::string> told;
    for (std::size_t i = 0; i < line.size() && i < LONGEST; ++i) {
        const Move m = line[i];
        if (i % 2 == 0 && (who & square_bb(m.from()))) {
            told.push_back(bold(b, m) + " brings the " + piece_on_text(b, m.from()) + " out");
            who &= ~square_bb(m.from());
        } else if (i % 2 == 0 && type_of(b.piece_on(m.from())) == KING && std::abs(file_of(m.to()) - file_of(m.from())) == 2) {
            const Square rook = Square(int(m.from()) + (file_of(m.to()) > file_of(m.from()) ? 3 : -4));
            if (who & square_bb(rook)) told.push_back(bold(b, m) + " brings the " + piece_on_text(b, rook) + " out"), who &= ~square_bb(rook);
        } else if (i % 2) who &= ~square_bb(m.to());  // taken there
        b.make_move(m);
    }
    return told.empty() ? "" : told_together(told);
}
