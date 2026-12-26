#include "commentary.h"

#include <algorithm>
#include <cmath>

#include "move_facts.h"
#include "movegen.h"
#include "position_facts.h"
#include "quiet.h"
#include "review.h"
#include "why_lost.h"
#include "words.h"

namespace {

// `b` with the other side to move, as if a move had been made: so the moves
// after it have the right numbers.
Board pass_from(const Board& b) {
    Board next = passed_position(b);
    if (b.side_to_move() == WHITE) return next;
    std::string fen = next.fen();
    fen = fen.substr(0, fen.rfind(' ') + 1) + std::to_string(b.fullmove_number() + 1);
    Board numbered;
    return numbered.set_fen(fen) ? numbered : next;
}

double points(LineScore s) { return s.mateIn ? (s.mateIn > 0 ? 1.0 : 0.0) : points_for_score(s.cp); }
LineScore flipped(LineScore s) { return {-s.cp, -s.mateIn}; }

bool is_legal(const Board& b, Move m) {
    MoveList legal;
    generate_legal_moves(b, legal);
    return std::find(legal.begin(), legal.end(), m) != legal.end();
}
bool is_over(const Board& b) {
    MoveList legal;
    generate_legal_moves(b, legal);
    return legal.size() == 0 || b.is_insufficient_material();
}
Board played(const Board& b, const std::vector<Move>& moves) {
    Board at = b;
    for (Move m : moves) at.make_move(m);
    return at;
}
std::vector<Move> joined(Move first, const std::vector<Move>& rest) {
    std::vector<Move> all{first};
    all.insert(all.end(), rest.begin(), rest.end());
    return all;
}
std::vector<Move> from(const std::vector<Move>& line, std::size_t i) { return i < line.size() ? std::vector<Move>(line.begin() + i, line.end()) : std::vector<Move>(); }

// "about 0.6 pawns"
std::string pawns_text(int cp) {
    const int tenths = std::max(1, int(std::lround(cp / 10.0)));
    if (tenths == 10) return "about a pawn";
    return "about " + std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " pawns";
}

// The facts worth telling, joined: "attacks the bishop on e3 and gives check".
std::string facts_text(const std::vector<MoveFact>& facts, double least, std::size_t most, Bitboard* squares = nullptr) {
    std::vector<std::string> told;
    for (const MoveFact& f : facts) {
        if (f.weight < least || told.size() >= most) break;
        // What it takes comes first, it's what happens first.
        const bool takes = f.kind == MoveFact::WINS || f.kind == MoveFact::TAKES || f.kind == MoveFact::TRADES || f.kind == MoveFact::TAKES_BACK;
        told.insert(takes ? told.begin() : told.end(), f.text);
        if (squares) *squares |= f.squares;
    }
    if (told.size() == 2 && !facts.empty() && facts[0].weight >= 78 && facts[1].weight < 48) told.pop_back();  // the first says it all
    if (told.size() == 2 && told[0].find(',') != std::string::npos) return told[0] + ", and it " + told[1];
    return listed(told);
}

// To go on with after "which": without another "which" inside.
std::string short_clause(std::string text) {
    for (const char* tail : {", which was under attack", ", which was attacking it"})
        if (const std::size_t at = text.find(tail); at != std::string::npos) text.erase(at, std::string(tail).size());
    return text;
}

// What a move does that starts a line: what it wins, if it wins something, or
// else what it does on the board.
std::string purpose_text(const Board& b, const std::vector<Move>& moves, double least, Bitboard* squares = nullptr) {
    const LineStory story = tell(b, to_quiet_end(b, moves), 0);
    if (story.mateIn) return story.what();
    const std::vector<MoveFact> facts = move_facts(b, moves[0], from(moves, 1));
    if (!story.empty()) {
        const bool plain = !facts.empty() && facts[0].kind == MoveFact::WINS;  // it says which piece, too
        if (squares && !facts.empty()) *squares |= facts[0].squares;
        return plain ? short_clause(facts[0].text) : story.what();
    }
    return short_clause(facts_text(facts, least, 1, squares));
}

}  // namespace

Commentator::Commentator(const Board& start_, const std::vector<Move>& line_, Move asked_) : start(start_), line(line_), asked(asked_) {
    try { explain(); finished = true; } catch (const Missing&) {}
}

