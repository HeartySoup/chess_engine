#include "recap.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <optional>

#include "explain.h"
#include "line_words.h"
#include "move_facts.h"
#include "movegen.h"
#include "plan_story.h"
#include "squares.h"
#include "words.h"

namespace {

std::string bold(const std::string& move) { return "**" + move + "**"; }
std::string bold(const Board& b, Move m) { return bold(move_text(b, m)); }

const char* NUMBERS[] = {"no", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine"};
std::string some(int n, const char* what) {
    if (n == 1) return std::string("a ") + what;
    return std::string(NUMBERS[std::min(n, 9)]) + " " + what + "s";
}

int count_of(Bitboard b) { return std::popcount(b); }
int count_of(const Board& b, Color c, PieceType t) { return count_of(b.pieces(c, t)); }

int value_of(PieceType t) {
    constexpr int VALUE[] = {100, 300, 300, 500, 900, 0};
    return VALUE[int(t)];
}
int material_of(const Board& b, Color us) {
    int sum = 0;
    for (PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN}) sum += value_of(t) * (count_of(b, us, t) - count_of(b, opposite(us), t));
    return sum;
}

// Does the move leave something behind to be taken for less?
bool gives_up(const Board& b, Move m) {
    const int takes = m.flag() == EP_CAPTURE ? 100 : m.is_capture() ? value_of(type_of(b.piece_on(m.to()))) : 0;
    const Board after = played(b, {m});
    return exchange(after, m.to(), after.side_to_move()) - takes >= 150;
}

// The move of the same piece to the same square, if it's still possible.
Move still(const Board& b, Move m) {
    MoveList legal;
    generate_legal_moves(b, legal);
    for (Move o : legal) if (o.from() == m.from() && o.to() == m.to()) return o;
    return Move();
}

std::string with_dot(std::string s) {
    if (!s.empty() && s.back() != '.' && s.back() != '!' && s.back() != '?') s += '.';
    return s;
}
bool starts(const std::string& s, const char* with) { return s.rfind(with, 0) == 0; }
void replace_all(std::string& s, const std::string& a, const std::string& b) {
    for (std::size_t at = 0; (at = s.find(a, at)) != std::string::npos; at += b.size()) s.replace(at, a.size(), b);
}

// "you'd be winning", "it would be about equal", "White would be winning".
std::string would_be(int state, const std::string& they) {
    if (state == 0) return "it would be about equal";
    if (state > 0) return std::string("you'd be ") + state_text(state);
    return they + " would be " + state_text(-state);
}
std::string is_now(int state, const std::string& they) {
    if (state == 0) return "it's about equal";
    if (state > 0) return std::string("you're ") + state_text(state);
    return they + " is " + state_text(-state);
}

Bitboard squares_of(const std::vector<Move>& moves) {
    Bitboard s = 0;
    for (Move m : moves) s |= square_bb(m.to());
    return s;
}

// What a move does, as the end of a sentence: "attacks the queen". Only what a
// player would say about it: opening a diagonal is rarely why a move is good.
std::string does_text(const Board& b, const std::vector<Move>& moves, Move last, std::size_t most, Bitboard* squares = nullptr) {
    std::vector<MoveFact> facts;
    for (const MoveFact& f : move_facts(b, moves[0], from(moves, 1), last))
        if (f.kind != MoveFact::OPENS && f.kind != MoveFact::MORE_ROOM && f.kind != MoveFact::CONNECTS && f.kind != MoveFact::HOLDS_BACK && f.text.find("opens the way") == std::string::npos) facts.push_back(f);
    // Not the same pawn twice: "attacks the pawn on e4 and challenges the pawn on e4".
    for (std::size_t i = 0; i < facts.size(); ++i) {
        if (facts[i].kind != MoveFact::ATTACKS || !starts(facts[i].text, "attacks the pawn on ") || facts[i].text.size() != 22) continue;
        const std::string pawn = facts[i].text.substr(8);
        const auto twice = std::find_if(facts.begin(), facts.end(), [&](const MoveFact& f) { return (f.kind == MoveFact::CHALLENGES || f.kind == MoveFact::OPEN_FILE) && f.text.find(pawn) != std::string::npos; });
        if (twice == facts.end()) continue;
        facts.erase(twice->kind == MoveFact::CHALLENGES ? twice : facts.begin() + i);
        break;
    }
    // To pin a piece is to attack it.
    if (const auto pin = std::find_if(facts.begin(), facts.end(), [](const MoveFact& f) { return f.kind == MoveFact::PINS && starts(f.text, "pins the "); }); pin != facts.end()) {
        const std::string attacked = "attacks " + pin->text.substr(5, pin->text.find(" to the ") - 5);
        std::erase_if(facts, [&](const MoveFact& f) { return f.kind == MoveFact::ATTACKS && f.text == attacked; });
    }
    std::string text = facts_text(facts, 30, most, squares);
    for (const char* piece : {"queen", "rook", "bishop", "knight"}) {
        const std::string same = std::string("gets the ") + piece + " away from the " + piece;
        if (text == same || text == same + ", which was attacking it") text = std::string("gets the ") + piece + " to safety";
    }
    return text;
}
// A move that does nothing big: the small thing it does, or where the piece is
// going. If there's neither, it says so.
std::string quiet_text(const Board& b, const std::vector<Move>& line, Move last, int state, Bitboard* squares) {
    const Move m = line[0];
    const PieceType piece = type_of(b.piece_on(m.from()));
    if (!b.in_check() && played(b, {m}).in_check()) return "gives check, and the king has to react";
    if (b.in_check()) return piece == KING ? "simply steps out of the check" : m.is_capture() ? "takes the piece that gives check" : "blocks the check";
    // (A piece that is only chased on isn't on its way somewhere.)
    const bool chased = line.size() > 1 && (played(b, {m, line[1]}).attackers_to(m.to()) & played(b, {m, line[1]}).pieces(opposite(b.side_to_move())));
    if (line.size() > 2 && !chased && line[2].from() == m.to() && !line[2].is_capture() && line[2].to() != m.from()) {
        *squares |= square_bb(line[2].to());
        if (piece == PAWN) return "gets ready to push on to " + square_to_string(line[2].to());
        return "is the first half of a longer trip: the " + std::string(word_of(piece)) + " is on its way to " + square_to_string(line[2].to());
    }
    std::vector<MoveFact> facts = move_facts(b, m, from(line, 1), last);
    std::erase_if(facts, [](const MoveFact& f) { return f.kind == MoveFact::MORE_ROOM; });
    const std::string small = facts_text(facts, 0, 1, squares);
    if (!small.empty()) return small;
    if (state <= -2) return "is a quiet move. You're the one under pressure, so the job is to hold everything together";
    return "is a quiet move. There's nothing to win right now, so you just make sure your pieces stand well";
}
std::vector<Move> first_of(const std::vector<Move>& moves, std::size_t most) { return {moves.begin(), moves.begin() + std::min(moves.size(), most)}; }

}  // namespace

