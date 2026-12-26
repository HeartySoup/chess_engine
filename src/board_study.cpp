#include "board_study.h"

#include <algorithm>
#include <bit>

#include "evaluate.h"
#include "explain.h"
#include "move_facts.h"
#include "movegen.h"
#include "review.h"
#include "search.h"
#include "setup.h"
#include "squares.h"
#include "why_lost.h"
#include "words.h"

namespace {

constexpr int VALUE[] = {100, 300, 300, 500, 900, 10000};
constexpr int A_PAWN = 90, MOST = 2000;  // centipawns; a mate counts as MOST
int value_of(const Board& b, Square s) { return VALUE[int(type_of(b.piece_on(s)))]; }
bool game_over(const Board& b) {
    MoveList legal;
    generate_legal_moves(b, legal);
    return legal.size() == 0 || b.is_insufficient_material();
}
std::vector<Move> joined(Move first, const std::vector<Move>& rest) {
    std::vector<Move> all{first};
    all.insert(all.end(), rest.begin(), rest.end());
    return all;
}
// `b` with `side` to move; and with the right move number for the text.
Board turn_of(const Board& b, Color side) {
    if (b.side_to_move() == side) return b;
    Board next = passed_position(b);
    if (side == BLACK) return next;
    std::string fen = next.fen();
    fen = fen.substr(0, fen.rfind(' ') + 1) + std::to_string(b.fullmove_number() + 1);
    Board numbered;
    return numbered.set_fen(fen) ? numbered : next;
}
// The squares that a piece can get to in three moves, without being lost on the way.
Bitboard reach(const Board& b, Square s) {
    const Piece p = b.piece_on(s);
    const Color c = color_of(p), them = opposite(c);
    const Bitboard occ = b.occupied() & ~square_bb(s);
    Bitboard bad = pawn_attacks_of(b, them);
    for (int i = 0; i < SQUARE_NB; ++i) {
        const Square at = Square(i);
        if (bad & square_bb(at)) continue;
        const Bitboard by = b.attackers_to(at, occ) & b.pieces(them), held = b.attackers_to(at, occ) & b.pieces(c) & ~square_bb(s);
        if (!by) continue;
        int cheapest = 20000;
        for (Bitboard x = by; x;) cheapest = std::min(cheapest, value_of(b, pop_lsb(x)));
        if (!held || cheapest < value_of(b, s)) bad |= square_bb(at);
    }
    Bitboard all = square_bb(s), edge = all;
    for (int i = 0; i < 3; ++i) {
        Bitboard next = 0;
        while (edge) next |= piece_attacks(p, pop_lsb(edge), occ);
        edge = next & ~occ & ~bad & ~all;
        all |= edge;
    }
    return all & ~square_bb(s);
}

// The line up to where the side that plays line[first] has won something, and
// the other one doesn't get it back at once. What comes later has nothing to
// do with it any more. Empty if it wins nothing.
std::vector<Move> until_won(const Board& at, const std::vector<Move>& line, int first) {
    const std::vector<Move> all = to_quiet_end(at, line);
    const LineStory whole = tell(at, all, first);
    if (whole.empty()) return {};
    if (whole.mateIn) return all;
    const int amount = material_won(at, all, first);
    for (std::size_t n = std::size_t(first) + 1; n < all.size(); n += 2) {
        if (all[n].is_capture() || (n + 1 < all.size() && all[n + 1].is_capture())) continue;
        const std::vector<Move> part(all.begin(), all.begin() + n);
        if (material_won(at, part, first) >= std::max(A_PAWN, amount * 2 / 3) && !tell(at, part, first).empty()) return part;
    }
    return all;
}
// "Black wins the queen: 14... Rb8 traps the queen."
std::string story_of(const Board& at, const std::vector<Move>& line, int first) {
    if (line.empty()) return "";
    LineStory story = tell(at, line, first);
    if (story.empty()) return "";
    // Names that say nothing to a player who looks for the reason.
    std::erase_if(story.how, [](const std::string& h) { return h.find("clears the way for another") != std::string::npos || h.find("gives up material on purpose") != std::string::npos; });
    const Color side = first % 2 ? opposite(at.side_to_move()) : at.side_to_move();
    return story.sentence(name_of(side));
}
// If nothing is lost by it: what the answer does that hurts. "Black answers
// 14... Nb4, which attacks the queen."
std::string answer_text(const Board& at, const std::vector<Move>& line) {
    if (line.size() < 2) return "";
    Board after = at;
    after.make_move(line[0]);
    const std::vector<MoveFact> facts = move_facts(after, line[1], {line.begin() + 2, line.end()}, line[0]);
    if (facts.empty() || facts[0].weight < 60) return "";  // (a pawn that is attacked isn't enough)
    switch (facts[0].kind) {
        case MoveFact::SAVES: case MoveFact::PROTECTS: case MoveFact::BLOCKS: case MoveFact::TAKES_BACK: case MoveFact::CASTLES: case MoveFact::DEVELOPS: case MoveFact::CONNECTS: case MoveFact::MAKES_ROOM: case MoveFact::TRADES: case MoveFact::TAKES: return "";
        default: return name_of(after.side_to_move()) + " answers " + move_text(after, line[1]) + ", which " + facts[0].text + ".";
    }
}
int room_of(const Board& b, Square from, Square at) {
    const Piece p = b.piece_on(from);
    const Color c = color_of(p);
    const Bitboard gone = square_bb(from);
    return std::popcount(piece_attacks(p, at, b.occupied() & ~gone) & ~(b.pieces(c) & ~gone) & ~pawn_attacks_of(b, opposite(c)));
}

}  // namespace