const std::vector<PlanLine>& Commentator::ask(const Board& at, int lines, int nodes) {
    const std::string key = at.fen() + "|" + std::to_string(lines) + "|" + std::to_string(nodes);
    const auto known = answers.find(key);
    if (known != answers.end()) return known->second;
    wanted = {at, lines, nodes};
    throw Missing();
}

void Commentator::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    answers[wanted.at.fen() + "|" + std::to_string(wanted.lines) + "|" + std::to_string(wanted.nodes)] = lines;
    if (lines.empty() || lines[0].moves.empty()) { finished = true; return; }  // the engine has nothing to say: keep what there is
    try { explain(); finished = true; } catch (const Missing&) {}
}

double Commentator::progress() const { return finished ? 1 : std::min(0.95, double(answers.size()) / 18); }

void Commentator::explain() {
    found = {};
    claimed.clear();
    others.clear();
    asGood.clear();
    found.start = start;
    if (line.empty() || is_over(start)) return;
    found.best = line[0];
    found.bestText = move_text(start, line[0]);
    describe_position();
    describe_line();
    if (is_over(played(start, {line[0]}))) return;
    describe_reasons();
    describe_others();
    describe_plans();
}

// Who has what, and does it go with the score?
void Commentator::describe_position() {
    double sum[COLOR_NB] = {};
    for (const Color c : {WHITE, BLACK}) {
        std::vector<std::string> told;
        Bitboard squares = 0;
        for (const PositionFact& f : position_facts(start)) {
            if (f.good != c) continue;
            sum[c] += f.weight;
            if (f.weight < 14 || told.size() >= 3) continue;
            told.push_back(f.text + ".");
            squares |= f.squares;
        }
        if (told.empty()) continue;
        std::string text;
        for (const std::string& t : told) text += (text.empty() ? "" : " ") + t;
        found.position.push_back({c == WHITE ? Commentary::Part::FOR_WHITE : Commentary::Part::FOR_BLACK, text, squares, {}});
    }
    const std::vector<PlanLine>& wide = ask(start, 5, WIDE);
    const Color us = start.side_to_move();
    const LineScore s = us == WHITE ? wide[0].score : flipped(wide[0].score);
    // Is somebody ahead in material, but not on the whole?
    for (const PositionFact& f : position_facts(start)) {
        if (f.kind != PositionFact::MATERIAL || s.mateIn) continue;
        const double score = f.good == WHITE ? s.cp : -s.cp;
        if (f.weight - score < 70) continue;
        const std::string other = name_of(opposite(f.good));
        // The pieces that can be taken right now: it isn't settled yet.
        const Board end = played(start, to_quiet_end(start, line));
        double still = 0;
        for (const PositionFact& e : position_facts(end)) if (e.kind == PositionFact::MATERIAL) still = e.good == f.good ? e.weight : -e.weight;
        if (still <= f.weight - 80) {
            found.position.push_back({Commentary::Part::BALANCE, still <= 0 ? "But " + other + " gets it back in the next moves." : "But " + other + " gets some of it back in the next moves.", 0, {}});
            return;
        }
        found.position.push_back({Commentary::Part::BALANCE, score > 40 ? other + " has some compensation for it." : score > -60 ? other + " has enough compensation for it." : other + "'s compensation is worth more than that.", 0, {}});
        return;
    }
    if (s.mateIn || std::abs(s.cp) < 60) return;
    const Color better = s.cp > 0 ? WHITE : BLACK;
    if (sum[better] <= sum[opposite(better)] + 10)
        found.position.push_back({Commentary::Part::BALANCE, name_of(better) + "'s advantage isn't in what stands on the board now, but in the moves to come.", 0, {}});
}