int state_of(LineScore s) {
    if (s.mateIn) return s.mateIn > 0 ? 5 : -5;
    const int size = std::abs(s.cp), state = size < 30 ? 0 : size < 75 ? 1 : size < 150 ? 2 : size < 300 ? 3 : 4;
    return s.cp < 0 ? -state : state;
}
const char* state_text(int state) {
    constexpr const char* NAMES[] = {"about equal", "a bit better", "clearly better", "winning", "completely winning", "mating"};
    constexpr const char* BAD[] = {"about equal", "a bit worse", "clearly worse", "losing", "completely lost", "getting mated"};
    return state >= 0 ? NAMES[std::min(state, 5)] : BAD[std::min(-state, 5)];
}

std::string to_you(std::string text, Color us) {
    const std::string we = name_of(us);
    const bool first = starts(text, we.c_str());
    constexpr const char* PAIRS[][2] = {{" has ", " have "}, {" is ", " are "}, {" wants ", " want "}, {" plays ", " play "}, {" wins ", " win "}, {" gets ", " get "}, {" needs ", " need "}, {" can ", " can "}};
    replace_all(text, we + "'s ", "your ");
    for (const auto& p : PAIRS) replace_all(text, we + p[0], std::string("you") + p[1]);
    return first ? capital(text) : text;
}

MaterialText material_text(const Board& b, Color us) {
    int d[5];
    for (PieceType t : {PAWN, KNIGHT, BISHOP, ROOK, QUEEN}) d[int(t)] = count_of(b, us, t) - count_of(b, opposite(us), t);
    const int pawns = d[PAWN], knights = d[KNIGHT], bishops = d[BISHOP], minors = knights + bishops, rooks = d[ROOK], queens = d[QUEEN];
    MaterialText found;
    found.value = 9 * queens + 5 * rooks + 3 * minors + pawns;
    if (!pawns && !minors && !rooks && !queens) { found.text = "Material is even"; return found; }

    std::vector<std::string> more, less;
    const auto put = [&](int n, const char* what) { if (n) (n > 0 ? more : less).push_back(some(std::abs(n), what)); };
    put(queens, "queen");
    put(rooks, "rook");
    // A bishop for a knight is no difference: only what is left of them counts.
    const auto one_kind = [&] { return knights == 0 || bishops == 0 || (knights > 0) == (bishops > 0); };
    if (minors && one_kind()) { put(knights, "knight"); put(bishops, "bishop"); }
    else put(minors, minors == 1 || minors == -1 ? (std::abs(bishops) > std::abs(knights) ? "bishop" : "knight") : "minor piece");
    put(pawns, "pawn");

    if (!queens && std::abs(rooks) == 1 && minors == -rooks) {
        const bool up = rooks > 0;
        const std::string other = one_kind() ? (knights ? "knight" : "bishop") : "minor piece";
        found.text = std::string("You're ") + (up ? "up" : "down") + " the exchange (a rook for a " + other + ")";
        const int extra = up ? pawns : -pawns;  // for whoever has the rook
        if (extra > 0) found.text += std::string(up ? ", and " : ", and also ") + some(extra, "pawn");
        if (extra < 0) found.text += std::string(up ? ", but down " : ", but up ") + some(-extra, "pawn");
        return found;
    }
    if (less.empty()) found.text = "You're up " + listed(more);
    else if (more.empty()) found.text = "You're down " + listed(less);
    else if (found.value > 0.5) found.text = "You're up " + listed(more) + " for " + listed(less);
    else if (found.value < -0.5) found.text = "You're down " + listed(less) + ", with " + listed(more) + " for it";
    else found.text = "You have " + listed(more) + " for " + listed(less) + ", which is about even";
    return found;
}

Recapper::Recapper(const Board& start_) : start(start_) {
    try { explain(); finished = true; } catch (const Missing&) {}
}

const std::vector<PlanLine>& Recapper::ask(const Board& at, int lines, int nodes) {
    const std::string key = at.fen() + "|" + std::to_string(lines) + "|" + std::to_string(nodes);
    const auto known = answers.find(key);
    if (known != answers.end()) return known->second;
    wanted = {at, lines, nodes};
    throw Missing();
}

void Recapper::answer(const std::vector<PlanLine>& lines) {
    if (finished) return;
    answers[wanted.at.fen() + "|" + std::to_string(wanted.lines) + "|" + std::to_string(wanted.nodes)] = lines;
    if (lines.empty() || lines[0].moves.empty()) { finished = true; return; }
    try { explain(); finished = true; } catch (const Missing&) {}
}

double Recapper::progress() const {
    double nodes = 0;
    for (const auto& [key, lines] : answers) nodes += std::stod(key.substr(key.rfind('|') + 1));
    return finished ? 1 : std::min(0.97, nodes / (WIDE + 9.0 * LOOK));
}

void Recapper::add(Recap::Part::Kind kind, std::string heading, std::string text, Bitboard squares, std::vector<Move> moves) {
    if (!text.empty() && text[0] == ' ') text.erase(0, 1);  // (put together from sentences that go on)
    found.parts.push_back({kind, std::move(heading), std::move(text), squares, std::move(moves)});
}

void Recapper::explain() {
    found = {};
    claimed.clear();
    threat = Move();
    threatCost = 0;
    stopped = wins = greedy = false;
    lasts = true;
    found.start = start;
    if (is_over(start)) { found.over = true; found.title = "The game is over here: there's nothing to plan."; return; }
    const std::vector<PlanLine>& wide = ask(start, 4, WIDE);
    found.score = wide[0].score;
    found.line = wide[0].moves;
    bestPoints = points(wide[0].score);
    secondPoints = wide.size() > 1 ? points(wide[1].score) : 0;
    const Move best = found.line[0], last = start.moves_made() > 0 ? start.last_move() : Move();
    takesBack = best.is_capture() && !last.is_null() && last.is_capture() && last.to() == best.to();
    if (!is_over(played(start, {best}))) choose_line();
    tell_stand();
    tell_threat();
    tell_move();
    tell_next();
    tell_others();
    tell_lesson();
}

// How the game goes on. Of moves that are equally good, a person plays the one
// that doesn't give up a rook on the way.
void Recapper::choose_line() {
    const Move best = found.line[0];
    const Board after = played(start, {best});
    const PlanLine& reply = ask(after, 1, LOOK)[0];
    bestPoints = std::min(bestPoints, points(flipped(reply.score)));
    found.line = joined(best, reply.moves);
    if (found.line.size() < 3 || found.score.mateIn) return;
    const std::vector<Move> two{best, found.line[1]};
    const Board then = played(start, two);
    if (is_over(then)) return;
    const std::vector<PlanLine>& ways = ask(then, 3, LOOK);
    std::size_t way = 0;
    if (gives_up(then, ways[0].moves[0]))
        for (std::size_t i = ways.size(); i-- > 1;)
            if (points(ways[i].score) >= points(ways[0].score) - SAME && !gives_up(then, ways[i].moves[0])) way = i;
    found.line = two;
    found.line.insert(found.line.end(), ways[way].moves.begin(), ways[way].moves.end());
}