BoardStudent::BoardStudent(const Board& start_, const std::vector<Move>& planned_) : start(start_), planned(planned_) {
    try { study(); finished = true; } catch (const Missing&) {}
}

std::vector<Move> BoardStudent::planned_moves(const GamePlan& plan) {
    std::vector<Move> moves;
    const auto add = [&](Move m) { if (plan.line.empty() || m != plan.line[0]) moves.push_back(m); };
    for (std::size_t i = 2; i < plan.line.size() && i <= 4; i += 2) add(plan.line[i]);
    if (!plan.themes.empty() && is_clear(plan.themes[0]))
        for (const Theme::Role& r : plan.themes[0].roles) if (!r.moves.empty()) add(r.moves[0]);
    return moves;
}

const PlanLine& BoardStudent::ask(const Board& at, int nodes) {
    const auto known = answers.find(at.fen() + "|" + std::to_string(nodes));
    if (known != answers.end()) return known->second;
    wanted = {at, nodes};
    throw Missing();
}

void BoardStudent::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    answers[wanted.at.fen() + "|" + std::to_string(wanted.nodes)] = lines.empty() ? PlanLine() : lines[0];
    try { study(); finished = true; } catch (const Missing&) {}
}

double BoardStudent::progress() const { return finished ? 1 : std::min(0.95, double(answers.size()) / 60); }

int BoardStudent::worth(const Board& at, Color side, int nodes, std::vector<Move>* line) {
    int cp = 0;
    if (game_over(at)) cp = at.in_check() ? -MOST : 0;
    else {
        const PlanLine& l = ask(at, nodes);
        cp = l.score.mateIn ? (l.score.mateIn > 0 ? MOST : -MOST) : std::clamp(l.score.cp, -MOST, MOST);
        if (line) *line = l.moves;
    }
    return at.side_to_move() == side ? cp : -cp;
}

void BoardStudent::study() {
    found = {};
    placed.clear();
    found.start = start;
    found.labels = board_labels(start);
    if (game_over(start)) return;
    if (!start.in_check()) {  // nobody can wait then
        try_captures();
        try_squares();
        try_shots();
        try_places();
        try_ideas();
    }
    std::stable_sort(found.labels.begin(), found.labels.end(), [](const BoardLabel& x, const BoardLabel& y) { return x.weight > y.weight; });
}