void Commentator::describe_reasons() {
    const Color us = start.side_to_move(), them = opposite(us);
    const std::string we = name_of(us), they = name_of(them);
    const Move best = line[0];
    const Move last = start.moves_made() > 0 ? start.last_move() : Move();
    const Board after = played(start, {best});
    const std::vector<PlanLine>& replies = ask(after, 3, LOOK);
    bestScore = flipped(replies[0].score);
    bestPoints = points(bestScore);

    // ---- The other moves ----
    std::vector<PlanLine> passed;       // what they do if we pass
    if (!start.in_check()) passed = ask(pass_from(start), 2, LOOK);
    std::vector<PlanLine> twice;        // what we do if we may go on
    if (!after.in_check()) twice = ask(pass_from(after), 2, LOOK);

    struct Candidate { Move move; bool planned; };
    std::vector<Candidate> tries;
    const auto add = [&](Move m, bool planned) {
        if (m.is_null() || m == best || !is_legal(start, m)) return;
        for (const Candidate& c : tries) if (c.move == m) return;
        tries.push_back({m, planned});
    };
    add(asked, false);
    if (line.size() > 2) add(line[2], true);
    if (!twice.empty()) add(twice[0].moves[0], true);
    if (line.size() > 4) add(line[4], true);
    const std::vector<PlanLine>& glance = ask(start, 6, GLANCE);
    for (std::size_t i = 0; i < glance.size() && i < 4; ++i) if (!glance[i].moves.empty()) add(glance[i].moves[0], false);
    const std::vector<PlanLine>& wide = ask(start, 5, WIDE);
    for (std::size_t i = 0; i < wide.size() && i < 3; ++i) add(wide[i].moves[0], false);
    if (tries.size() > 7) tries.resize(7);
    for (std::size_t i = 0; i < tries.size(); ++i) {
        const Board at = played(start, {tries[i].move});
        if (is_over(at)) continue;
        const std::vector<PlanLine>& answer = ask(at, 2, LOOK);
        const LineScore s = flipped(answer[0].score);
        const Other o{tries[i].move, points(s), s, answer[0].moves, answer[0].moves, tries[i].planned};
        if (o.points >= bestPoints - AS_GOOD) {
            // The long look at all moves must agree.
            for (const PlanLine& w : wide) if (w.moves[0] == o.move && points(w.score) >= points(wide[0].score) - AS_GOOD) { asGood.push_back(o); break; }
        } else if (o.points <= bestPoints - (o.planned ? EARLY : WORSE)) others.push_back(o);
    }
    // Those that will be told get a second, longer look, and so does the best
    // move. It must come out the same.
    if (!others.empty()) {
        const double again = points(flipped(ask(after, 1, AGAIN)[0].score));
        std::vector<Other> sure;
        for (const Other& o : others) {
            if (sure.size() == 4) break;
            const std::vector<PlanLine>& answer = ask(played(start, {o.move}), 1, AGAIN);
            const LineScore s = flipped(answer[0].score);
            if (points(s) > again - (o.planned ? EARLY : WORSE)) continue;
            sure.push_back(o);
            sure.back().line = answer[0].moves;
            if (points(s) > o.points) { sure.back().points = points(s); sure.back().score = s; }  // the milder one
        }
        others = sure;
    }

    // ---- What it does ----
    Bitboard squares = 0;
    const std::vector<MoveFact> facts = move_facts(start, best, from(line, 1), last);
    const std::string does = facts_text(facts, 24, 2, &squares);
    if (does.empty() && !asGood.empty()) found.reasons.push_back({Commentary::Part::POINT, found.bestText + " is a useful quiet move.", square_bb(best.to()), {best}});
    if (!does.empty()) found.reasons.push_back({Commentary::Part::POINT, found.bestText + " " + does + ".", squares, {best}});

    // What comes of it, if the move alone doesn't show it and three lines agree.
    if (facts.empty() || facts[0].kind != MoveFact::WINS) {
        // Only what is won soon: later on, there are other ways to go.
        const auto soon = [&](const std::vector<Move>& moves) { return tell(start, to_quiet_end(start, {moves.begin(), moves.begin() + std::min<std::size_t>(moves.size(), SOON)}), 0); };
        const LineStory story = soon(line);
        const std::vector<Move> other = joined(best, replies[0].moves);
        const auto same = [&](const std::vector<Move>& moves) { return soon(moves).what() == story.what() && tell(start, to_quiet_end(start, moves), 0).what() == story.what(); };
        if (!story.empty() && !story.mateIn && same(line) && same(other) && same(joined(best, ask(after, 1, AGAIN)[0].moves))) {
            found.reasons.push_back({Commentary::Part::POINT, "In the main line " + (found.reasons.empty() ? found.bestText : std::string("that")) + " " + story.what() + ".", squares, to_quiet_end(start, line)});
            claimed.push_back({Claim::WINS, {best}, {best}, best});
        }
    }

    // ---- What it threatens, or what comes next ----
    if (!twice.empty()) {
        const Move next = twice[0].moves[0];
        const double gain = points(twice[0].score) - bestPoints;
        Board free = pass_from(after);
        Bitboard shown = 0;
        const std::string why = purpose_text(free, twice[0].moves, 24, &shown);
        // Many moves would be good twice in a row. A threat wins something, or attacks something.
        const LineStory story = tell(free, to_quiet_end(free, twice[0].moves), 0);
        const std::vector<MoveFact> then = move_facts(free, next, from(twice[0].moves, 1));
        const bool real = !story.empty() || (!then.empty() && (then[0].kind == MoveFact::ATTACKS || then[0].kind == MoveFact::PINS || then[0].kind == MoveFact::WINS));
        // Does the move have to do with the next one: wasn't that possible before,
        // or does it guard the square where it goes?
        const bool other = !start.in_check() && !next.is_capture() && next.from() != best.to();
        const bool madeWay = other && !is_legal(start, next);
        const auto covers = [&](const Board& b, Square s) { return (piece_attacks(b.piece_on(s), s, b.occupied()) & square_bb(next.to())) != 0; };
        const bool guards = other && type_of(after.piece_on(best.to())) != KING && covers(after, best.to()) && !covers(start, best.from()) && (start.attackers_to(next.to()) & start.pieces(them));
        if (gain >= REAL_THREAT) {
            if (real) {
                found.reasons.push_back({Commentary::Part::THREATENS, "It threatens " + move_text(free, next) + (why.empty() ? "." : ", which " + why + "."), shown, {best, next}});
                claimed.push_back({Claim::THREAT, {best, Move(), next}, {best}, next});
            }
        } else if (std::any_of(facts.begin(), facts.end(), [&](const MoveFact& f) { return (f.kind == MoveFact::MAKES_ROOM || f.kind == MoveFact::SUPPORTS) && (f.squares & square_bb(next.to())) && does.find(f.text) != std::string::npos; })) {
            // That is said already.
        } else if (madeWay || guards) {
            found.reasons.push_back({Commentary::Part::NEXT, "It prepares " + move_text(free, next) + (why.empty() ? "." : ", which " + why + "."), shown | square_bb(next.to()), {best, next}});
        } else if (line.size() > 2 && line[2] == next && !line[2].is_capture()) {
            found.reasons.push_back({Commentary::Part::NEXT, we + "'s next step is " + move_text(played(start, {line[0], line[1]}), next) + (why.empty() ? "." : ", which " + why + "."), shown, {line[0], line[1], next}});
        }
    }

    // ---- What the other side wants, and how urgent that is ----
    if (!passed.empty()) {
        const double cost = bestPoints - points(flipped(passed[0].score));
        found.passCost = cost;
        const Board free = pass_from(start);
        const Move wish = passed[0].moves[0];
        Bitboard shown = 0;
        const std::string why = purpose_text(free, passed[0].moves, cost >= MUST_ACT ? 24 : 40, &shown);
        const bool dull = wish.flag() == KING_CASTLE || wish.flag() == QUEEN_CASTLE;
        const std::string wishes = move_text(free, wish) + (why.empty() ? "" : ", which " + why);
        // Is it bad to wait because of a threat, or only because the chance is gone then?
        const std::vector<MoveFact> then = move_facts(free, wish, from(passed[0].moves, 1));
        const bool real = !tell(free, to_quiet_end(free, passed[0].moves), 0).empty() || (!then.empty() && (then[0].kind == MoveFact::ATTACKS || then[0].kind == MoveFact::PINS || then[0].kind == MoveFact::WINS || then[0].kind == MoveFact::TAKES));
        if (cost >= MUST_ACT && !real) {
            found.reasons.push_back({Commentary::Part::URGENT, "It has to be now: if " + we + " waits, " + they + " plays " + move_text(free, wish) + ", and it isn't as strong any more.", square_bb(wish.to()), {}});
            claimed.push_back({Claim::WISH, {Move(), wish}, {best}, wish});
        } else if (cost >= MUST_ACT) {
            found.reasons.push_back({Commentary::Part::URGENT, we + " has to act now: otherwise " + they + " plays " + wishes + ".", shown | square_bb(wish.to()), {}});
            claimed.push_back({Claim::WISH, {Move(), wish}, {best}, wish});
        } else if (cost >= WORSE && !why.empty() && !dull && why.rfind("trades ", 0) != 0) {
            found.reasons.push_back({Commentary::Part::WANTS, they + " would like to play " + wishes + ".", shown | square_bb(wish.to()), {}});
            claimed.push_back({Claim::WISH, {Move(), wish}, {best}, wish});
        } else if (cost <= HARDLY) {
            found.reasons.push_back({Commentary::Part::URGENT, "Nothing is urgent: " + they + " has no threat, so " + we + " has time to improve the position.", 0, {}});
        }
    }
}