void Recapper::tell_stand() {
    const Color us = start.side_to_move();
    const MaterialText m = material_text(start, us);
    const int state = state_of(found.score);
    found.materialValue = m.value;
    found.material = m.text;
    const std::string they = name_of(opposite(us));
    if (takesBack) {
        // Not settled yet: count when it's taken back.
        const Board after = played(start, {found.line[0]});
        if (std::abs(material_text(after, us).value) < std::abs(m.value) || m.value < 0) {
            const MaterialText then = material_text(after, us);
            found.materialValue = then.value;
            found.material = they + " has just taken something, so you take back. After that " + (starts(then.text, "Material") ? "material is even" : "you" + then.text.substr(3));
        }
    }
    const double v = found.materialValue;
    std::string t;
    if (state == 5) t = v < -0.5 ? ", but that doesn't matter: you have a forced checkmate" : ", and it gets better: you have a forced checkmate";
    else if (state == -5) t = v > 0.5 ? ", but " + they + " has a forced checkmate, so all you can do is hold out" : ", and " + they + " has a forced checkmate. All you can do is hold out";
    else if (v >= 0.5) t = state >= 2 ? std::string(", and you're ") + state_text(state) : state == 1 ? ", but it's closer than that sounds: you're only a bit better" : state == 0 ? ", but " + they + " has enough for it: the position is about equal" : std::string(", and still you're ") + state_text(state);
    else if (v <= -0.5) t = state <= -1 ? std::string(", and you're ") + state_text(state) : state == 0 ? ", but you have enough for it: the position is about equal" : std::string(threat.is_null() && wins ? ", but it's your move, and that changes everything: you're " : ", but don't worry: you're actually ") + state_text(state);
    else t = state == 0 ? ", and so is the position" : state > 0 ? std::string(", but you're ") + state_text(state) : std::string(", but you're ") + state_text(state);
    if (v > -0.5 && v < 0.5 && state == 0 && !starts(found.material, "Material")) t = ", and the position is about equal";
    found.verdict = t;
    add(Recap::Part::STAND, "Where you stand", found.material + t + ".");
    claimed.push_back({RecapClaim::STANDS, {}, state});
}

void Recapper::tell_threat() {
    const Color us = start.side_to_move();
    const std::string they = name_of(opposite(us));
    if (start.in_check()) {
        add(Recap::Part::THREAT, "First things first", "You're in check, so there isn't much choice.", start.checkers() | square_bb(start.king_square(us)));
        return;
    }
    if (found.score.mateIn > 0) return;
    const Board free = pass_from(start);
    if (is_over(free)) return;
    const PlanLine& pass = ask(free, 1, LOOK)[0];
    threatCost = bestPoints - points(flipped(pass.score));
    const Move wish = pass.moves[0];
    if (threatCost < THREAT) {
        found.quiet = true;
        return;
    }
    // Is it a threat, or is only your own chance gone then?
    const LineStory story = tell(free, to_quiet_end(free, {pass.moves.begin(), pass.moves.begin() + std::min<std::size_t>(pass.moves.size(), 7)}), 0);
    const std::vector<MoveFact> facts = move_facts(free, wish, from(pass.moves, 1));
    const bool real = !story.empty() || pass.score.mateIn > 0 || (!facts.empty() && (facts[0].kind == MoveFact::ATTACKS || facts[0].kind == MoveFact::PINS || facts[0].kind == MoveFact::WINS || facts[0].kind == MoveFact::TAKES ));
    // A check, or a loss as big as this, is one whatever it does on the board.
    const bool heavy = threatCost >= 2 * THREAT || played(free, {wish}).in_check();
    if (takesBack) return;
    // They'd only bring something to safety: then it's your chance that is gone.
    const bool saves = !facts.empty() && (facts[0].kind == MoveFact::SAVES || facts[0].kind == MoveFact::PROTECTS);
    if (!pass.score.mateIn && story.empty() && !played(free, {wish}).in_check() && (saves || !real)) {
        const std::string does = saves ? short_clause(facts_text(facts, 24, 1)) : "";
        add(Recap::Part::THREAT, "Why it has to be now", "There's a chance here, and it won't last: if you wait, " + they + " plays " + bold(free, wish) + (does.empty() ? "" : ", which " + does) + ", and it's gone.", square_bb(wish.to()), {wish});
        claimed.push_back({RecapClaim::THREAT, {Move(), wish}});
        lasts = false;
        return;
    }
    if (!(real || heavy)) return;
    // Lost anyway: then only what can be seen on the board is worth a word.
    if (state_of(found.score) <= -4 && !pass.score.mateIn && story.empty()) return;
    threat = wish;
    const int then = state_of(flipped(pass.score)), now = state_of(found.score);
    Bitboard squares = square_bb(wish.to());
    const std::string name = bold(free, wish);
    std::string text = "If you did nothing, " + they + " would play " + name;
    // A check on a file where the king has no pawn in front of it.
    const Square k = start.king_square(us);
    const PieceType mover = type_of(start.piece_on(wish.from()));
    const bool down = (mover == ROOK || mover == QUEEN) && !wish.is_capture() && file_of(wish.to()) == file_of(k) && played(free, {wish}).in_check() && !(file_bb(file_of(k)) & start.pieces(us, PAWN));
    if (pass.score.mateIn > 0) text += pass.score.mateIn == 1 ? ", and that's checkmate" : ", and it's checkmate in " + std::to_string(pass.score.mateIn);
    else if (down) text += ", a check right down the " + file_text(file_of(k)) + ". You have no pawn there to hide behind", squares |= square_bb(k);
    else if (!story.empty()) {
        const std::string what = !facts.empty() && facts[0].kind == MoveFact::WINS ? short_clause(facts[0].text) : story.what();
        text += ", which " + what;
    } else if (const std::string does = does_text(free, pass.moves, Move(), 1, &squares); !does.empty()) text += ", which " + short_clause(does);
    text += ".";
    if (!pass.score.mateIn) {
        if (now > 0 && then < 0) text += " And just like that, " + is_now(then, they) + ".";
        else if (now > 0 && then == 0) text += " Then your advantage is gone.";
        else if (now >= 0 && then < 0) text += " Then " + is_now(then, they) + ".";
        else if (then < now) text += " Then " + (then < 0 ? is_now(then, they) : std::string("you're only ") + state_text(then)) + ".";
    }
    add(Recap::Part::THREAT, "What " + they + " wants", text, squares, {wish});
    claimed.push_back({RecapClaim::THREAT, {Move(), wish}});
}