void BoardStudent::try_captures() {
    for (const Color c : {start.side_to_move(), opposite(start.side_to_move())}) {
        const Color owner = opposite(c);
        const Board at = turn_of(start, c), waits = turn_of(start, owner);
        if (at.in_check() || waits.in_check()) continue;
        MoveList legal;
        generate_legal_moves(at, legal);
        for (Bitboard p = start.pieces(owner) & ~start.pieces(KING); p;) {
            const Square s = pop_lsb(p);
            if (!start.is_attacked(s, c)) continue;
            const int count = exchange(start, s, c);
            const bool looksWon = count >= A_PAWN;
            // The cheapest piece of each kind takes it.
            std::vector<Move> takes;
            for (Move m : legal) {
                if (m.to() != s || !m.is_capture() || (m.is_promotion() && m.promotion_type() != QUEEN)) continue;
                if (std::none_of(takes.begin(), takes.end(), [&](Move o) { return start.piece_on(o.from()) == start.piece_on(m.from()); })) takes.push_back(m);
            }
            if (takes.empty()) continue;
            std::sort(takes.begin(), takes.end(), [&](Move x, Move y) { return value_of(start, x.from()) < value_of(start, y.from()); });
            if (takes.size() > 3) takes.resize(3);
            // Quickly first, and then again for what will be told.
            const auto best_of = [&](int nodes, Move& best, std::vector<Move>& line) {
                int gain = -2 * MOST;
                const int base = worth(waits, c, nodes);
                for (Move m : takes) {
                    Board after = at;
                    after.make_move(m);
                    std::vector<Move> answer;
                    const int g = worth(after, c, nodes, &answer) - base;
                    if (g > gain) { gain = g; best = m; line = joined(m, answer); }
                }
                return gain;
            };
            Move best;
            std::vector<Move> line;
            const int first = best_of(QUICK, best, line);
            if (!(first >= WINS || (looksWon && first <= LOSES))) continue;
            const int sure = best_of(SURE, best, line);
            const std::vector<Move> end = to_quiet_end(at, line);
            const double size = value_of(start, s) / 30.0;
            const std::string how = move_text(at, best);
            Bitboard squares = square_bb(s);
            if (sure >= WINS && first >= WINS && material_won(at, end, 0) >= A_PAWN) {
                if (!looksWon) {
                    Move same;
                    std::vector<Move> other;
                    if (sure < WINS_ANYWAY || best_of(LONG, same, other) < WINS_ANYWAY || same != best) continue;
                }
                BoardLabel l{BoardLabel::HANGING, s, c, 50 + size, "", "", squares, {best}, true};
                if (looksWon) l.here = count_text(start, s) + " " + how + " wins it.";
                else {
                    l.kind = BoardLabel::BADLY_GUARDED;
                    l.weight += 15;
                    const int a = count_attackers(start, s, c), d = count_attackers(start, s, owner);
                    l.here = "By counting it's safe (attackers: " + std::to_string(a) + ", protectors: " + std::to_string(d) + "). But " + how + " wins something.";
                    l.hidden = paper_guard(start, s, &squares);
                    std::vector<Move> shown = until_won(at, line, 0);
                    if (l.hidden.empty()) l.hidden = why_no_taking_back(at, best, shown);
                    if (l.hidden.empty()) l.hidden = story_of(at, shown, 0);
                    l.squares = squares;
                    l.moves = shown.empty() ? std::vector<Move>{best} : shown;
                }
                found.labels.push_back(l);
            } else if (looksWon && sure <= LOSES && first <= LOSES) {
                if (line.size() < 2) continue;
                Move same;
                std::vector<Move> other;
                if (best_of(LONG, same, other) > LOSES) continue;
                const std::vector<Move> won = until_won(at, line, 1);
                BoardLabel l{BoardLabel::POISONED, s, owner, 55 + size, count_text(start, s) + " But taking it is bad.", "", squares, won.empty() ? std::vector<Move>(line.begin(), line.begin() + 2) : won, true};
                std::string wrong = story_of(at, won, 1);
                if (wrong.empty()) wrong = answer_text(at, line);
                Board after = at;
                after.make_move(best);
                l.hidden = "After " + how + ", " + (!wrong.empty() ? wrong : move_text(after, line[1]) + " is a strong answer.");
                found.labels.push_back(l);
            }
        }
    }
}