// Why not something else?
void Commentator::describe_others() {
    const std::string they = name_of(opposite(start.side_to_move()));
    std::vector<std::vector<Move>> passes;
    if (!start.in_check()) passes.push_back(ask(pass_from(start), 2, LOOK)[0].moves);
    const Board after = played(start, {line[0]});
    const std::vector<Move> best = joined(line[0], ask(after, 3, LOOK)[0].moves);
    std::vector<std::vector<Move>> bests{line, best};
    if (!others.empty()) bests.push_back(joined(line[0], ask(after, 1, AGAIN)[0].moves));
    // Those that belong to the plan, and then the most tempting.
    // If nothing else comes close, one is enough.
    const bool only = asGood.empty() && others.size() >= 3 && std::all_of(others.begin(), others.end(), [&](const Other& o) { return o.points <= bestPoints - 0.1; });
    const std::size_t most = only && others.size() && std::all_of(others.begin(), others.end(), [&](const Other& o) { return o.points <= bestPoints - 0.35; }) ? 1 : 3;
    std::size_t told = 0;
    std::vector<std::string> missed;  // moves that only don't win what the best one wins
    std::string missedWhat;
    struct Same { Move answer; std::string text; std::vector<std::string> names; };
    std::vector<Same> same;   // moves that run into an answer that was told already
    std::string lastEnd;      // what is worse in the end, not twice in a row
    for (const Other& o : others) {
        if (told >= most) break;
        const Board at = played(start, {o.move});
        const std::string name = move_text(start, o.move);
        const std::vector<Move> bad = joined(o.move, o.line);
        const auto known = std::find_if(same.begin(), same.end(), [&](const Same& s) { return s.answer == o.line[0]; });
        if (known != same.end()) { known->names.push_back(name); continue; }
        std::string text;
        std::vector<Move> show{o.move, o.line[0]};
        Bitboard squares = 0;
        if (o.score.mateIn < 0) {
            text = name + " allows checkmate in " + std::to_string(-o.score.mateIn) + ", starting with " + move_text(at, o.line[0]) + ".";
            show = bad;
        } else if (const auto loss = agreed_loss(start, o.move, bests, {o.first, o.line}, best, bad); loss && !loss->missed) {
            // Only a cause that is about what is lost.
            std::optional<LossCause> cause = why_lost(start, o.move, loss->line, passes);
            if (cause && cause->piece != NO_SQUARE && at.piece_on(cause->piece) != NO_PIECE && loss->won.find(word_of(type_of(at.piece_on(cause->piece)))) == std::string::npos) cause.reset();
            text = loss_text(start, o.move, *loss, cause);
            claimed.push_back({Claim::LOSES, {o.move}, {line[0]}, o.line[0]});
            if (const std::size_t empty = text.rfind(" clears the way for another piece."); empty != std::string::npos) text.resize(text.rfind(". ", empty) == std::string::npos ? text.size() : text.find(". ") + 1);
            if (text.rfind("This ", 0) == 0) text = name + text.substr(4);
            else text = name + ": " + text;
            show = joined(o.move, loss->line);
        } else if (loss) {
            missed.push_back(name);
            if (o.move == asked) found.about = name + " misses the chance: " + found.bestText + " " + loss->won + ".";
            missedWhat = loss->won;
            claimed.push_back({Claim::LOSES, {o.move}, {line[0]}, o.line[0]});
            continue;
        } else {
            const std::vector<MoveFact> facts = move_facts(at, o.line[0], from(o.line, 1), o.move);
            // Many answers are just the next useful move. What tells something is
            // the first one, of those that come soon, that does something to us.
            const auto matters = [](const std::vector<MoveFact>& f) {
                if (f.empty() || f[0].weight < 28) return false;
                switch (f[0].kind) {
                    case MoveFact::SAVES: case MoveFact::TAKES_BACK: case MoveFact::CASTLES: case MoveFact::DEVELOPS: case MoveFact::CONNECTS: case MoveFact::MAKES_ROOM: case MoveFact::TRADES: return false;
                    default: return true;
                }
            };
            const std::string much = o.score.mateIn == 0 && bestScore.mateIn == 0 ? pawns_text(bestScore.cp - o.score.cp) + " worse" : "worse";
            text = name + (o.planned ? " is too early (" + much + ")" : " is " + much);
            Board later = at;
            for (std::size_t i = 0; i < o.line.size() && i < 7; ++i) {
                if (i % 2 == 0) {
                    const std::vector<MoveFact> f = move_facts(later, o.line[i], from(o.line, i + 1), i ? o.line[i - 1] : o.move);
                    if (matters(f)) {
                        text += i == 0 ? ": " + move_text(later, o.line[i]) + " " : ": " + move_text(at, o.line[0]) + (i == 2 ? ", and then " : ", and soon ") + move_text(later, o.line[i]) + " ";
                        text += facts_text(f, 28, i == 0 ? 2 : 1, &squares);
                        show = joined(o.move, std::vector<Move>(o.line.begin(), o.line.begin() + i + 1));
                        break;
                    }
                }
                later.make_move(o.line[i]);
            }
            text += ".";
            // What is worse in the end?
            const Board good = played(start, to_quiet_end(start, best)), worse = played(start, to_quiet_end(start, bad));
            const Color us = start.side_to_move();
            const std::vector<PositionFact> gets = new_facts(good, worse), gone = new_facts(worse, good);
            const std::vector<PositionFact> now = position_facts(start);
            const auto there = [&](const PositionFact& f) { return std::any_of(now.begin(), now.end(), [&](const PositionFact& o) { return o.text == f.text; }); };
            const auto theirs = std::find_if(gets.begin(), gets.end(), [&](const PositionFact& f) { return f.good != us && f.weight >= 18 && !there(f); });
            const auto ours = std::find_if(gone.begin(), gone.end(), [&](const PositionFact& f) { return f.good == us && f.weight >= 18 && !there(f); });
            const std::string end = theirs != gets.end() ? " In the end " + theirs->text + "." : ours != gone.end() ? " After " + found.bestText + ", on the other hand, " + ours->text + "." : "";
            if (end != lastEnd) text += end;
            lastEnd = end;
        }
        if (o.move == asked) found.about = text;
        found.instead.push_back({Commentary::Part::INSTEAD, text, squares, show});
        claimed.push_back({o.planned ? Claim::TOO_EARLY : Claim::WORSE, {o.move, o.line[0]}, {line[0]}, o.line[0]});
        same.push_back({o.line[0], move_text(at, o.line[0]), {}});
        ++told;
    }
    for (const Same& s : same)
        if (!s.names.empty()) found.instead.push_back({Commentary::Part::INSTEAD, listed(s.names) + (s.names.size() > 1 ? " run" : " runs") + " into the same answer, " + s.text + ".", 0, {}});
    if (!missed.empty())
        found.instead.push_back({Commentary::Part::INSTEAD, listed(missed) + (missed.size() > 1 ? " miss" : " misses") + " the chance: " + found.bestText + " " + missedWhat + ".", 0, {line[0]}});
    if (!asGood.empty()) {
        std::vector<std::string> names;
        for (const Other& o : asGood) if (names.size() < 3) {
            names.push_back(move_text(start, o.move));
            claimed.push_back({Claim::EQUAL, {o.move}, {line[0]}, o.move});
        }
        found.instead.push_back({Commentary::Part::AS_GOOD, (names.size() == 1 ? names[0] + " is" : listed(names) + " are") + " about as good.", 0, {}});
    } else if (only) {
        found.instead.push_back({Commentary::Part::AS_GOOD, "It's the only good move here.", 0, {}});
    }
}