void Recapper::tell_move() {
    const Color us = start.side_to_move();
    const std::string they = name_of(opposite(us));
    const std::vector<Move>& line = found.line;
    const Move best = line[0], last = start.moves_made() > 0 ? start.last_move() : Move();
    const Board after = played(start, {best});
    const std::string name = move_text(start, best);
    MoveList legal;
    generate_legal_moves(start, legal);
    Bitboard squares = square_bb(best.to());
    std::vector<Move> show{best};
    std::string text;

    if (legal.size() == 1) {
        found.title = name + " is the only legal move";
        add(Recap::Part::MOVE, "The move: " + name, "It's the only legal move, so there's nothing to think about.", squares, show);
        return;
    }
    if (found.score.mateIn > 0) {
        const int n = found.score.mateIn;
        found.title = n == 1 ? name + " is checkmate" : "Mate in " + std::to_string(n) + ": " + name;
        wins = true;
        if (n == 1) text = bold(name) + " ends the game on the spot.";
        else {
            const LineStory story = tell(start, line, 0);
            text = bold(name) + " and " + they + " can't get away any more: it's mate in " + std::to_string(n) + ", whatever " + they + " tries.";
            for (const std::string& how : story.how) if (starts(how, name.c_str())) { text += " It" + with_dot(how.substr(name.size())); break; }
        }
        add(Recap::Part::MOVE, "The move: " + name, with_dot(text), squares, show);
        return;
    }

    // Does it win something? Two looks have to agree.
    const std::vector<PlanLine>& wide = ask(start, 4, WIDE);
    const auto soon = [&](const std::vector<Move>& moves) { return tell(start, to_quiet_end(start, {moves.begin(), moves.begin() + std::min<std::size_t>(moves.size(), 7)}), 0); };
    const LineStory story = soon(line);
    const LineStory first = soon(wide[0].moves);
    const std::vector<MoveFact> facts = move_facts(start, best, from(line, 1), last);
    const bool atOnce = !facts.empty() && facts[0].kind == MoveFact::WINS;
    // A pawn that is only won some moves later often isn't: that isn't told.
    const auto much = [&](const std::vector<Move>& moves) { return material_won(start, to_quiet_end(start, first_of(moves, 7)), 0) >= 200; };
    // A pawn that is just taken back isn't won, unless both looks end up ahead.
    MoveList replies;
    generate_legal_moves(after, replies);
    const bool back = std::any_of(replies.begin(), replies.end(), [&](Move m) { return m.to() == best.to(); });
    // Nor is a piece if they take one, too.
    const int left = std::min(material_won(start, to_quiet_end(start, first_of(line, 7)), 0), material_won(start, to_quiet_end(start, first_of(wide[0].moves, 7)), 0));
    const bool pawn = best.flag() == EP_CAPTURE || (best.is_capture() && type_of(start.piece_on(best.to())) == PAWN);
    // And a move that only goes after something has to get it in both looks.
    const bool traded = best.is_capture() && !pawn && back && exchange(start, best.to(), us) < 150;
    const bool swap = atOnce && (traded || left < (pawn && back ? 200 : pawn ? 60 : 150));
    wins = !takesBack && !swap && !story.empty() && !story.mateIn && !first.empty() && (atOnce || (first.what() == story.what() && much(line) && much(wide[0].moves)));
    // It has to be won whatever they answer: against each answer that is nearly
    // as good as the best one, too. (And if their taking back isn't in the line,
    // it would have to be a win all the same.)
    if (wins && !is_over(after)) {
        if (traded && (line.size() < 2 || line[1].to() != best.to())) wins = false;
        const std::vector<PlanLine>& replying = ask(after, 2, LOOK);
        for (const PlanLine& a : replying) {
            if (points(a.score) < points(replying[0].score) - WORSE) continue;
            std::vector<Move> whole{best};
            whole.insert(whole.end(), a.moves.begin(), a.moves.begin() + std::min<std::size_t>(a.moves.size(), 8));
            if (material_won(start, to_quiet_end(start, whole), 0) < (pawn ? 60 : 150)) wins = false;
        }
    }
    const bool unsure = !wins && !takesBack;
    std::string does = does_text(start, line, last, threat.is_null() ? 2 : 1, &squares);
    const bool plain = atOnce;
    bool counter = false;  // it lets them have it, and hits back
    if (wins) {
        text = bold(name) + " " + (plain ? short_clause(facts[0].text) : story.what()) + ".";
        // How: what the move itself does, if that has a name.
        if (!plain) for (const std::string& how : story.how) if (starts(how, name.c_str())) { text += " It" + with_dot(how.substr(name.size())); break; }
        claimed.push_back({RecapClaim::WINS, {best}});
    } else if (!does.empty()) {
        if (unsure && starts(does, "wins ")) {
            does = (best.is_capture() ? "takes" : "goes after") + does.substr(4);
            // "... for a knight" is the price of getting it.
            if (const std::size_t price = does.find(" for "); !best.is_capture() && price != std::string::npos) does.erase(price, does.find(" and ", price) - price);
        }
        text = bold(name) + " " + does + ".";
    }

    // What becomes of the threat?
    if (!threat.is_null()) {
        const std::string wish = bold(pass_from(start), threat);
        const Move again = still(after, threat);
        if (best.is_capture() && best.to() == threat.from()) {
            text += " And that was the piece " + they + " wanted to play " + wish + " with, so the threat is gone.";
            stopped = true;
        } else if (best.from() == threat.to()) {
            text += " So " + they + " can't take it with " + wish + " any more.";
            stopped = true;
        } else if (again.is_null()) {
            text += " And now " + wish + " isn't even possible any more.";
            stopped = true;
        } else {
            const Board there = played(after, {again});
            if (is_over(there)) return;
            const PlanLine& refute = ask(there, 1, LOOK)[0];
            // Nothing they do is better than the best answer, so it's enough that it isn't one.
            if (line.size() < 2 || line[1] != again) {
                stopped = true;
                Bitboard shown = 0;
                std::string what = refute.score.mateIn > 0 ? std::string("mates") : purpose_text(there, refute.moves, 30, &shown);
                const Move reply = refute.moves[0];
                const bool even = again.is_capture() && again.flag() != EP_CAPTURE && value_of(type_of(after.piece_on(again.from()))) <= value_of(type_of(after.piece_on(again.to())));
                if (starts(what, "takes back") || (even && reply.to() == again.to())) what = "takes back";
                text += " Now look at " + wish + " again: this time you have " + bold(there, refute.moves[0]) + (what.empty() ? ", and nothing bad happens." : ", which " + what + ".");
                claimed.push_back({RecapClaim::STOPPED, {best, again}});
            } else if (!refute.score.mateIn) {
                Bitboard shown = 0;
                const std::string what = purpose_text(there, refute.moves, 30, &shown);
                const Move reply = refute.moves[0];
                if (again.is_capture() && reply.to() == again.to()) {
                    // They can still take it, but now it's a trade.
                    text += " " + they + " can still play " + wish + ", but then you simply take back with " + bold(there, reply) + ".";
                    stopped = true;
                } else if (starts(what, "wins") || starts(what, "attacks") || starts(what, "takes") || starts(what, "pins") || starts(what, "forks") || starts(what, "threatens")) {
                    counter = true;
                    text += " You can't stop " + wish + " in a good way, so hit back: after it you have " + bold(there, reply) + ", which " + what + ".";
                } else text += " You can't really stop " + wish + ", but you're ready for it: then you play " + bold(there, reply) + (what.empty() ? "." : ", which " + what + ".");
            }
        }
    } else if (!wins && !after.in_check() && !is_over(pass_from(after))) {
        // Does it threaten something itself?
        const Board free = pass_from(after);
        const PlanLine& twice = ask(free, 1, LOOK)[0];
        if (points(twice.score) - bestPoints >= THREAT || twice.score.mateIn > 0) {
            const LineStory next = tell(free, to_quiet_end(free, twice.moves), 0);
            const Move then = twice.moves[0];
            if (!next.empty() && !next.mateIn && then.from() == best.to() && then.is_capture() && does.find("attack") != std::string::npos && type_of(after.piece_on(then.to())) != PAWN) {
                // "Attacks the queen, and threatens to take the queen" is the same twice.
                text += " " + they + " has to do something about that first.";
                show.push_back(then);
                found.quiet = false;
            } else if (!next.empty()) {
                text += (text.empty() ? bold(name) + " comes with a threat: " : " It comes with a threat, too: ") + bold(free, twice.moves[0]) + " next, which " + purpose_text(free, twice.moves, 24) + ".";
                show.push_back(twice.moves[0]);
                found.quiet = false;
            }
        }
    }
    if (secondPoints <= bestPoints - ALONE) {
        const int now = state_of(found.score), other = state_of(wide.size() > 1 ? wide[1].score : LineScore{});
        text += now > 0 && other <= 0 ? " It's the only move that keeps your advantage." : now >= 3 && other < 3 ? " It's the only move that keeps the win." : now == 0 && other < 0 ? " It's the only move that holds." : " No other move comes close.";
        claimed.push_back({RecapClaim::ONLY, {best}});
        found.quiet = false;
    }
    if (does.empty() && !wins && (text.empty() || starts(text, " "))) text = bold(name) + " " + quiet_text(start, line, last, state_of(found.score), &squares) + "." + text;
    if (wins) found.quiet = false;
    else if (!lasts) {
        // A chance is something to win. Else it's only that waiting is bad.
        std::erase_if(found.parts, [](const Recap::Part& p) { return p.kind == Recap::Part::THREAT; });
        std::erase_if(claimed, [](const RecapClaim& c) { return c.kind == RecapClaim::THREAT; });
    }

    found.title = wins ? capital(name) + " " + (plain ? short_clause(facts[0].text) : story.what())
                : start.in_check() ? "Get out of check with " + name
                : takesBack ? "Take back: " + name
                : counter ? "Hit back with " + name
                : !threat.is_null() && stopped ? "Stop the threat first: " + name
                : "Play " + name;
    if (found.title.find(", which") != std::string::npos) found.title = found.title.substr(0, found.title.find(", which"));
    add(Recap::Part::MOVE, "The move: " + name, text, squares, show);
}