// It has a protector, and that one doesn't take back, or not for long. What
// happens if it does?
std::string BoardStudent::why_no_taking_back(const Board& at, Move takes, std::vector<Move>& line) {
    Board after = at;
    after.make_move(takes);
    MoveList legal;
    generate_legal_moves(after, legal);
    Move back;
    int cheapest = 20000;
    for (Move m : legal)
        if (m.to() == takes.to() && m.is_capture() && value_of(after, m.from()) < cheapest) { back = m; cheapest = value_of(after, m.from()); }
    if (back.is_null()) return after.in_check() ? "It's check, and nothing may take back." : "The protectors aren't allowed to take back.";
    Board then = after;
    then.make_move(back);
    if (game_over(then)) return "";
    std::vector<Move> answer;
    worth(then, at.side_to_move(), SURE, &answer);
    std::vector<Move> all{takes, back};
    all.insert(all.end(), answer.begin(), answer.end());
    const std::vector<Move> won = until_won(at, all, 0);
    if (won.size() < 3) return "";
    const std::string story = story_of(at, won, 2);
    if (story.empty()) return "";
    line = won;
    return "If " + name_of(after.side_to_move()) + " takes back with " + move_text(after, back) + ", " + story;
}

void BoardStudent::try_squares() {
    for (const Color c : {start.side_to_move(), opposite(start.side_to_move())}) {
        const Color them = opposite(c);
        const std::vector<Pin> pins = pins_on(start, them);
        if (pins.empty()) continue;
        const Board at = turn_of(start, c), waits = turn_of(start, them);
        if (at.in_check() || waits.in_check()) continue;
        MoveList legal;
        generate_legal_moves(at, legal);
        Bitboard told = 0;
        for (Move m : legal) {
            const PieceType t = type_of(start.piece_on(m.from()));
            const Square s = m.to();
            if (t == PAWN || t == KING || m.is_capture() || relative_rank(c, s) < 3 || (told & square_bb(s))) continue;
            Board after = at;
            after.make_move(m);
            if (exchange(after, s, them) < A_PAWN) continue;
            // Which of the pieces that guard it are pinned (still), and is it safe but for them?
            Bitboard bound = 0;
            Pin pin{};
            for (const Pin& p : pins_on(after, them)) {
                if (!(after.attackers_to(s) & square_bb(p.piece)) || (line_bb(p.by, p.behind) & square_bb(s))) continue;
                bound |= square_bb(p.piece);
                pin = p;
            }
            if (!bound || exchange(after, s, them, bound) >= A_PAWN) continue;
            const auto gain = [&](int nodes) { return worth(after, c, nodes) - worth(waits, c, nodes); };
            if (gain(QUICK) < 0 || gain(SURE) < 0) continue;
            told |= square_bb(s);
            found.labels.push_back({BoardLabel::WEAK_SQUARE, s, c, 48, "The " + piece_on_text(start, m.from()) + " can go there.",
                "The " + piece_on_text(after, pin.piece) + " seems to guard it, but it's pinned to the " + piece_on_text(after, pin.behind) + " by the " + piece_on_text(after, pin.by) + ".",
                square_bb(s) | square_bb(m.from()) | square_bb(pin.piece) | square_bb(pin.by) | square_bb(pin.behind), {m}, true});
        }
    }
}