void Commentator::describe_line() {
    Board at = start;
    Move last = start.moves_made() > 0 ? start.last_move() : Move();
    for (std::size_t i = 0; i < line.size() && i < 10; ++i) {
        const std::string text = facts_text(move_facts(at, line[i], from(line, i + 1), last), 24, i == 0 ? 2 : 1);
        found.steps.push_back({line[i], move_text(at, line[i]), text, i % 2 == 0});
        at.make_move(line[i]);
        last = line[i];
    }
    if (line.size() < 4) return;
    const Board end = played(start, to_quiet_end(start, line));
    int told[COLOR_NB] = {};
    for (const PositionFact& f : new_facts(start, end))
        if (f.weight >= 16 && ++told[f.good] <= 2) found.outcome.push_back({Commentary::Part::OUTCOME, f.text + ".", f.squares, line});
}

// Every try gave a line, each with another first move. What a side does in most
// of them doesn't depend on that move: it's what it is after.
void Commentator::describe_plans() {
    const Color us = start.side_to_move();
    // A piece (by where it stands now) that goes to a square.
    struct Theme {
        Color side; PieceType piece; Square origin, to;
        int lines = 0, when = 0;
        struct Why { std::string text; Bitboard squares; double weight; int times; MoveFact::Kind kind; };
        std::vector<Why> why;
        bool castles = false;
        bool operator==(const Theme& o) const { return side == o.side && piece == o.piece && origin == o.origin && to == o.to; }
    };
    std::vector<Theme> themes;
    int lines = 0;
    const auto read = [&](const Board& first, const std::vector<Move>& moves) {
        ++lines;
        Board at = first;
        Square origin[SQUARE_NB];
        for (int s = 0; s < SQUARE_NB; ++s) origin[s] = Square(s);
        // The first move is made already: where did its piece come from?
        if (first.moves_made() > start.moves_made() && !first.last_move().is_null()) origin[first.last_move().to()] = first.last_move().from();
        std::vector<Theme> here;
        for (std::size_t i = 0; i < moves.size() && i < 16; ++i) {
            const Move m = moves[i];
            Theme t{at.side_to_move(), type_of(at.piece_on(m.from())), origin[m.from()], m.to()};
            t.castles = m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE;
            t.when = int(i);
            // Not what is forced: answers to a check, taking, getting away.
            const bool chased = (loose_pieces(at, t.side) & square_bb(m.from())) != 0;
            if (!at.in_check() && !m.is_capture() && !chased && t.origin != t.to && std::find(here.begin(), here.end(), t) == here.end()) {
                for (const MoveFact& f : move_facts(at, m, from(moves, i + 1), i ? moves[i - 1] : Move()))
                    if (f.weight >= 24) t.why.push_back({f.text, f.squares, f.weight, 1, f.kind});
                here.push_back(t);
            }
            origin[m.to()] = origin[m.from()];
            at.make_move(m);
        }
        for (Theme& t : here) {
            const auto known = std::find(themes.begin(), themes.end(), t);
            if (known == themes.end()) { t.lines = 1; themes.push_back(t); continue; }
            ++known->lines;
            known->when += t.when;
            for (const Theme::Why& w : t.why) {
                const auto same = std::find_if(known->why.begin(), known->why.end(), [&](const Theme::Why& o) { return o.text == w.text; });
                if (same == known->why.end()) known->why.push_back(w);
                else ++same->times;
            }
        }
    };
    read(played(start, {line[0]}), ask(played(start, {line[0]}), 3, LOOK)[0].moves);
    for (const std::vector<Other>* list : {&others, &asGood}) for (const Other& o : *list) read(played(start, {o.move}), o.line);
    if (!start.in_check()) read(pass_from(start), ask(pass_from(start), 2, LOOK)[0].moves);
    if (lines < 4) return;

    std::erase_if(themes, [&](const Theme& t) { return t.lines < 3 || t.lines * 5 < lines * 2; });
    for (const Color side : {us, opposite(us)}) {
        // What only answers something isn't a plan.
        const auto reacts = [](MoveFact::Kind k) { return k == MoveFact::PROTECTS || k == MoveFact::SAVES || k == MoveFact::BLOCKS || k == MoveFact::UNPINS || k == MoveFact::CHECK; };
        struct Told { double value; double when; std::string text; Bitboard squares; };
        std::vector<Told> told;
        std::vector<bool> used(themes.size());
        for (std::size_t i = 0; i < themes.size(); ++i) {
            if (themes[i].side != side || used[i]) continue;
            // The stations of the same piece, in their order.
            std::vector<std::size_t> way;
            for (std::size_t k = i; k < themes.size(); ++k)
                if (themes[k].side == side && themes[k].origin == themes[i].origin && themes[k].piece == themes[i].piece) { way.push_back(k); used[k] = true; }
            const auto mean = [&](std::size_t k) { return double(themes[k].when) / themes[k].lines; };
            std::sort(way.begin(), way.end(), [&](std::size_t a, std::size_t b) { return mean(a) < mean(b); });
            const Theme& last = themes[way.back()];
            if (way.size() == 1 && side == us && last.to == line[0].to() && last.origin == line[0].from()) continue;  // the best move itself
            int least = lines;
            for (std::size_t k : way) least = std::min(least, themes[k].lines);
            // What it's good for, if that's mostly the same.
            const Theme::Why* why = nullptr;
            for (const Theme::Why& w : last.why)
                if (w.times * 2 >= last.lines && w.kind != MoveFact::ON_ITS_WAY && !reacts(w.kind) && (!why || w.times * w.weight > why->times * why->weight)) why = &w;
            if (!why && way.size() == 1) continue;
            const bool castles = last.castles || (why && why->kind == MoveFact::CASTLES);
            std::string text = castles ? std::string("castle") : std::string("bring the ") + word_of(last.piece) + " from " + square_to_string(last.origin) + " to " + square_to_string(last.to);
            if (last.piece == PAWN) text = "push the pawn from " + square_to_string(last.origin) + " to " + square_to_string(last.to);
            Bitboard squares = square_bb(last.origin) | square_bb(last.to);
            if (way.size() > 1 && last.piece != PAWN) {
                std::vector<std::string> by;
                for (std::size_t k = 0; k + 1 < way.size(); ++k) { by.push_back(square_to_string(themes[way[k]].to)); squares |= square_bb(themes[way[k]].to); }
                text += " by way of " + listed(by);
            }
            const bool obvious = why && (why->kind == MoveFact::DEVELOPS || why->kind == MoveFact::MORE_ROOM || why->kind == MoveFact::ACTIVE_KING);
            if (why && !castles && !obvious) { text += ": it " + why->text; squares |= why->squares; }
            told.push_back({least * (why ? why->weight : 30.0) + (way.size() > 1 ? 60 : 0), mean(way.front()), text, squares});
        }
        std::stable_sort(told.begin(), told.end(), [](const Told& a, const Told& b) { return a.value > b.value; });
        if (told.size() > 3) told.resize(3);
        std::stable_sort(told.begin(), told.end(), [](const Told& a, const Told& b) { return a.when < b.when; });
        for (const Told& t : told) found.plans.push_back({side == WHITE ? Commentary::Part::FOR_WHITE : Commentary::Part::FOR_BLACK, name_of(side) + " wants to " + t.text + ".", t.squares, {}});
    }
}

std::string short_reasons(const Commentary& c, bool instead, bool compare) {
    using Part = Commentary::Part;
    const std::string text = compare ? c.about : "";
    int told = 0;
    std::string point;
    // What it does, then what that is for: at most three sentences.
    for (const Part& p : c.reasons) {
        if (told == 3) break;
        if (p.kind == Part::POINT && p.text.find("is a useful quiet move") != std::string::npos) continue;
        if (p.kind == Part::URGENT && p.text.rfind("Nothing", 0) == 0) continue;
        point += (point.empty() ? "" : " ") + p.text;
        ++told;
    }
    if (point.empty()) return text;
    if (instead) {
        if (point.rfind(c.bestText + " ", 0) == 0) point = "It" + point.substr(c.bestText.size());
        point = "Why " + c.bestText + "? " + point;
    }
    return text.empty() ? point : text + "\n" + point;
}