// The next moves, as a story. What is left at the end is counted on the board.
void Recapper::tell_next() {
    if (found.score.mateIn || found.line.size() < 3) return;
    const Color us = start.side_to_move();
    const std::string they = name_of(opposite(us));
    // Until it's calm: two own moves after the first at most, unless something hangs.
    const std::vector<Move> all{found.line.begin(), found.line.begin() + std::min<std::size_t>(found.line.size(), 7)};
    const std::vector<Move> calm = to_quiet_end(start, all);
    std::size_t end = 3;
    while (end + 2 <= all.size() && end < 5 && (all[end - 1].is_capture() || all[end].is_capture() || played(start, {all.begin(), all.begin() + end}).in_check())) end += 2;

    Board at = played(start, {found.line[0]});
    std::string text;
    Bitboard squares = 0;
    std::vector<Move> moves;
    Move last = found.line[0];
    for (std::size_t i = 1; i < end; ++i) {
        const Move m = all[i];
        const std::vector<Move> rest = from(all, i);
        const bool own = i % 2 == 0;
        std::string does = short_clause(does_text(at, rest, last, 1, &squares));
        const bool back = starts(does, "takes back");
        if (back) does.clear();
        if (i == 1) text = back ? they + " takes back with " + bold(at, m) : they + "'s best answer is " + bold(at, m);
        else if (!own) text += back ? " " + they + " takes back with " + bold(at, m) : " " + they + " answers " + bold(at, m);
        else text += back ? ", and you take back with " + bold(at, m) : i == 2 ? ", and then you play " + bold(at, m) : ", and you go on with " + bold(at, m);
        // Of their moves only what you would feel.
        const bool felt = starts(does, "wins") || starts(does, "takes") || starts(does, "attacks") || starts(does, "gives check") || starts(does, "trades") || starts(does, "gets") || starts(does, "protects") || starts(does, "pins");
        if (!does.empty() && (own || (i == 1 && felt))) text += ", which " + does;
        if (own) text += ".";
        if (own) moves.push_back(m);
        squares |= square_bb(m.to());
        at.make_move(m);
        last = m;
    }
    if (text.back() != '.') text += ".";
    // What is left?
    const std::size_t counted = std::max(calm.size(), end);
    const Board then = played(start, {found.line.begin(), found.line.begin() + std::min(counted, all.size())});
    const MaterialText left = material_text(then, us);
    if (calm.size() <= end + 1) {
        if (left.text == found.material) { if (std::abs(left.value) >= 1) text += std::string(" You're still ") + left.text.substr(7) + "."; }
        else if (starts(left.text, "Material")) text += " And material is even again.";
        else text += " Count the pieces then: you" + left.text.substr(3) + ".";
    }
    add(Recap::Part::NEXT, "What happens next", text, squares, moves);
}