// Moves that attack two things at once, or one with another behind it. By
// counting they are safe; whether they win something, the engine has to say.
void BoardStudent::try_shots() {
    for (const Color c : {start.side_to_move(), opposite(start.side_to_move())}) {
        const Color them = opposite(c);
        const Board at = turn_of(start, c), waits = turn_of(start, them);
        if (at.in_check() || waits.in_check()) continue;
        struct Shot { Move m; Square on; Bitboard targets; int size; bool line; };
        std::vector<Shot> shots;
        MoveList legal;
        generate_legal_moves(at, legal);
        for (Move m : legal) {
            const PieceType t = type_of(start.piece_on(m.from()));
            if (t == KING || m.is_capture() || m.is_promotion() || !see_at_least(at, m, 0)) continue;
            Board after = at;
            after.make_move(m);
            const Piece p = after.piece_on(m.to());
            const Bitboard hits = piece_attacks(p, m.to(), after.occupied()) & after.pieces(them);
            const auto worthy = [&](Square s) { return value_of(after, s) > VALUE[int(t)] || (type_of(after.piece_on(s)) != PAWN && !(after.attackers_to(s) & after.pieces(them))); };
            Bitboard big = 0;
            for (Bitboard h = hits; h;) { const Square s = pop_lsb(h); if (worthy(s)) big |= square_bb(s); }
            const auto size = [&](Bitboard targets) {  // what's lost is the smaller one
                int least = 20000;
                while (targets) least = std::min(least, value_of(after, pop_lsb(targets)));
                return least;
            };
            if (std::popcount(big) >= 2) { shots.push_back({m, m.to(), big, size(big), false}); continue; }
            if (t != BISHOP && t != ROOK && t != QUEEN) continue;
            for (Bitboard h = hits & ~after.pieces(PAWN); h;) {
                const Square front = pop_lsb(h);
                if (value_of(after, front) <= VALUE[int(t)]) continue;
                const Bitboard behind = piece_attacks(p, m.to(), after.occupied() & ~square_bb(front)) & ~hits & line_bb(m.to(), front) & after.pieces(them) & ~after.pieces(PAWN);
                if (behind && worthy(lsb(behind))) { shots.push_back({m, front, square_bb(front) | behind, size(square_bb(front) | behind), true}); break; }
            }
        }
        std::stable_sort(shots.begin(), shots.end(), [](const Shot& x, const Shot& y) { return x.size > y.size; });
        if (shots.size() > 5) shots.resize(5);
        Bitboard told = 0;
        for (const Shot& shot : shots) {
            if (told & square_bb(shot.on)) continue;
            Board after = at;
            after.make_move(shot.m);
            std::vector<Move> answer;
            bool wins = true;
            for (int nodes : {QUICK, SURE, LONG})
                if (wins) wins = worth(after, c, nodes, &answer) - worth(waits, c, nodes) >= WINS;
            if (!wins || material_won(at, to_quiet_end(at, joined(shot.m, answer)), 0) < A_PAWN) continue;
            // It has to be those two that are lost, not something else.
            const std::vector<Move> line = joined(shot.m, answer);
            bool falls = false;
            Bitboard left = shot.targets;
            for (std::size_t i = 1; i < line.size() && i < 8 && !falls; ++i) {
                if (i % 2 == 0) falls = line[i].is_capture() && (left & square_bb(line[i].to()));
                else if (left & square_bb(line[i].from())) { left &= ~square_bb(line[i].from()); left |= square_bb(line[i].to()); }
            }
            if (!falls) continue;
            told |= square_bb(shot.on);
            const std::string how = move_text(at, shot.m);
            found.labels.push_back({shot.line ? BoardLabel::LINED_UP : BoardLabel::FORK_SQUARE, shot.on, c, 45 + std::min(shot.size, 900) / 30.0,
                shot.line ? "The " + piece_on_text(start, lsb(shot.targets & ~square_bb(shot.on))) + " stands behind it on the same line. " + how + " attacks both." : how + " attacks " + the_pieces(start, shot.targets) + " at once.", "",
                shot.targets | square_bb(shot.on) | square_bb(shot.m.from()), {shot.m}, true});
        }
    }
}