// The moves that look good, and aren't.
void Recapper::tell_others() {
    const Color us = start.side_to_move();
    const std::string they = name_of(opposite(us));
    if (found.score.mateIn > 0 && found.score.mateIn <= 3) return;
    const Move best = found.line[0];
    const std::vector<PlanLine>& wide = ask(start, 4, WIDE);
    struct Try { Move move; int pull; };  // pull: how tempting it is
    std::vector<Try> tries;
    const auto add_try = [&](Move m, int pull) {
        if (m == best || !is_legal(start, m)) return;
        for (const Try& t : tries) if (t.move == m) return;
        const Board after = played(start, {m});
        const int takes = m.flag() == EP_CAPTURE ? 100 : m.is_capture() ? value_of(type_of(start.piece_on(m.to()))) : 0;
        if (takes) pull += takes - std::max(0, exchange(after, m.to(), opposite(us))) >= 100 ? 40 : 15;
        if (after.in_check()) pull += 20;
        tries.push_back({m, pull});
    };
    const std::vector<PlanLine>& glance = ask(start, 5, GLANCE);  // what stands out at first sight
    for (std::size_t i = 0; i < glance.size(); ++i) if (!glance[i].moves.empty()) add_try(glance[i].moves[0], 25 - 5 * int(i));
    for (std::size_t i = 1; i < wide.size(); ++i) add_try(wide[i].moves[0], 12 - 3 * int(i));
    std::stable_sort(tries.begin(), tries.end(), [](const Try& a, const Try& b) { return a.pull > b.pull; });

    const int now = state_of(found.score);
    std::vector<Move> answers_told;
    int told = 0;
    bool plainTold = false;
    for (std::size_t i = 0; i < tries.size() && i < 3 && told < 2; ++i) {
        const Move m = tries[i].move;
        const Board at = played(start, {m});
        if (is_over(at)) continue;
        LineScore s = flipped(ask(at, 1, LOOK)[0].score);
        if (points(s) > bestPoints - WORSE) continue;
        // A longer look has to agree, and what's told is the milder of the two.
        const PlanLine& reply = ask(at, 1, AGAIN)[0];
        if (points(flipped(reply.score)) > points(s)) s = flipped(reply.score);
        if (points(s) > bestPoints - WORSE) continue;
        const int then = state_of(s);
        if (then >= 3) continue;  // it wins as well: nothing to warn about
        if (takesBack && !m.is_capture() && !at.in_check()) continue;  // not taking back: nobody has to be told
        const Move answer = reply.moves[0];
        const std::string name = move_text(start, m);
        Bitboard squares = square_bb(m.to());
        std::string text;
        const int takes = m.flag() == EP_CAPTURE ? 100 : m.is_capture() ? value_of(type_of(start.piece_on(m.to()))) : 0;
        const bool grabs = takes && takes - std::max(0, exchange(at, m.to(), opposite(us))) >= 100;
        if (grabs && m.flag() != EP_CAPTURE) text = "It grabs the " + piece_on_text(start, m.to()) + ", so it's tempting. ", greedy = true;
        else if (at.in_check()) text = "It's a check, so it's tempting. ";
        else if (takes && m.flag() != EP_CAPTURE) text = "Taking the " + piece_on_text(start, m.to()) + " looks natural. ";
        else if (plainTold) continue;
        else {
            constexpr const char* NORMAL[] = {"It looks like a perfectly normal move. ", "Nothing looks wrong with it at first sight. ", "It looks sensible enough. "};
            text = NORMAL[(int(m.from()) + int(m.to())) % 3], plainTold = true;
        }
        if (s.mateIn < 0) text += "But " + bold(at, answer) + (s.mateIn == -1 ? " is checkmate." : " starts a checkmate in " + std::to_string(-s.mateIn) + ".");
        else {
            const bool same = !threat.is_null() && still(at, threat) == answer;
            Bitboard shown = 0;
            // What the answer does at once is easier to see than what comes of it.
            std::string why = short_clause(does_text(at, reply.moves, m, 1, &shown));
            if (!starts(why, "attacks the") && !starts(why, "wins the") && !starts(why, "takes the") && !starts(why, "pins")) why = purpose_text(at, first_of(reply.moves, 6), 30, &shown);
            if (m.is_capture() && !grabs && answer.to() == m.to()) why = "takes back";
            squares |= shown;
            if (same) text += "But it does nothing about " + bold(at, answer) + (why.empty() ? "" : ", which " + why);
            else if (std::find(answers_told.begin(), answers_told.end(), answer) != answers_told.end()) continue;
            else text += "But then " + they + " has " + bold(at, answer) + (why.empty() ? "" : ", which " + why);
            text += ". ";
            if (then >= now) text += now > 0 ? std::string("You'd still be ") + state_text(then) + ", but by much less." : now == 0 ? "It isn't lost yet, but it's worse for you." : "That makes it even harder.";
            else if (now > 0 && then <= 0) text += then == 0 ? "And your advantage is gone: " + would_be(0, they) + "." : "And suddenly " + would_be(then, they) + ".";
            else if (then > 0) text += now >= 3 && then == 2 ? "You'd still be better, but a big part of your advantage is gone." : std::string("You'd only be ") + state_text(then) + ".";
            else text += capital(would_be(then, they)) + ".";
        }
        answers_told.push_back(answer);
        add(Recap::Part::ALTERNATIVE, "What about " + name + "?", text, squares, {m, answer});
        claimed.push_back({RecapClaim::WORSE, {m}});
        claimed.push_back({RecapClaim::ENDS, {m}, then});
        ++told;
    }
}

// What to take along. Only if this position really was an example of it.
void Recapper::tell_lesson() {
    const Move best = found.line[0];
    const Color us = start.side_to_move();
    const PieceType mover = type_of(start.piece_on(best.from()));
    const bool trades = best.is_capture() && best.flag() != EP_CAPTURE && mover != PAWN && type_of(start.piece_on(best.to())) != PAWN && value_of(mover) == value_of(type_of(start.piece_on(best.to())));
    const std::vector<MoveFact> facts = move_facts(start, best, from(found.line, 1));
    const bool offers = std::any_of(facts.begin(), facts.end(), [](const MoveFact& f) { return f.kind == MoveFact::OFFERS_TRADE; });
    const bool attacks = std::any_of(facts.begin(), facts.end(), [](const MoveFact& f) { return f.kind == MoveFact::ATTACKS && f.weight >= 40; });
    const bool open = !threat.is_null() && played(pass_from(start), {threat}).in_check() && !(file_bb(file_of(start.king_square(us))) & start.pieces(us, PAWN));
    std::string text;
    const bool check = played(start, {best}).in_check();
    if (found.score.mateIn > 0) text = check ? "Always look at the checks first. If one of them leads to mate, nothing else matters." : "Not every mate starts with a check. Taking away the last squares of the king can be stronger.";
    else if (!threat.is_null() && trades && found.materialValue >= 2) text = "When you're ahead and under fire, trade pieces. Every attacker that leaves the board makes the attack weaker, and your extra material stays.";
    else if (!threat.is_null() && greedy) text = "Before you grab something, ask what the other side would play next. Safety first, then the pawns.";
    else if ((trades || (offers && !wins && threat.is_null())) && found.materialValue >= 2) text = "When you're ahead, trade pieces, not pawns. The fewer pieces are left, the more your extra material counts.";
    else if (!threat.is_null() && best.from() == threat.to() && attacks) text = "If a piece is attacked, don't just move it away. Look for a square where it attacks something itself.";
    else if (!threat.is_null() && (best.flag() == KING_CASTLE || best.flag() == QUEEN_CASTLE)) text = "Castle in time. Many tricks only work while the king is still in the middle.";
    else if (!threat.is_null() && attacks) text = "The best defense is often a threat of your own.";
    else if (!threat.is_null() && open) text = "When your king is open, look at their checks before anything else.";
    else if (wins && (best.is_capture() || check)) text = "Look at checks, captures and attacks first. That's how you find moves like this one.";
    else if (greedy) text = "Not everything that can be taken should be taken. Look one move further.";
    if (!text.empty()) add(Recap::Part::LESSON, "Remember", text);
}

namespace {

// Every sentence starts with a capital, but "30... h5" isn't a new one.
std::string sentences(std::string s) {
    for (std::size_t i = 1; i + 2 < s.size(); ++i)
        if (s[i] == '.' && s[i + 1] == ' ' && s[i - 1] != '.' && !(s[i - 1] >= '0' && s[i - 1] <= '9') && s[i + 2] >= 'a' && s[i + 2] <= 'z') s[i + 2] = char(s[i + 2] - 'a' + 'A');
    return s;
}

// An imbalance as somebody would say it: "White's king isn't safe".
std::string said(const Imbalance& i, Color us) {
    const bool own = i.good == us;
    const std::string they = name_of(opposite(us)), your = own ? "your " : they + "'s ", theirs = own ? they + "'s " : "your ";
    const auto have = [&](const std::string& what) { return (own ? "you have " : they + " has ") + what; };
    const std::string detail = to_you(i.detail, us);
    const std::string after = i.name.find(" on ") == std::string::npos ? "" : i.name.substr(i.name.find(" on "));
    switch (i.kind) {
        case Imbalance::BISHOP_PAIR: return have("both bishops, and " + std::string(own ? they + " doesn't" : "you don't"));
        case Imbalance::LONE_BISHOP: {
            const std::string shade = i.name.find("light") != std::string::npos ? "light" : "dark";
            return own ? they + " has no " + shade + "-squared bishop to challenge yours" : "you have no " + shade + "-squared bishop to challenge " + they + "'s";
        }
        case Imbalance::BAD_BISHOP: return theirs + "bishop" + after + " is stuck behind its own pawns";
        case Imbalance::BETTER_ROOKS: return starts(i.detail, "the rook") ? your + i.detail.substr(4) : your + (i.many ? "rooks are" : "rook is") + " more active";
        case Imbalance::BETTER_MINORS:
            if (starts(i.detail, "no pawn can chase the ")) { std::string piece = i.detail.substr(22); return "no pawn can chase " + your + piece; }
            if (starts(i.detail, "they have") || starts(i.detail, "it has")) return your + (i.many ? "knights and bishops have" : "minor piece has") + " more room to work with";
            return detail;
        case Imbalance::BETTER_QUEEN: return your + "queen is more active";
        case Imbalance::PASSED_PAWN: return have((i.many ? "passed pawns" : "a passed pawn") + after) + (i.detail.find("close to") != std::string::npos ? (i.many ? ", close to becoming queens" : ", close to becoming a queen") : "");
        case Imbalance::PAWNS:
            if (i.name.find("weak pawn") != std::string::npos) return theirs + (i.many ? "pawns" : "pawn") + after + (i.many ? " are weak: no other pawn can protect them" : " is weak: no other pawn can protect it");
            if (i.name.find("isolated") != std::string::npos) return theirs + (i.many ? "pawns" : "pawn") + after + (i.many ? " are" : " is") + " isolated";
            if (i.name.find("doubled") != std::string::npos) return (own ? they + " has" : "you have") + std::string(" doubled pawns");
            return theirs + "pawns are scattered";
        case Imbalance::SPACE: return have("more space");
        case Imbalance::DEVELOPMENT: return (own ? "you're" : they + " is") + std::string(" ahead in development");
        case Imbalance::KING: return theirs + "king isn't safe: " + i.detail;
        case Imbalance::ACTIVE_KING: return your + "king is more active";
        default: return "";
    }
}

// The same as the thing itself: "your two bishops", "White's unsafe king".
std::string thing(const Imbalance& i, Color us) {
    const bool own = i.good == us;
    const std::string they = name_of(opposite(us)), your = own ? "your " : they + "'s ", theirs = own ? they + "'s " : "your ";
    switch (i.kind) {
        case Imbalance::MATERIAL: return your + "extra material";
        case Imbalance::BISHOP_PAIR: return your + "two bishops";
        case Imbalance::LONE_BISHOP: return your + (i.name.find("light") != std::string::npos ? "light" : "dark") + "-squared bishop";
        case Imbalance::BAD_BISHOP: return theirs + "bad bishop";
        case Imbalance::BETTER_ROOKS: return your + (i.many ? "active rooks" : "active rook");
        case Imbalance::BETTER_MINORS: return your + "well-placed pieces";
        case Imbalance::BETTER_QUEEN: return your + "active queen";
        case Imbalance::PASSED_PAWN: return your + (i.many ? "passed pawns" : "passed pawn");
        case Imbalance::PAWNS: return theirs + "weak pawns";
        case Imbalance::SPACE: return your + "extra space";
        case Imbalance::DEVELOPMENT: return your + "lead in development";
        case Imbalance::KING: return theirs + "unsafe king";
        case Imbalance::ACTIVE_KING: return your + "active king";
        default: return "";
    }
}

std::string start_of(const std::string& s) {  // its first three words
    std::size_t at = 0;
    for (int i = 0; i < 3 && at != std::string::npos; ++i) at = s.find_first_of(" :", at + (i > 0));
    return s.substr(0, at);
}
// What the best move has to do with why the score is what it is. One sentence,
// or nothing: proven (it's a bad move without it) goes before what can be seen.
std::string link(const BalanceStory& balance, const Move best, const std::string& told, Color us) {
    for (const BalanceStory::Reason& r : balance.reasons)
        if (!r.because.empty() && r.what.good == us && (r.what.kind == Imbalance::KING || r.what.kind == Imbalance::BETTER_QUEEN)) return " It only works with the queens on the board, though: without them, it wouldn't be good.";
        else if (!r.because.empty() && r.what.good == us) return " And it only works because of " + thing(r.what, us) + ": " + r.because.substr(0, r.because.find(',')) + ", it wouldn't be good.";
    for (const BalanceStory::Reason& r : balance.reasons) {
        if (r.when != 0 || r.moves.empty() || r.moves[0] != best || r.use.find("gives check") != std::string::npos || r.use.find("starts the exchange") != std::string::npos) continue;
        // "18. Rd7 brings the rook in"
        const std::size_t name = r.use.find(' ', r.use.find(' ') + 1);
        if (name == std::string::npos) continue;
        const std::string does = to_you(r.use.substr(name + 1), us);
        const bool own = r.what.good == us, twice = does.empty() || told.find(start_of(does)) != std::string::npos;
        // "It" has to be clear, and something that is worth saying.
        const bool vague = (r.what.many || r.what.kind == Imbalance::BETTER_MINORS || r.what.kind == Imbalance::DEVELOPMENT) && (does.find(" it") != std::string::npos || does.find("one of them") != std::string::npos || does.find("one more piece") != std::string::npos);
        if (vague || (does.find("more piece") != std::string::npos) || does.find("by one") != std::string::npos) return "";
        if (twice && !own) return " That does something about " + thing(r.what, us) + ", too.";
        return (own ? " That's how you make the most of " : " It also does something about ") + thing(r.what, us) + (twice ? "." : ": it " + does + ".");
    }
    return "";
}

}  // namespace