void BoardStudent::try_places() {
    if (start.game_phase() < 4) return;
    for (const Color c : {start.side_to_move(), opposite(start.side_to_move())}) {
        const Color them = opposite(c);
        const Board waits = turn_of(start, them);
        if (waits.in_check() || turn_of(start, c).in_check()) continue;
        const int base = worth(waits, c, PLACE);
        struct Try { Square to; int eval; Board board; };
        struct Better { Place place; Board board; };
        std::vector<Better> mine;
        for (Bitboard p = start.pieces(c) & ~start.pieces(PAWN) & ~start.pieces(KING); p;) {
            const Square s = pop_lsb(p);
            if (type_of(start.piece_on(s)) == ROOK && relative_rank(c, s) == 0 && (start.castling_rights() & (c == WHITE ? WHITE_OO | WHITE_OOO : BLACK_OO | BLACK_OOO))) continue;
            // The best squares by the evaluation alone; the engine looks at two of them.
            std::vector<Try> tries;
            Setup setup = setup_of(waits);
            const Piece piece = setup.squares[s];
            for (Bitboard t = reach(start, s); t;) {
                const Square to = pop_lsb(t);
                setup.squares[s] = NO_PIECE;
                setup.squares[to] = piece;
                Board b;
                if (setup_problem(setup).empty() && b.set_fen(setup_fen(setup)) && !b.in_check()) tries.push_back({to, -evaluate(b), b});
                setup.squares[to] = NO_PIECE;
                setup.squares[s] = piece;
            }
            std::stable_sort(tries.begin(), tries.end(), [](const Try& x, const Try& y) { return x.eval > y.eval; });
            Place best{s, NO_SQUARE, -MOST};
            Board there;
            for (std::size_t i = 0; i < tries.size() && i < 2; ++i) {
                const int gain = worth(tries[i].board, c, PLACE) - base;
                if (gain > best.gain) { best = {s, tries[i].to, gain}; there = tries[i].board; }
            }
            if (best.to != NO_SQUARE) mine.push_back({best, there});
        }
        for (Better& m : mine) {
            Place& p = m.place;
            // The mildest of three looks counts.
            for (int nodes : {AGAIN, LONG})
                if (p.gain >= MISPLACED) p.gain = std::min(p.gain, worth(m.board, c, nodes) - worth(waits, c, nodes));
            placed.push_back(p);
            if (p.gain < MISPLACED || p.gain > 350) continue;  // so much more: it attacks something there
            const int here = room_of(start, p.from, p.from), there = room_of(start, p.from, p.to);
            std::string more;
            const PieceType t = type_of(start.piece_on(p.from));
            const Bitboard hits = (piece_attacks(start.piece_on(p.from), p.to, start.occupied() & ~square_bb(p.from)) & ~piece_attacks(start.piece_on(p.from), p.from, start.occupied())) & start.pieces(them) & ~start.pieces(KING);
            if (is_outpost(start, c, p.to) && t != ROOK && t != QUEEN) more = " No pawn can chase it away there.";
            else if (t == ROOK && file_of(p.to) != file_of(p.from) && !(file_bb(file_of(p.to)) & start.pieces(PAWN)) && (file_bb(file_of(p.from)) & start.pieces(PAWN))) more = " The " + file_text(file_of(p.to)) + " is open.";
            else if (there >= here + 3) more = " Here it has " + std::to_string(here) + (here == 1 ? " square" : " squares") + " to go to, there " + std::to_string(there) + ".";
            else if (hits) more = " There it would attack " + the_pieces(start, hits) + ".";
            found.labels.push_back({BoardLabel::MISPLACED, p.from, them, 16 + p.gain / 5.0, "It would do much more on " + square_to_string(p.to) + "." + more, "", square_bb(p.from) | square_bb(p.to), {Move(p.from, p.to)}, true});
        }
    }
}

void BoardStudent::try_ideas() {
    const Color us = start.side_to_move(), them = opposite(us);
    MoveList legal;
    generate_legal_moves(start, legal);
    std::vector<Attempt> tries;
    const auto add = [&](Attempt::Kind kind, Move m, std::string idea, std::string looks) {
        if (std::any_of(tries.begin(), tries.end(), [&](const Attempt& a) { return a.move == m; })) return;
        if (std::count_if(tries.begin(), tries.end(), [&](const Attempt& a) { return a.kind == kind; }) >= 3) return;
        tries.push_back({kind, m, std::move(idea), std::move(looks)});
    };
    const Bitboard weak = holes(start, them), loose = loose_pieces(start, them);
    for (Move m : planned)
        for (Move l : legal) if (l == m && (m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE || see_at_least(start, m, 0))) add(Attempt::PLAN, m, "Play " + move_text(start, m) + " at once", "It belongs to the plan.");
    for (Move m : legal) {
        if (m.is_promotion()) continue;
        const PieceType t = type_of(start.piece_on(m.from()));
        const std::string name = std::string(word_of(t));
        if (m.is_capture() && m.flag() != EP_CAPTURE) {
            if (loose & square_bb(m.to()) && see_at_least(start, m, A_PAWN))
                add(Attempt::TAKE, m, "Take the " + piece_on_text(start, m.to()) + " with the " + name, count_text(start, m.to()));
            continue;
        }
        // What isn't safe even by counting tempts nobody.
        if (t == KING || m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE || !see_at_least(start, m, 0)) continue;
        Board after = start;
        after.make_move(m);
        const Bitboard hits = piece_attacks(after.piece_on(m.to()), m.to(), after.occupied()) & after.pieces(them);
        Bitboard big = 0;
        for (Bitboard h = hits; h;) {
            const Square s = pop_lsb(h);
            const bool unguarded = !(after.attackers_to(s) & after.pieces(them));
            if (type_of(after.piece_on(s)) == KING || value_of(after, s) > VALUE[int(t)] || (unguarded && type_of(after.piece_on(s)) != PAWN)) big |= square_bb(s);
        }
        if (std::popcount(big) >= 2) add(Attempt::FORK, m, "Attack two things at once with " + move_text(start, m), "It attacks " + the_pieces(after, big) + ".");
        else if ((t == KNIGHT || t == BISHOP) && (weak & square_bb(m.to()))) add(Attempt::SQUARE, m, "Put the " + name + " on " + square_to_string(m.to()), "No pawn can guard " + square_to_string(m.to()) + ".");
        else if (const Bitboard now = loose_pieces(after, them) & ~loose & hits; now) add(Attempt::ATTACK, m, "Attack " + the_pieces(after, now) + " with " + move_text(start, m), "It isn't protected well enough against that.");
    }
    if (tries.empty()) return;
    std::vector<Move> bestLine;
    const int best = worth(start, us, SURE, &bestLine);
    const double points = points_for_score(best);
    const Board waits = turn_of(start, them);
    std::vector<Move> threat;
    const bool pressed = points - points_for_score(worth(waits, us, SURE, &threat)) >= FAILS;
    for (Attempt& a : tries) {
        if (!bestLine.empty() && a.move == bestLine[0]) continue;
        Board after = start;
        after.make_move(a.move);
        a.worse = points - points_for_score(worth(after, us, QUICK));
        if (a.worse < FAILS) { a.works = a.worse < FAILS / 3; if (a.works) found.attempts.push_back(a); continue; }
        std::vector<Move> answer;
        a.worse = points - points_for_score(worth(after, us, SURE, &answer));
        if (a.worse < FAILS || answer.empty()) continue;
        const std::vector<Move> line = joined(a.move, answer);
        a.line = until_won(start, line, 1);
        if (!a.line.empty()) {
            // Another look must find that something is lost, too.
            std::vector<Move> again;
            worth(after, us, AGAIN, &again);
            const std::vector<Move> other = until_won(start, joined(a.move, again), 1);
            const auto mates = [&](const std::vector<Move>& l) { return tell(start, l, 1).mateIn > 0; };
            if (other.empty() || (!mates(a.line) && !mates(other) && material_won(start, other, 1) < material_won(start, a.line, 1) * 2 / 3)) a.line.clear();
        }
        a.why = story_of(start, a.line, 1);
        a.loses = !a.why.empty();
        if (a.why.empty()) {
            a.why = answer_text(start, line);
            a.line.assign(line.begin(), line.begin() + 2);
        }
        // Was that coming anyway?
        if (!a.why.empty() && pressed && !threat.empty() && threat[0] == answer[0] && a.kind != Attempt::TAKE) a.why = "There's no time for it. " + a.why;
        found.attempts.push_back(a);
    }
    // What tempts most, and has a reason, first. The same answer explains only one.
    std::stable_sort(found.attempts.begin(), found.attempts.end(), [](const Attempt& x, const Attempt& y) {
        const auto rank = [](const Attempt& a) { return (a.works || a.why.empty() ? 10 : 0) + (a.kind == Attempt::ATTACK ? 5 : a.kind == Attempt::SQUARE ? 3 : 0); };
        return rank(x) < rank(y);
    });
}