Recap tell_recap(const Recap& recap, const BalanceStory* balance, const GamePlan* plan) {
    Recap told = recap;
    if (told.over || told.parts.empty()) return told;
    const Color us = told.start.side_to_move();
    const std::string they = name_of(opposite(us));
    // Why the score is what it is, apart from the pieces that were counted.
    if (balance && !told.score.mateIn) {
        std::vector<std::string> good, bad;
        Bitboard squares = 0;
        for (const BalanceStory::Reason& r : balance->reasons) {
            // Counted after an exchange: then it may not be there yet.
            if (r.what.kind == Imbalance::MATERIAL || (!balance->counted.empty() && r.use.empty())) continue;
            const std::string s = said(r.what, us);
            if (s.empty()) continue;
            auto& side = r.what.good == us ? good : bad;
            if (side.size() < 2) side.push_back(s), squares |= r.what.squares;
        }
        std::string why;
        // If a move wins something, that's the reason, and not how the rooks stand.
        const bool won = std::any_of(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::MOVE && p.text.find("** wins ") != std::string::npos; });
        if (!balance->counted.empty() || (won && !balance->explained)) good.clear(), bad.clear();
        const int state = state_of(told.score);
        const auto join = [](std::vector<std::string> all) {
            for (std::string& s : all) if (starts(s, "Your ") || starts(s, "You ")) s[0] = 'y';
            return all.size() == 2 ? all[0] + ", and " + all[1] : all[0];
        };
        if (!good.empty()) why += (state < 0 ? " On the bright side, " : good.size() == 1 ? " One thing going for you: " : " You've got two things going for you: ") + join(good) + ".";
        if (!bad.empty()) why += (state < 0 ? good.empty() ? " Here's the trouble: " : " But " : " What to watch out for: ") + join(bad) + ".";
        if (!why.empty()) told.parts[0].text += why, told.parts[0].squares |= squares;
        // With a threat or something to win there's enough to say about the move.
        const bool threat = std::any_of(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::THREAT; });
        if (!won && !threat && balance->counted.empty() && !told.line.empty())
            for (Recap::Part& p : told.parts) if (p.kind == Recap::Part::MOVE && std::count(p.text.begin(), p.text.end(), ' ') < 45) p.text += link(*balance, told.line[0], p.text, us);
    }
    // Nothing to win and nothing to stop: then it's about where the pieces go.
    if (plan && told.quiet && !plan->line.empty()) {
        const PlanStory story = tell_plan(*plan, nullptr);
        // The plan comes from other looks than the line that is told, so a piece
        // that goes somewhere else in the line isn't told about.
        int kept = 0, left = 0;
        const auto agrees = [&](const PlanStory::Part& p) {
            if (p.moves.empty()) return true;
            for (std::size_t i = 0; i < told.line.size(); i += 2)
                if (told.line[i].from() == p.moves[0].from())
                    return std::any_of(p.moves.begin(), p.moves.end(), [&](Move m) { return m.to() == told.line[i].to(); });
            return true;
        };
        // The plan has to show in the line that is told as well: a target that
        // the line did nothing about was mostly wrong.
        const auto in_line = [&](const std::vector<Move>& moves) {
            for (std::size_t i = 0; i < told.line.size(); i += 2)
                if (std::any_of(moves.begin(), moves.end(), [&](Move m) { return m.from() == told.line[i].from() && m.to() == told.line[i].to(); })) return true;
            return false;
        };
        const std::vector<Idea> ideas = find_ideas(told.start, told.line);
        const auto carried_out = [&](const Idea& idea) { return std::any_of(ideas.begin(), ideas.end(), [&](const Idea& i) { return same_idea(i, idea); }); };
        const bool target = story.about == PlanStory::TARGET && std::any_of(plan->themes[0].roles.begin(), plan->themes[0].roles.end(), [&](const Theme::Role& r) { return in_line(r.moves); });
        const bool idea = story.about == PlanStory::IDEA && carried_out(plan->ideas[plan->purpose]);
        if (target || idea) {
            if (idea) told.planIdeas = {plan->ideas[plan->purpose]};
            std::string text = with_dot(story.title);
            if (text[0] >= 'A' && text[0] <= 'Z') text[0] = char(text[0] - 'A' + 'a');
            if (!story.because.text.empty()) text += " " + with_dot(story.because.text);
            Bitboard squares = story.because.squares;
            std::vector<Move> moves;
            for (const PlanStory::Section& s : story.sections) {
                if (s.heading != "Who does what" && s.heading != "How") continue;
                for (const PlanStory::Part& p : s.parts) {
                    if (!agrees(p)) { ++left; continue; }
                    ++kept;
                    if (p.tag.empty()) { text += " " + with_dot(p.text); }
                    else if (p.tag != "Already") {
                        const std::size_t gap = p.tag.find(' ');
                        std::string piece = p.tag;
                        if (gap != std::string::npos && p.tag.size() == gap + 3) piece = p.tag.substr(0, gap) + " on " + p.tag.substr(gap + 1);
                        if (!piece.empty() && piece[0] >= 'A' && piece[0] <= 'Z') piece[0] = char(piece[0] - 'A' + 'a');
                        text += " Your " + piece + " " + with_dot(p.text);
                    }
                    squares |= p.squares;
                    moves.insert(moves.end(), p.moves.begin(), p.moves.end());
                }
            }
            if (moves.size() > 3) moves.resize(3);
            const auto after = std::find_if(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::MOVE; });
            if (kept || !left) told.parts.insert(after, {Recap::Part::PLAN, "The plan", sentences(to_you("Nothing is on fire, so think longer term. One good plan: " + text, us)), squares, moves});
        }
        // (What the engine's own games from here had most in common, if there's no
        // single plan, isn't told: it was right half the time.)
    }
    return told;
}

bool shorten(Recap& recap) {
    const auto last = [&](Recap::Part::Kind kind) {
        for (std::size_t i = recap.parts.size(); i-- > 0;) if (recap.parts[i].kind == kind) return int(i);
        return -1;
    };
    const auto drop = [&](int at) { if (at < 0) return false; recap.parts.erase(recap.parts.begin() + at); return true; };
    const int other = last(Recap::Part::ALTERNATIVE);
    const bool two = std::count_if(recap.parts.begin(), recap.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::ALTERNATIVE; }) > 1;
    if (two) return drop(other);
    // The moves are told already.
    if (!recap.line.empty() && last(Recap::Part::NEXT) >= 0) { recap.line.clear(); return true; }
    return drop(last(Recap::Part::LESSON)) || drop(last(Recap::Part::NEXT)) || drop(last(Recap::Part::ALTERNATIVE));
}
