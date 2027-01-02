// Tests for the recap of a position (recap.h). Prints "all checks passed", or
// each check that failed.
//
// How often it's right is measured by tools/recap_check, not here.

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "line_words.h"
#include "movegen.h"
#include "notation.h"
#include "plan_why.h"
#include "recap.h"
#include "setup.h"
#include "swaps.h"
#include "vision.h"
#include "words.h"
#include "../tools/play_out.h"

static std::atomic<int> failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)
#define SAME(a, b) do { const std::string x = (a), y = (b); if (x != y) { std::printf("FAIL line %d: \"%s\" instead of \"%s\"\n", __LINE__, x.c_str(), y.c_str()); ++failures; } } while (0)

static Board position(const std::string& fen) {
    Board b;
    if (!b.set_fen(fen)) { std::printf("FAIL: bad position %s\n", fen.c_str()); ++failures; }
    return b;
}
static bool has(const std::string& text, const char* words) { return text.find(words) != std::string::npos; }

// The recap, with much shorter looks than in the app.
static Recap recap(const Board& b, int part = 20, const std::vector<PlanLine>& seen = {}) {
    TranspositionTable tt(part == 1 ? 128 : 32);  // as in recap_check
    Recapper r(b, seen);
    int looks = 0;
    double last = -1;
    while (!r.done() && ++looks < 60) {
        CHECK(r.progress() < 1); CHECK(r.progress() >= last);
        last = r.progress();
        r.answer(plan_lines(look(r.position(), std::max(3000, r.nodes() / part), r.line_count(), tt)));
    }
    CHECK(r.done()); CHECK(r.progress() == 1);
    return r.result();
}
// What the engine next to the board shows: one line, which the recap is about then. For
// positions where several moves are equally good (Stockfish agrees), and one of them is meant.
static std::vector<PlanLine> shows(const Board& b, const std::vector<std::string>& san, int cp) {
    PlanLine l;
    l.score.cp = cp;
    Board at = b;
    std::string error;
    for (const std::string& s : san) { l.moves.push_back(parse_san(at, s, error)); CHECK(!l.moves.back().is_null()); at.make_move(l.moves.back()); }
    return {l};
}
static const Recap::Part* part(const Recap& r, Recap::Part::Kind kind) {
    for (const Recap::Part& p : r.parts) if (p.kind == kind) return &p;
    return nullptr;
}
static std::string text(const Recap& r, Recap::Part::Kind kind) { const Recap::Part* p = part(r, kind); return p ? p->text : ""; }

// What every recap has to be: whole sentences, moves between pairs of stars,
// nobody called by the wrong name. And in the order to think in: what is on the
// board, what they want, and only then the move.
static void check_words(const Recap& r) {
    // You wouldn't like to castle on one side if the best line castles on the other one.
    const std::string likes = "Next you'd like to play **";
    for (const Recap::Part& p : r.parts) if (const std::size_t at = p.text.find(likes); p.kind == Recap::Part::MOVE && at != std::string::npos && !r.line.empty()) {
        const std::size_t from = at + likes.size();
        const std::string name = p.text.substr(from, p.text.find("**", from) - from);
        std::string error;
        Board after = r.start;
        after.make_move(r.line[0]);
        const Move next = parse_san(pass_from(after), name.substr(name.rfind(' ') + 1), error);
        CHECK(!next.is_null());
        const bool castles = next.flag() == KING_CASTLE || next.flag() == QUEEN_CASTLE;
        const bool room = has(p.text, "room for castling") && !has(p.text, "but it has an idea");
        for (std::size_t i = 2; i < r.line.size() && (castles || room) && r.line[i - 1].to() != next.from(); i += 2)
            if (r.line[i].from() == next.from()) { CHECK(r.line[i].to() == next.to()); break; }
    }
    // Nothing to stop, but something is lost? Not both.
    for (const Recap::Part& p : r.parts) if (p.kind == Recap::Part::WISH && has(p.text, "Nothing you have to stop")) CHECK(!has(p.text, "which wins") && !has(p.text, "mate"));
    int stage = 0;
    for (const Recap::Part& p : r.parts) {
        using P = Recap::Part;
        const int now = p.kind == P::STAND ? 0 : p.kind == P::NOTICE || p.kind == P::LINK || p.kind == P::SIGHT ? 1 : p.kind == P::THREAT || p.kind == P::WISH ? 2 : p.kind == P::MOVE ? 3 : p.kind == P::USE ? 4 : 5;
        if (now < stage) { std::printf("FAIL order: [%s] %s\n   in %s\n", p.heading.c_str(), p.text.c_str(), r.start.fen().c_str()); ++failures; }
        stage = now;
        // Nothing is answered that wasn't seen first.
        // (What you're up or down is said in the first sentence.)
        if (p.kind == P::USE && p.name.rfind("Up ", 0) && p.name.rfind("Down ", 0) && p.name.rfind("What ", 0) && p.name.rfind("Why ", 0)) CHECK(std::any_of(r.parts.begin(), r.parts.end(), [&](const P& q) { return (q.kind == P::LINK || q.kind == P::NOTICE || q.kind == P::SIGHT) && q.name.rfind(p.name, 0) == 0; }));
        // The board only has what is there: no move, and nothing to do about it.
        if (p.kind == P::LINK) {
            CHECK(p.text.empty());
            // In the list of who has what it has another name, and that has no owner.
            const bool words = !p.has.empty() && !has(p.has, "'s ") && !has(p.has, "Your") && !has(p.has, "(") && p.has.size() < 40 && (p.detail.empty() || (p.detail.back() != '.' && p.detail.size() < 130)) && !has(p.detail, "**") && std::count(p.detail.begin(), p.detail.end(), '(') == std::count(p.detail.begin(), p.detail.end(), ')');
            if (!words) { std::printf("FAIL has: %s: %s\n   in %s\n", p.has.c_str(), p.detail.c_str(), r.start.fen().c_str()); ++failures; }
        }
        // A short row is short, and what is important has a reason: the best line does something about it.
        if (p.kind == P::SIGHT) { CHECK(!has(p.text, "**") && p.name.size() + p.text.size() < 120); CHECK(!p.leads && p.squares); }
        if (p.kind == P::NOTICE && !p.leads && p.name.find("last move") == std::string::npos) { if (has(p.text, "**") || has(p.text, "look for") || has(p.text, "always ")) { std::printf("FAIL board: %s: %s\n", p.name.c_str(), p.text.c_str()); ++failures; } }
    }
    CHECK(!r.title.empty()); CHECK(!has(r.title, "**"));
    for (const Recap::Part& p : r.parts) {
        const std::string& t = p.text;
        // A row has a name, and only a row.
        const bool row = p.kind == Recap::Part::LINK || p.kind == Recap::Part::NOTICE || p.kind == Recap::Part::SIGHT || p.kind == Recap::Part::USE;
        CHECK(row == !p.name.empty() || p.kind == Recap::Part::PLAN); CHECK(!has(p.name, "**"));
        if (row && t.empty()) continue;  // only seen: what the move does about it comes later
        const char end = t.empty() ? ' ' : t.back();
        std::size_t stars = 0;
        for (std::size_t at = 0; (at = t.find("**", at)) != std::string::npos; at += 2) ++stars;
        const bool good = !p.heading.empty() && (end == '.' || end == '!' || end == '?') && stars % 2 == 0 && !has(t, "  ") && !has(t, "..  ") && !has(t, ". .") && !has(t, " ,") && !has(t, "which .") && !has(t, ", ,") && t[0] != ' ';
        if (!good) { std::printf("FAIL words: [%s] %s\n   in %s\n", p.heading.c_str(), t.c_str(), r.start.fen().c_str()); ++failures; }
        const std::string we = r.start.side_to_move() == WHITE ? "White" : "Black";
        if (has(t, (we + " would").c_str()) || has(t, (we + " has ").c_str()) || has(t, (we + " answers").c_str())) { std::printf("FAIL who: %s\n", t.c_str()); ++failures; }
        for (Move m : p.moves) CHECK(!m.is_null());
    }
}

int main() {
    init_attack_tables();

    // ---- Who has more ----
    {
        const auto say = [](const char* fen, Color us) { return material_text(position(fen), us).text; };
        SAME(say("4k3/8/8/8/8/8/8/4K3 w - - 0 1", WHITE), "Material is even");
        // A rook up for two pawns, though the bishops and knights aren't the same.
        const char* rook = "r2r4/1bq1bkpQ/p3p3/1p1nP3/3N4/2P1B1N1/PP4PP/4R1K1 b - - 0 19";
        SAME(say(rook, BLACK), "You're up a rook for two pawns"); SAME(say(rook, WHITE), "You're down a rook, with two pawns for it");
        CHECK(material_text(position(rook), BLACK).value == 3); CHECK(material_text(position(rook), WHITE).value == -3);
        SAME(say("4k3/ppp5/8/8/8/8/PPP5/4K2R w - - 0 1", WHITE), "You're up a rook");
        SAME(say("4k1n1/ppp5/8/8/8/8/PPP5/4K2R w - - 0 1", WHITE), "You're up the exchange (a rook for a knight)");
        SAME(say("4k1n1/pppp4/8/8/8/8/PPP5/4K2R w - - 0 1", WHITE), "You're up the exchange (a rook for a knight), but down a pawn");
        SAME(say("4k1n1/pppp4/8/8/8/8/PPP5/4K2R b - - 0 1", BLACK), "You're down the exchange (a rook for a knight), but up a pawn");
        SAME(say("4k1n1/ppp5/8/8/8/8/PPPP4/4K2R b - - 0 1", BLACK), "You're down the exchange (a rook for a knight), and also a pawn");
        SAME(say("4kbn1/ppp5/8/8/8/8/PPPP4/4K2R w - - 0 1", WHITE), "You have a rook and a pawn for a knight and a bishop, which is about even");
        SAME(say("4k1n1/ppp5/8/8/8/8/PPP5/4KB2 w - - 0 1", WHITE), "Material is even");  // a bishop for a knight
        SAME(say("4k3/ppp5/8/8/8/8/PPP5/4KBN1 b - - 0 1", BLACK), "You're down a knight and a bishop");
        SAME(say("4k3/pppp4/8/8/8/8/PP6/4KB2 w - - 0 1", WHITE), "You're up a bishop for two pawns");
        SAME(say("3qk3/ppp5/8/8/8/8/PPP5/R3K2R w - - 0 1", WHITE), "You're up two rooks for a queen");
    }

    // ---- Small words ----
    SAME(to_you("Black's king isn't safe, and Black has to hurry", BLACK), "Your king isn't safe, and you have to hurry");
    SAME(to_you("White's knight looks at Black's king", BLACK), "White's knight looks at your king");
    CHECK(state_of({0, 3}) == 5 && state_of({0, -3}) == -5 && state_of({10, 0}) == 0 && state_of({-80, 0}) == -2 && state_of({160, 0}) == 3 && state_of({400, 0}) == 4);
    SAME(state_text(3), "winning"); SAME(state_text(-3), "losing");

    // The parts don't depend on each other, so they run side by side.
    std::vector<std::thread> jobs;

    // ---- What lies behind the next move ----
    jobs.emplace_back([] {
        const Board b = position("r3kb1r/1p1q2p1/p2p1p1p/3np3/8/4QP2/PPPNN1PP/R4RK1 w kq - 0 16");
        Recap r = recap(b, 4);
        CHECK(!r.quiet); CHECK(!r.threat.is_null());
        // The line as it was when this was made.
        std::string error;
        std::vector<Move> line;
        Board at = b;
        for (const char* m : {"Qb3", "Qb5", "Qxb5+", "axb5", "c4", "Ne3", "Rfc1"}) { line.push_back(parse_san(at, m, error)); at.make_move(line.back()); }
        if (r.line[0] != line[0]) return;  // (then it's another recap)
        r.line = line;
        CHECK(!part(tell_recap(r, nullptr, nullptr), Recap::Part::PLAN));  // without it: only the threat
        Vision v;
        v.first = 4, v.calm = played(b, {line.begin(), line.begin() + 4});
        Dream d;
        d.kind = Dream::PIECE, d.piece = KNIGHT, d.from = D2, d.to = E4, d.before = -40, d.after = 30, d.gain = 0.09, d.reached = true, d.steps = 1;
        d.moves = {parse_san(v.calm, "Ne4", error)};
        v.mine = {d};
        Recap told = tell_recap(r, nullptr, nullptr, nullptr, &v);
        check_words(told);
        const std::string plan = text(told, Recap::Part::PLAN);
        CHECK(plan.rfind("Once that's settled, after **17... axb5**, bring your knight on d2 to e4.", 0) == 0);
        // One that isn't worth much is told only if there's nothing else, one that isn't reached never.
        v.mine[0].gain = 0.045; CHECK(part(tell_recap(r, nullptr, nullptr, nullptr, &v), Recap::Part::PLAN));
        // The best line does something else with that knight: then it's no plan.
        r.line.resize(4);
        r.line.push_back(parse_san(v.calm, "Nb3", error));
        CHECK(!part(tell_recap(r, nullptr, nullptr, nullptr, &v), Recap::Part::PLAN));
        r.line = line;
        // Why this way: in the part about the move, and not twice.
        Way w;
        w.job = Way::THREAT, w.best = line[0], w.other = parse_san(b, "Qf2", error), w.text = "**16. Qf2** deals with it as well, but it takes nothing.";
        v.way = w;
        told = tell_recap(r, nullptr, nullptr, nullptr, &v);
        check_words(told);
        const auto row = std::find_if(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.name == "Why this way"; });
        CHECK(row != told.parts.end() && row->kind == Recap::Part::USE && row->heading == part(told, Recap::Part::MOVE)->heading);
        // What on the board points to the best move: one row of each name, and only for that move.
        const auto clue = [&](Clue::How how, Square at, const char* says) { Clue c; c.how = how, c.at = at, c.about = at, c.best = line[0], c.text = says; return c; };
        const auto clues = [&](const Recap& t) { return std::count_if(t.parts.begin(), t.parts.end(), [](const Recap::Part& p) { return p.name == "What holds it together" || p.name == "What makes it possible"; }); };
        v.clues = {clue(Clue::COVERS, C2, "Your pawn on c2 keeps Black's knight out of d3."), clue(Clue::GUARDS, B2, "Your pawn on b2 protects the queen on b3."), clue(Clue::BLOCKS, E5, "Black's own pawn on e5 is in the way of the queen on e7.")};
        told = tell_recap(r, nullptr, nullptr, nullptr, &v);
        check_words(told);
        CHECK(clues(told) == 2); CHECK(has(text(told, Recap::Part::USE), "Your pawn on c2 keeps")); CHECK(!has(text(told, Recap::Part::USE), "Your pawn on b2 protects"));
        // When there's little room: it goes after the rows that are only there.
        const auto rows = [](const Recap& t) { return std::count_if(t.parts.begin(), t.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::NOTICE || p.kind == Recap::Part::LINK; }); };
        for (Recap less = told;;) {
            const auto had = clues(less), seen = rows(less);
            if (!shorten(less)) break;
            if (had == 1 && clues(less) == 0) CHECK(seen <= 1 || std::any_of(less.parts.begin(), less.parts.end(), [](const Recap::Part& p) { return p.answers; }));
        }
        for (Clue& c : v.clues) c.best = w.other;
        CHECK(clues(tell_recap(r, nullptr, nullptr, nullptr, &v)) == 0);
        v.clues.clear();
        // It never settles down: no plan.
        v.first = -1;
        {
            const Recap never = tell_recap(r, nullptr, nullptr, nullptr, &v);
            check_words(never);
            CHECK(part(never, Recap::Part::PLAN) && part(never, Recap::Part::PLAN)->none); CHECK(text(never, Recap::Part::PLAN).rfind("It's too early for a longer plan: ", 0) == 0);
        }
        // However short it gets, the longer plan is still there after the rest is gone.
        v.first = 4;
        told = tell_recap(r, nullptr, nullptr, nullptr, &v);
        while (part(told, Recap::Part::ALTERNATIVE) || part(told, Recap::Part::LESSON) || part(told, Recap::Part::NEXT)) { CHECK(part(told, Recap::Part::PLAN)); if (!shorten(told)) break; }
    });

    // ---- No plan that is sure enough: then why not, counted in the engine's own games ----
    jobs.emplace_back([] {
        const Board b = position("r4rk1/pp3ppp/8/8/8/8/PP3PPP/R4RK1 w - - 0 20");
        const auto line_of = [&](const char* names) {
            std::vector<Move> line;
            std::string error, san;
            Board at = b;
            for (std::istringstream in(names); in >> san;) { line.push_back(parse_san(at, san, error)); CHECK(!line.back().is_null()); at.make_move(line.back()); }
            return line;
        };
        const auto file = line_of("Rad1 h6 g3 g6 h3 Kg7"), other = line_of("h3 h6 a3 a6 g3 g6");
        Recap r;
        r.title = "Play 20. h3", r.start = b, r.line = other, r.quiet = true;
        r.parts = {{Recap::Part::STAND, "What's on the board", "Material is even.", 0, {}}, {Recap::Part::MOVE, Recap::BEST, "**20. h3** is a quiet move.", 0, {other[0]}}};
        GamePlan plan;
        plan.start = b, plan.side = WHITE, plan.line = other;
        Vision v;
        v.first = 0, v.calm = b;
        const auto why = [&](const std::vector<Move>& line, int going, int all) {
            r.line = line, r.parts[1].moves = {line[0]};
            plan.line = line, plan.played.clear();
            for (int i = 0; i < all; ++i) plan.played.push_back(i < going ? file : other);
            const Recap told = tell_recap(r, nullptr, &plan, nullptr, &v);
            check_words(told);
            std::string says;
            for (const Recap::Part& p : told.parts) if (p.kind == Recap::Part::PLAN && !p.strength) { CHECK(p.none && says.empty() && p.name.empty()); says = p.text; }
            return says;
        };
        SAME(why(other, 0, 8), "There's no single plan here: the engine's 8 test games have nothing in common.");
        SAME(why(other, 4, 8), "There's no single plan here: in the engine's 8 test games you'd take the open d-file in 4, and the others have nothing in common.");
        SAME(why(other, 6, 8), "There's no clear plan here: in 6 of the engine's 8 test games you'd take the open d-file, but the best line does something else.");
        SAME(why(file, 6, 8), "There's no clear plan here, but one idea comes up in 6 of the engine's 8 test games: take the open d-file, with **20. Rad1**. There are no pawns on it, so a rook there reaches into Black's position.");
        // Both sets are counted if they start here. And nobody says so before anyone has looked.
        plan.played.resize(6), v.whole = read_games(b, std::vector<std::vector<Move>>(6, other));
        { const Recap told = tell_recap(r, nullptr, &plan, nullptr, &v); CHECK(has(text(told, Recap::Part::PLAN), "test games you'd take the open d-file in 6") || !part(told, Recap::Part::PLAN)->none); }
        const Recap early = tell_recap(r, nullptr, &plan);
        CHECK(!part(early, Recap::Part::PLAN) || !part(early, Recap::Part::PLAN)->none);
    });
    // The line never calms down: three short games say nothing about a longer plan.
    jobs.emplace_back([] {
        const Board b = position("r3r1k1/pp2bppp/3p2n1/3P2Nb/5Pn1/2NB4/PP4q1/R5KR w - - 0 23");
        std::vector<Move> line;
        std::string error, san;
        Board at = b;
        for (std::istringstream in("Kxg2 Nxf4+ Kg3 Bxg5 Rxh5 Nxh5+ Kxg4 Nf6+"); in >> san;) { line.push_back(parse_san(at, san, error)); CHECK(!line.back().is_null()); at.make_move(line.back()); }
        Recap r;
        r.title = "Play 23. Kxg2", r.start = b, r.line = line;
        r.parts = {{Recap::Part::STAND, "What's on the board", "You're down a queen.", 0, {}}, {Recap::Part::MOVE, Recap::BEST, "**23. Kxg2** is the only legal move.", 0, {line[0]}}};
        GamePlan plan;
        plan.start = b, plan.side = WHITE, plan.line = line, plan.played.assign(3, line);
        Vision v;
        v.whole.emplace();
        const auto says = [&] { const Recap told = tell_recap(r, nullptr, &plan, nullptr, &v); check_words(told); return text(told, Recap::Part::PLAN); };
        CHECK(has(says(), "It's too early for a longer plan: of the next ") && has(says(), " take something or give check.") && !has(says(), "test games"));
    });

    // ---- No plan of your own: what the other side is after, and what comes anyway ----
    jobs.emplace_back([] {
        const auto line_of = [](const Board& b, const char* names) {
            std::vector<Move> line;
            std::string error, san;
            Board at = b;
            for (std::istringstream in(names); in >> san;) { line.push_back(parse_san(at, san, error)); CHECK(!line.back().is_null()); at.make_move(line.back()); }
            return line;
        };
        const auto told_for = [&](const Board& b, const std::vector<Move>& line, const Recap::Part& theirs) {
            Recap r;
            r.title = "Play", r.start = b, r.line = line, r.quiet = true;
            r.parts = {{Recap::Part::STAND, "What's on the board", "Material is even.", 0, {}}, theirs, {Recap::Part::MOVE, Recap::BEST, "**It** is a quiet move.", 0, {line[0]}}};
            GamePlan plan;
            plan.start = b, plan.side = b.side_to_move(), plan.line = line;
            plan.played.assign(8, line);
            Vision v;
            v.first = 0, v.calm = b, v.whole = read_games(b, std::vector<std::vector<Move>>(6, line));
            return tell_recap(r, nullptr, &plan, nullptr, &v);
        };
        const Board b = position("r1b1k2r/ppppqp1p/2n1pb1B/8/3P4/2PB1N2/PP3PPP/R2QK2R b KQkq - 3 11");
        const std::vector<Move> line = line_of(b, "d5 O-O Bd7 a4 O-O-O Re1 Na5 Ne5 Bxe5 dxe5 Nc4 Bxc4 dxc4 Qh5");
        const std::string wants = "In the long run White wants to press on the half-open e-file (**14. Re1**): there's no pawn of its own in the way, so its rook looks at your pawn on e6.";
        // It goes with what they want right now ...
        const Recap calm = told_for(b, line, {Recap::Part::WISH, "What White wants", "Nothing you have to stop right now.", 0, {}});
        check_words(calm);
        CHECK(has(text(calm, Recap::Part::WISH), ("Nothing you have to stop right now. " + wants).c_str()));
        // ... but a check is something else: then it stands by itself, right behind that.
        const Recap check = told_for(b, line, {Recap::Part::THREAT, "First things first", "You're in check.", 0, {}});
        SAME(text(check, Recap::Part::THREAT), "You're in check."); SAME(text(check, Recap::Part::WISH), wants);
        for (std::size_t i = 1; i < check.parts.size(); ++i) if (check.parts[i].kind == Recap::Part::WISH) CHECK(check.parts[i - 1].kind == Recap::Part::THREAT && check.parts[i].heading == "What White wants");
    });

    // ---- What looks like a plan, and is only how the moves happen to go ----
    jobs.emplace_back([] {
        const auto line_of = [](const Board& b, const char* names) {
            std::vector<Move> line;
            std::string error, san;
            Board at = b;
            for (std::istringstream in(names); in >> san;) { line.push_back(parse_san(at, san, error)); CHECK(!line.back().is_null()); at.make_move(line.back()); }
            return line;
        };
        const auto plan_of = [&](const Board& b, const std::vector<Move>& line, const std::vector<Move>& games, int cp) {
            Recap r;
            r.title = "Play", r.start = b, r.line = line, r.quiet = true, r.score.cp = cp;
            r.parts = {{Recap::Part::STAND, "What's on the board", "Material is even.", 0, {}}, {Recap::Part::MOVE, Recap::BEST, "**It** is a quiet move.", 0, {line[0]}}};
            GamePlan plan;
            plan.start = b, plan.side = b.side_to_move(), plan.line = line;
            plan.played.assign(8, games);
            plan.themes = find_themes(b, b.side_to_move(), plan.played);
            Vision v;
            v.first = 0, v.calm = b, v.whole = read_games(b, std::vector<std::vector<Move>>(6, games));
            std::string says;
            for (const Recap::Part& p : tell_recap(r, nullptr, &plan, nullptr, &v).parts) if (p.kind == Recap::Part::PLAN && !p.strength) says += "<" + p.name + "> " + p.text + "\n";
            return says;
        };
        // The rook goes to the open file at once: a plan. Some moves later: one idea among others.
        const Board even = position("r4rk1/pp3ppp/8/8/8/8/PP3PPP/R4RK1 w - - 0 20");
        const std::string now = plan_of(even, line_of(even, "Rad1 h6 g3 g6 h3 Kg7"), line_of(even, "Rad1 h6 g3 g6 h3 Kg7"), 10),
                          later = plan_of(even, line_of(even, "h3 h6 Rad1 g6 g3 Kg7"), line_of(even, "h3 h6 Rad1 g6 g3 Kg7"), 10);
        CHECK(has(now, "ake the open d-file") || has(now, "on the open d-file")); CHECK(!has(now, "No plan stands out"));
        CHECK(!has(later, "open d-file") || has(later, "isn't the only one") || has(later, "no clear plan"));
        // heartysoup against Zprinc1104, move 23: 25. Rc1 only gets the rook out of an attack.
        const Board trap = position("4r1k1/p3rppp/2p5/3b4/1P6/P1B1PNP1/5K1P/3RR3 w - - 0 23");
        const std::vector<Move> best = line_of(trap, "Ne5 h6 Nd3 Bb3 Rc1 Bd5 Bd4 f6 Nc5 Bf7 Kg2"), other = line_of(trap, "h3 a6 Rd4 g6 Rf4 f5");
        const std::string all = plan_of(trap, best, best, 650), few = plan_of(trap, best, other, 650);
        CHECK(!has(all, "c-file")); CHECK(!has(few, "c-file"));
        CHECK(has(all, "Bring your knight to c5. **23. Ne5** is the first step, then **24. Nd3** and **27. Nc5** follow."));
        CHECK(has(few, "Look for trades. You're a knight up")); CHECK(has(few, "<What the best line does> Your knight goes to c5, with **24. Nd3** and **27. Nc5**."));
        // (And if Rc1 is the best move: the rook had an open file already, so that's no plan.)
        const std::vector<Move> file = line_of(trap, "Rc1 a6 Bd4 f6 h3 Rd8 Nh4 Re6 Rc5 g6");
        const std::string rook = plan_of(trap, file, file, 346);
        CHECK(!has(rook, "c-file")); CHECK(has(rook, "Look for trades. You're a knight up"));
        // Move 17: the king comes first, and trades are what it's for.
        const Board open = position("r1b2rk1/p4ppp/2p5/8/1P6/P1B3P1/4P2P/R2K2NR w - - 0 17");
        const std::vector<Move> walk = line_of(open, "Ke1 Re8 Kf2 Be6 Nf3 Bd5 Rac1 h6 e3");
        const std::string king = plan_of(open, walk, walk, 377);
        CHECK(king.rfind("<> Get your king to safety first.", 0) == 0); CHECK(has(king, "<Why that comes first>")); CHECK(has(king, "Then look for trades: the fewer pieces Black has left, the more your extra knight counts."));
        if (failures) std::printf("%s\n%s\n%s\n%s\n%s\n", now.c_str(), later.c_str(), all.c_str(), few.c_str(), king.c_str());
    });

    // ---- The pieces come out: and then? Two aims, counted in the engine's own games ----
    jobs.emplace_back([] {
        const Board b = position("r1bqk2r/pp3ppp/2n1pn2/3p4/1b1P4/2NB1N2/PPPB1PPP/R2QK2R b KQkq - 3 8");
        const auto line_of = [&](const char* names) {
            std::vector<Move> line;
            std::string error, san;
            Board at = b;
            for (std::istringstream in(names); in >> san;) { line.push_back(parse_san(at, san, error)); CHECK(!line.back().is_null()); at.make_move(line.back()); }
            return line;
        };
        const auto push = line_of("O-O O-O e5 dxe5 Nxe5 Nxe5 Bd6 Nf3 h6 h3"), file = line_of("O-O O-O Bd7 a3 Be7 Re1 Rc8 Bf4 Qb6 Qd2 Rc7 h3 Rfc8 Ne2"), other = line_of("O-O O-O h6 a3 Be7 h3 a6 Re1 b5 Ne2");
        const auto games = [&](int a, int c, int d) {
            std::vector<std::vector<Move>> all(std::size_t(a), push);
            all.insert(all.end(), std::size_t(c), file), all.insert(all.end(), std::size_t(d), other);
            return all;
        };
        const auto two = two_themes(b, BLACK, games(5, 3, 1));
        CHECK(two && two->first.kind == Theme::BREAK && two->second.kind == Theme::FILE && two->games == 9 && two->together == 8);
        CHECK(!two_themes(b, BLACK, games(3, 2, 4)));  // most games do something else
        CHECK(!two_themes(b, BLACK, games(8, 1, 0)));  // the second one is hardly there
        CHECK(!two_themes(b, BLACK, games(5, 3, 0)));  // too few games
        for (const Counted& c : count_themes(b, BLACK, games(5, 3, 1))) CHECK(int(c.in.size()) == 9 && c.count == int(std::count(c.in.begin(), c.in.end(), true)));

        // In the text: behind the plan to bring them out, and only there.
        Recap r;
        r.title = "Play 8... O-O", r.start = b, r.line = push, r.quiet = true;
        r.parts = {{Recap::Part::STAND, "What's on the board", "Material is even.", 0, {}}, {Recap::Part::MOVE, Recap::BEST, "**8... O-O** castles.", 0, {push[0]}}};
        GamePlan plan;
        plan.start = b, plan.side = BLACK, plan.line = push, plan.played = games(5, 3, 1);
        plan.ideas = find_ideas(b, push);
        for (std::size_t i = 0; i < plan.ideas.size(); ++i) if (plan.ideas[i].kind == IdeaKind::DEVELOP || plan.ideas[i].kind == IdeaKind::CASTLE) plan.purpose = int(i);
        Vision v;
        v.first = 0, v.calm = b;
        const Recap told = tell_recap(r, nullptr, &plan, nullptr, &v);
        check_words(told);
        const auto next = std::find_if(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.name == "After that"; });
        const auto goal = std::find_if(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::PLAN && !p.strength; });
        CHECK(goal != told.parts.end() && next != told.parts.end() && goal < next);
        if (goal == told.parts.end() || next == told.parts.end()) return;
        SAME(goal->text, "Castle. **8... O-O** does that.");
        SAME(next->text, "There are two aims to choose from. Push a pawn to e5 (**9... e5**): the pawn on d4 takes space in the center from you. Or put pressure on the half-open c-file: there's no pawn of your own in the way, so a rook there looks at the pawn on c2. One of them comes up in 8 of the engine's 9 test games.");
        // Nobody knows before the games are there.
        const Recap early = tell_recap(r, nullptr, &plan);
        CHECK(std::none_of(early.parts.begin(), early.parts.end(), [](const Recap::Part& p) { return p.name == "After that"; }));
        // It's the last thing to go of that plan, but for what to do first.
        CHECK(plan_rank(*next) < plan_rank(*goal));
    });

    // ---- One plan for several pieces (teamwork.h) ----
    jobs.emplace_back([] {
        const Board b = position("rnq2rk1/pp1bb1pp/2pp4/5p2/2PPP1n1/1PN3PN/P3P1BP/R1BQ1RK1 w - - 1 13");
        const auto line_of = [&](const std::vector<const char*>& names) {
            std::vector<Move> line;
            std::string error;
            Board at = b;
            for (const char* m : names) { line.push_back(parse_san(at, m, error)); CHECK(!line.back().is_null()); at.make_move(line.back()); }
            return line;
        };
        const std::vector<Move> line = line_of({"exf5", "Rxf5", "Nf4", "Rf7", "e4", "Nf6", "h3", "g5", "Nd3"});
        const std::vector<Move> stays = line_of({"exf5", "Rxf5", "Nf4", "Rf7", "Bb2", "Na6", "Qd2", "Qc7"});
        Recap r;
        r.title = "Play 13. exf5", r.start = b, r.line = line, r.quiet = true, r.score.cp = 180;
        r.parts = {{Recap::Part::STAND, "What's on the board", "You're up a pawn, and you're winning.", 0, {}}, {Recap::Part::MOVE, Recap::BEST, "**13. exf5** trades pawns.", 0, {line[0]}}};
        GamePlan plan;
        plan.start = b, plan.side = WHITE, plan.played = std::vector<std::vector<Move>>(4, line);
        Vision v;
        v.first = 0, v.calm = b;
        const auto rows = [](const Recap& told) { std::vector<Recap::Part> all; for (const Recap::Part& p : told.parts) if (p.kind == Recap::Part::PLAN && !p.strength && !p.none) all.push_back(p); return all; };
        // Nobody has looked at the answers: then it isn't told.
        CHECK(rows(tell_recap(r, nullptr, &plan, nullptr, &v)).empty());
        // It works against every good answer.
        v.answers = {line};
        Recap told = tell_recap(r, nullptr, &plan, nullptr, &v);
        check_words(told);
        std::vector<Recap::Part> all = rows(told);
        CHECK(all.size() == 2);
        if (all.size() == 2) {
            SAME(all[0].text, "Drive the knight on g4 away. It's the only piece Black has that is aimed at your king.");
            SAME(all[1].name, "Working together"); CHECK(has(all[1].text, "**14. Nf4** makes room for the pawn on h2")); CHECK(all[1].moves.size() == 3);
        }
        CHECK(told.planAims.size() == 1);
        // Not against every one, but against the best one: that is said.
        v.answers = {line, stays}, v.answersThen = {line};
        told = tell_recap(r, nullptr, &plan, nullptr, &v);
        check_words(told);
        all = rows(told);
        CHECK(all.size() == 2 && has(all[0].text, "That's the plan if Black answers **13... Rxf5**."));
        v.answersThen = {stays}; CHECK(rows(tell_recap(r, nullptr, &plan, nullptr, &v)).empty());
        // Who isn't playing yet: next to a plan it has a name. Alone it doesn't say what to
        // do about it, so it's no plan.
        Sleepers s;
        s.side = BLACK, s.woken = {{A8, E8}, {B8, D7}}, s.moves = 3, s.gain = 150, s.points = 0.1;
        v.theirsAsleep = s;
        all = rows(tell_recap(r, nullptr, &plan, nullptr, &v));
        CHECK(all.empty());
        v.answers = {line};
        all = rows(tell_recap(r, nullptr, &plan, nullptr, &v));
        CHECK(all.size() == 3 && all[2].name == "Why now");
        // A trade that is good or bad is no plan by itself.
        v = {};
        v.first = 0, v.calm = b;
        Dream d;
        d.kind = Dream::TRADE, d.piece = BISHOP, d.from = G2, d.to = G4, d.before = 180, d.after = 60, d.gain = -0.12, d.special = -0.12, d.steps = 1, d.reached = true;
        v.mine = {d};
        CHECK(is_sure(d)); CHECK(rows(tell_recap(r, nullptr, &plan, nullptr, &v)).empty());
        v.answers = {line};
        all = rows(tell_recap(r, nullptr, &plan, nullptr, &v));
        CHECK(all.size() == 2);
        // Trades from the start have their own rows (swaps.h), with the reason, and not
        // if the line does the opposite. And what they draw on is marked.
        std::vector<Swap> pairs = swaps_of(b);
        CHECK(!pairs.empty());
        const auto trades = [](const Recap& t) { std::vector<Recap::Part> found; for (const Recap::Part& p : t.parts) if (p.kind == Recap::Part::PLAN && p.strength && !p.leads) found.push_back(p); return found; };
        int seen = 0;
        for (Swap s : pairs) for (const double gain : {0.1, -0.1}) {
            s.gain = gain, s.now = r.score, s.then.cp = r.score.cp + int(900 * gain);
            v.swaps = {s};
            told = tell_recap(r, nullptr, &plan, nullptr, &v);
            check_words(told);
            const auto found = trades(told);
            CHECK(found.size() <= 1);
            if (found.empty()) continue;
            ++seen;
            CHECK(found[0].name == swap_words(b, s).name); CHECK(found[0].heading == Recap::STRENGTHS && found[0].good);
        }
        CHECK(seen);
    });

    // ---- A rook and two pawns for two knights: the one that said "Black has more material" ----
    jobs.emplace_back([] {
        const Board b = position("1r3nk1/1bq3b1/1p3n1p/1Pp3p1/8/4B1PP/PPQ2PB1/3RR1K1 w - - 0 26");
        for (const bool turned : {false, true}) {
            const Board at = turned ? position("3rr1k1/ppq2pb1/4b1pp/8/1pP3P1/1P3N1P/1BQ3B1/1R3NK1 w - - 0 26") : b;
            const Recap told = tell_recap(recap(at, 1), nullptr, nullptr);
            check_words(told);
            int rows = 0;
            for (const Recap::Part& p : told.parts) if (p.material && !p.has.empty()) {
                ++rows;
                CHECK(p.good); SAME(p.has, turned ? "Two knights" : "A rook and two pawns"); SAME(p.detail, turned ? "for a rook and two pawns" : "for two knights");
            }
            CHECK(rows == 1);
        }
    });

    // ---- A pawn that matters more than others (key_pieces.h) ----
    jobs.emplace_back([] {
        const Board b = position("r3r1k1/pp3pbp/1q1ppnpB/2p5/2P1P3/1PP1Q2P/P2N1PP1/R3R1K1 b - - 1 15");
        const Recap r = recap(b, 1);
        Vision v;
        KeyPiece k;
        k.kind = KeyPiece::KEY_PAWN, k.why = KeyPiece::KEEPS_OUT, k.square = H3, k.piece = F6, k.about = G4, k.worth = 320, k.alone = 60;
        KeyPiece second = k;
        second.square = C4, second.piece = F6, second.about = D5;
        v.keys = {k, second};
        Recap told = tell_recap(r, nullptr, nullptr, nullptr, &v);
        check_words(told);
        const auto tested = [](const Recap& t) { return std::count_if(t.parts.begin(), t.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::NOTICE && p.tested; }); };
        CHECK(tested(told) == 1);  // (one at most)
        for (const Recap::Part& p : told.parts) if (p.tested && p.kind == Recap::Part::NOTICE) { CHECK(p.heading == Recap::BOARD && !p.good && has(p.name, "White's key pawn on ")); CHECK(has(p.text, "your knight on f6")); }
        // It stays longer than what is only seen, but not for ever.
        while (tested(told)) {
            const auto seen = std::count_if(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::NOTICE && !p.tested; });
            const auto before = tested(told);
            if (!shorten(told)) break;
            if (tested(told) < before) CHECK(seen == 0);
        }
        CHECK(!tested(told));
        // Nothing without the finder.
        v.keys.clear(); CHECK(!tested(tell_recap(r, nullptr, nullptr, nullptr, &v)));
    });

    // ---- A rook up, with a threat to stop: the one that was told wrong before ----
    jobs.emplace_back([] {
        const Board b = position("r2r4/1bq1bkpQ/p3p3/1p1nP3/3N4/2P1B1N1/PP4PP/4R1K1 b - - 0 19");
        const Recap r = recap(b, 4);
        check_words(r);
        SAME(r.title, "Stop the threat first: 19... Nxe3");
        CHECK(text(r, Recap::Part::STAND).rfind("You're up a rook for two pawns, and you're ", 0) == 0 && has(text(r, Recap::Part::STAND), "winning"));
        CHECK(has(text(r, Recap::Part::THREAT), "White would play **20. Rf1+**, a check right down the f-file."));
        CHECK(has(text(r, Recap::Part::MOVE), "trades the knight for the bishop on e3")); CHECK(has(text(r, Recap::Part::MOVE), "From there the knight covers f1. So if White still plays **20. Rf1+**")); CHECK(has(text(r, Recap::Part::MOVE), "**20... Nxf1**, which wins the rook on f1"));
        CHECK(!r.quiet);
        // Told again with why, and shorter: what's needed stays.
        Recap told = tell_recap(r, nullptr, nullptr);
        check_words(told);
        // What follows from having more, and that the move does it.
        CHECK(!has(text(told, Recap::Part::LESSON), "trade pieces"));  // (the row says it already)
        const Recap::Part* row = part(told, Recap::Part::USE);
        CHECK(row && row->good); { const Recap::Part* rook = part(told, Recap::Part::LINK); CHECK(rook && rook->good && !rook->has.empty()); } CHECK(has(text(told, Recap::Part::STAND), "You're up a rook for two pawns"));
        if (row) { SAME(row->name, "Up a rook for two pawns"); CHECK(row->leads); }
        CHECK(has(text(told, Recap::Part::USE), "**19... Nxe3** trades pieces, and that's what you want: the fewer White has left, the harder it is to fight back."));
        // A clue never pushes that row out.
        Vision v;
        Clue c;
        c.how = Clue::COVERS, c.at = c.about = B7, c.best = r.line[0], c.text = "Your bishop on b7 keeps White's rook out of e4.";
        v.clues = {c};
        Recap both = tell_recap(r, nullptr, nullptr, nullptr, &v);
        const auto has_row = [](const Recap& t, const char* name) { return std::any_of(t.parts.begin(), t.parts.end(), [&](const Recap::Part& p) { return p.name == name; }); };
        CHECK(has_row(both, "Up a rook for two pawns") && has_row(both, "What holds it together"));
        do CHECK(has_row(both, "Up a rook for two pawns") || !has_row(both, "What holds it together")); while (shorten(both));
        // Nor does something that is only there, and that nothing is said about later.
        Recap more = told;
        Recap::Part idle{Recap::Part::NOTICE, Recap::BOARD, "it would do much more on d2.", square_bb(E3), {}};
        idle.name = "Misplaced bishop on e3";
        more.parts.insert(std::find_if(more.parts.begin(), more.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::THREAT; }), idle);
        do CHECK(has_row(more, "Up a rook for two pawns") || !has_row(more, "Misplaced bishop on e3") || std::count_if(more.parts.begin(), more.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::NOTICE; }) < 2); while (shorten(more));
        // A pattern of the whole board and what the move does about it: both or none.
        Recap pair = told;
        Recap::Part fact{Recap::Part::NOTICE, Recap::BOARD, "the pawns stand head to head.", 0, {}};
        fact.name = "The center is locked", fact.needsUse = true;
        Recap::Part does = fact;
        does.kind = Recap::Part::USE, does.heading = Recap::BEST, does.text = "it goes forward.";
        pair.parts.insert(std::find_if(pair.parts.begin(), pair.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::MOVE; }) + 1, does);
        pair.parts.insert(std::find_if(pair.parts.begin(), pair.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::THREAT; }), fact);
        do CHECK(std::count_if(pair.parts.begin(), pair.parts.end(), [](const Recap::Part& p) { return p.name == "The center is locked"; }) != 1); while (shorten(pair));
        int steps = 0;
        while (shorten(told) && steps < 20) ++steps, check_words(told);
        CHECK(steps < 20); CHECK(part(told, Recap::Part::STAND) && part(told, Recap::Part::THREAT) && part(told, Recap::Part::MOVE)); CHECK(told.parts.size() == 3);
    });

    // ---- A bishop for two pawns is a sacrifice, not "it takes the pawn" ----
    jobs.emplace_back([] {
        const Recap r = recap(position("1r2r1k1/3bbpp1/1qn2n1p/1pp5/3p4/1B1P1NN1/PP1B1PPP/R1Q1R1K1 w - - 2 19"), 1);
        check_words(r);
        if (has(r.title, "19. Bxh6")) {
            const std::string t = text(r, Recap::Part::MOVE);
            SAME(r.title, "Sacrifice the bishop: 19. Bxh6");
            CHECK(has(t, "a bishop for two pawns")); CHECK(has(t, "after **19... gxh6 20. Qxh6** the pawns on h6 and g7 are gone from in front of it, and only the one on f7 is left"));
            CHECK(!has(t, "wins a rook")); CHECK(has(t, "So Black does better to leave it alone"));
        }
    });
    // ... and what it buys is read off the board, without an engine.
    jobs.emplace_back([] {
        const Board b = position("1r2r1k1/3bbpp1/1qn2n1p/1pp5/3p4/1B1P1NN1/PP1B1PPP/R1Q1R1K1 w - - 2 19");
        const auto line = [](Board at, std::initializer_list<const char*> sans) {
            std::vector<Move> all;
            std::string error;
            for (const char* san : sans) all.push_back(parse_san(at, san, error)), at.make_move(all.back());
            return all;
        };
        const std::vector<Move> king = line(b, {"Bxh6", "gxh6", "Qxh6"});
        CHECK(gives_up(b, king[0])); CHECK(takers(played(b, {king[0]}), king[0].to()).size() == 1);
        const Sacrifice s = sacrifice_of(b, king, {150, 0});
        CHECK(s.why == Sacrifice::KING); SAME(s.price, "a bishop for two pawns");
        // A trade isn't one, and a piece that is won back at once is only lent.
        const Board c = position("r1bq1rk1/2ppbppp/p1n2n2/1p6/Q1B1P3/5N2/PPP2PPP/RNB2RK1 w - b6 0 9");
        const std::vector<Move> lent = line(c, {"Bxb5", "axb5", "Qxa8"});
        const Sacrifice l = sacrifice_of(c, lent, {164, 0});
        CHECK(l.why == Sacrifice::BACK); SAME(l.price, "a bishop for a pawn"); CHECK(has(l.reason, "**9... axb5 10. Qxa8**"));
        CHECK(!gives_up(position("4k3/8/2n5/8/3N4/8/3P4/4K3 w - - 0 1"), line(position("4k3/8/2n5/8/3N4/8/3P4/4K3 w - - 0 1"), {"Nxc6"})[0]));
    });

    // ---- A knight that can be taken, and why that loses ----
    // (heartysoup against Zprinc1104, move 23, with the line that the board showed.)
    jobs.emplace_back([] {
        const Board b = position("4r1k1/p3rppp/2p5/3b4/1P6/P1B1PNP1/5K1P/3RR3 w - - 0 23");
        PlanLine seen;
        seen.score.cp = 650;
        Board at = b;
        std::string error;
        for (const char* san : {"Ne5", "h6", "Nd3", "Bb3", "Rc1", "Bd5", "Bd4", "f6", "Nc5", "Bf7", "Kg2"}) seen.moves.push_back(parse_san(at, san, error)), at.make_move(seen.moves.back());
        const Recap r = recap(b, 1, {seen});
        check_words(r);
        const std::string move = text(r, Recap::Part::MOVE);
        // What it wins, and the next question: what if the other rook takes back?
        CHECK(has(move, "**23... Rxe5 24. Bxe5** you have won a rook for a knight"));
        CHECK(has(move, "**24... Rxe5** doesn't help: **25. e4** attacks the bishop on d5, and it can't move: it shuts the d-file, and without it **Rd8+** leads to mate on the back rank."));
        // So it's left alone. What is the move for, then?
        CHECK(has(move, "So Black does better to leave it alone.")); CHECK(has(move, "the knight goes on to c5 (**24. Nd3** and **27. Nc5**). There no pawn of Black's can ever chase it away."));
        CHECK(!has(move, "adds up"));
    });

    // ---- A threat that isn't stopped, but answered with a bigger one ----
    jobs.emplace_back([] {
        const Board b = position("r2q1rk1/pp2bppp/4p3/1Q4B1/1PP3n1/P2B4/2K2PPP/6NR w - - 5 22");
        const Recap r = recap(b, 1, shows(b, {"Bxe7"}, -220));
        check_words(r);
        SAME(r.title, "Hit back with 22. Bxe7");
        CHECK(has(text(r, Recap::Part::THREAT), "Black would play **22... Nxf2**")); CHECK(has(text(r, Recap::Part::THREAT), "Nothing protects the pawn on f2."));
        CHECK(has(text(r, Recap::Part::MOVE), "That doesn't stop **22... Nxf2**, it's simply faster: if Black goes ahead, you have **23. Bxd8**, which wins the queen on d8 for the bishop."));
        // Down the exchange, and still a trade: that is said, not hidden.
        const Recap told = tell_recap(r, nullptr, nullptr);
        check_words(told);
        CHECK(has(text(told, Recap::Part::USE), "normally you'd avoid trades, but here **22. Bxe7** is still the best move.")); CHECK(part(told, Recap::Part::USE) && !part(told, Recap::Part::USE)->good);
    });

    // ---- Tactics, mates, and nothing to choose ----
    jobs.emplace_back([] {
        Recap r = recap(position("8/2q1k1pp/8/8/8/2N5/PP3PPP/6K1 w - - 0 1"));
        check_words(r);
        CHECK(r.title.rfind("1. Nd5+ wins ", 0) == 0); CHECK(has(text(r, Recap::Part::MOVE), "forks the king and the queen")); CHECK(has(text(r, Recap::Part::STAND), "You're down a queen"));
        r = recap(position("6k1/5ppp/8/8/8/8/5PPP/R5K1 w - - 0 1"));
        check_words(r);
        SAME(r.title, "1. Ra8# is checkmate"); CHECK(has(text(r, Recap::Part::STAND), "forced checkmate")); CHECK(!part(r, Recap::Part::THREAT));
        r = recap(position("7k/8/8/8/8/8/r7/1r4K1 w - - 0 1"));  // no move left
        CHECK(r.over); CHECK(r.parts.empty()); CHECK(has(r.title, "nothing to plan")); CHECK(!shorten(r)); CHECK(tell_recap(r, nullptr, nullptr).over);
        r = recap(position("k7/8/8/8/8/1p6/8/K6r w - - 0 1"));
        check_words(r); CHECK(has(r.title, "is the only legal move"));
        r = recap(position("4k3/8/8/8/8/4r3/3P4/4K3 w - - 0 1"));
        check_words(r); CHECK(has(text(r, Recap::Part::THREAT), "The rook on e3 gives check. You can take it or move the king to "));
    });

    // ---- With a mate on the board, nothing else is "good, too" ----
    jobs.emplace_back([] {
        const Recap r = recap(position("r3r1k1/1b3p1p/p1n3p1/3p1bq1/4R2b/1BPK1P2/PP3P2/RN1Q4 b - - 11 24"), 1);
        check_words(r);
        CHECK(has(r.title, "Mate in ")); CHECK(!has(text(r, Recap::Part::NOTICE), "is good, too"));
        for (const Recap::Part& p : r.parts) if (p.kind == Recap::Part::NOTICE && has(p.name, "on f2")) CHECK(!has(p.text, "is good, too"));
    });

    // ---- Only told as won if it's won against their second-best answer, too ----
    jobs.emplace_back([] {
        // (This needs the longer looks of the app.)
        const Recap r = recap(position("r2q2rk/p1p2p2/2p5/3np2b/3NQb2/5P2/PPP1K3/RN1R4 w - - 1 21"), 1);
        check_words(r);
        CHECK(!has(text(r, Recap::Part::MOVE), "wins the queen"));
        CHECK(!has(text(r, Recap::Part::MOVE), "attacks the bishop on h5 and pins the bishop on h5"));
    });

    // ---- What they would like, and what the best move does about it ----
    jobs.emplace_back([] {
        const Recap r = recap(position("5rk1/5ppp/1bB5/pP6/P7/6PP/1R3P1K/2r5 w - - 2 29"), 1);
        check_words(r);
        if (r.line[0].to() == square_from_string("a2") && has(text(r, Recap::Part::WISH), "**29... Ra1**")) CHECK(has(text(r, Recap::Part::MOVE), "**29. Ra2** covers a1. And it spoils **29... Ra1**: now you'd have **30. Rxa1**, which wins the rook on a1."));
        // A rook that goes to b2 doesn't make room for the other one to go there.
        const Recap other = recap(position("2r3k1/3b1pp1/p2p3p/4p3/PrPpP3/3PqP1P/2Q3P1/R2R3K b - - 0 25"), 1);
        for (const Recap::Part& p : other.parts) CHECK(!has(p.text, "Rb2**, which makes room for the rook to go to b2"));
    });

    // ---- General advice about trades isn't told: only trades that were tried (swaps.h) ----
    for (const auto& [fen, todo] : std::vector<std::array<std::string, 2>>{
             {"r7/p1k3B1/1n5p/2p3p1/B1P5/8/P3R1PP/6K1 w - - 1 31", "trade rooks if you can: then Black has only a knight left to fight back with."},
             {"5rk1/3n1p1p/1b2p1p1/R3P3/2B3P1/1P2P3/5K1P/8 w - - 4 28", "keep the rooks on: without yours you have only a bishop left to make trouble with."}})
        jobs.emplace_back([fen = fen, todo = todo] {
            const Recap told = tell_recap(recap(position(fen), 1), nullptr, nullptr);
            for (const Recap::Part& p : told.parts) CHECK(!has(p.text, todo.c_str()));
        });

    // ---- Taking back: the material is counted after it ----
    jobs.emplace_back([] {
        Board b;
        std::string error;
        for (const char* m : {"e4", "e5", "Nf3", "Nc6", "Bb5", "a6", "Bxc6"}) b.make_move(parse_san(b, m, error));
        const Recap r = recap(b);
        check_words(r);
        CHECK(has(r.title, "Take back: 4... ")); CHECK(has(text(r, Recap::Part::STAND), "White has just taken the knight on c6, so you take back. After that material is even"));
    });

    // ---- The longer plan, and why the score is what it is ----
    jobs.emplace_back([] {
        const Board b = position("r1bq1rk1/pp2bppp/2n1pn2/3p4/2PP4/2N2N2/PP2BPPP/R1BQ1RK1 w - - 0 9");
        Recap r = recap(b);
        r.quiet = true;
        GamePlan plan;
        plan.start = b; plan.side = WHITE; plan.line = r.line; plan.score = r.score;
        Theme theme{};
        theme.kind = Theme::SQUARE; theme.side = WHITE; theme.sure = 0.95; theme.title = "Use the weak square e5"; theme.because = "No black pawn can guard e5 any more."; theme.target = square_bb(square_from_string("e5"));
        theme.roles.push_back({square_from_string("f3"), "Knight f3", "goes to e5", {r.line[0]}, 1, 1});
        plan.themes = {theme};
        BalanceStory why;
        for (const Imbalance::Kind kind : {Imbalance::BISHOP_PAIR, Imbalance::KING}) {
            BalanceStory::Reason reason;
            reason.what = {kind, kind == Imbalance::KING ? BLACK : WHITE, 20, kind == Imbalance::KING ? "White's unsafe king" : "White's two bishops", kind == Imbalance::KING ? "no pawn covers it on the g-file" : "Black has none", 0, 0, false};
            why.reasons.push_back(reason);
        }
        const Recap told = tell_recap(r, &why, &plan);
        check_words(told);
        SAME(told.title, r.title);
        // A piece that goes somewhere else in the line isn't told about, and without any there's no plan.
        plan.themes[0].roles[0].moves = {Move(r.line[0].from(), Square(r.line[0].to() ^ 7))};
        { const Recap other = tell_recap(r, &why, &plan); CHECK(part(other, Recap::Part::PLAN) && part(other, Recap::Part::PLAN)->heading == Recap::STRENGTHS); }
        {
            const auto first = std::find_if(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::LINK; });
            CHECK(told.parts.end() - first > 2);
            SAME(first[0].name, "Your two bishops (Black has none)"); CHECK(first[0].good); CHECK(!part(told, Recap::Part::USE));
            // What to do with them comes later, and only if there's no better plan.
            CHECK(!has(text(told, Recap::Part::PLAN), "two bishops love"));
            const Recap without = tell_recap(r, &why, nullptr);
            const Recap::Part* todo = part(without, Recap::Part::PLAN);
            CHECK(todo && todo->leads); if (todo) { SAME(todo->name, "Your two bishops"); SAME(todo->text, "open the position up: the pawns on c4 and d5 can take each other, and each trade gives your bishops longer diagonals."); SAME(todo->heading, Recap::STRENGTHS); CHECK(todo->strength); }
        }
        r.quiet = false;
        CHECK(!part(tell_recap(r, nullptr, &plan), Recap::Part::PLAN));

        // What the best move has to do with it: proven, seen, or nothing at all.
        const std::string name = move_text(b, r.line[0]), before = text(r, Recap::Part::MOVE);
        const auto linked = [&](Imbalance::Kind kind, Color good, const std::string& use, const std::string& because) {
            BalanceStory one;
            BalanceStory::Reason reason;
            reason.what = {kind, good, 20, kind == Imbalance::BISHOP_PAIR ? (good == WHITE ? "White's two bishops" : "Black's two bishops") : "Black's unsafe king", "", 0, 0, false};
            reason.use = use; reason.because = because; reason.when = use.empty() ? -1 : 0; reason.moves = {r.line[0]};
            one.reasons = {reason};
            const Recap after = tell_recap(r, &one, nullptr);
            const std::string move = text(after, Recap::Part::MOVE);
            return text(after, Recap::Part::USE) + text(after, Recap::Part::PLAN) + "|" + move.substr(std::min(before.size(), move.size()));
        };
        if (!part(r, Recap::Part::THREAT) && before.size() < 200) {
            const std::string open = "open the position up: the pawns on c4 and d5 can take each other, and each trade gives your bishops longer diagonals.", bold = "**" + name + "**";
            SAME(linked(Imbalance::BISHOP_PAIR, WHITE, name + " opens lines for the bishops", ""), bold + " opens lines for the bishops.|");
            SAME(linked(Imbalance::BISHOP_PAIR, WHITE, "then " + name + " opens lines for the bishops", ""), std::string("then ")  + bold + " opens lines for the bishops.|");
            SAME(linked(Imbalance::BISHOP_PAIR, BLACK, name + " trades one of them off", ""), bold + " trades one of them off.|");
            SAME(linked(Imbalance::BISHOP_PAIR, WHITE, "", "with a knight instead of the bishop, " + name + " wouldn't be good"), open + "| And it only works because of your two bishops: with a knight instead of the bishop, it wouldn't be good.");
            SAME(linked(Imbalance::KING, WHITE, "", "without the queens, " + name + " wouldn't be good"), "| It only works with the queens on the board, though: without them, it wouldn't be good.");
            SAME(linked(Imbalance::PAWNS, BLACK, "", ""), "|");
        } else { std::printf("FAIL: the example has changed: %s\n", before.c_str()); ++failures; }
    });

    // ---- The longer plan: what, why, and what it changes ----
    jobs.emplace_back([] {
        const auto why = [](const char* fen, IdeaKind kind, std::vector<const char*> line, std::size_t which, const char* title = "") {
            GamePlan plan;
            plan.start = position(fen), plan.side = plan.start.side_to_move(), plan.purpose = 0;
            Board b = plan.start;
            std::string error;
            for (const char* san : line) { const Move m = parse_san(b, san, error); CHECK(!m.is_null()); plan.line.push_back(m); b.make_move(m); }
            Idea idea;
            idea.kind = kind; idea.moves = {plan.line[which]};
            plan.ideas = {idea};
            PlanStory story;
            story.about = PlanStory::IDEA; story.title = title;
            return why_plan(plan, story, plan.line);
        };
        // A pawn break: each way to take is another story, and so is leaving it.
        const PlanWhy lever = why("r2q1rk1/pbpp1pp1/1p2pn1p/8/2PPP3/P1PQ1PN1/6PP/R1B2RK1 b - - 2 12", IdeaKind::PAWN_BREAK, {"Ba6", "Re1", "d5", "exd5", "exd5"}, 2);
        SAME(lever.goal, "Push your pawn to d5, against White's pawn on c4.");
        SAME(lever.why, "The pawn on c4 is doubled, and no other pawn can protect it, so White's pieces have to. Right now only the queen on d3 protects it.");
        SAME(lever.gain, "White has to decide. If White takes with the c-pawn, the way is open for **14... Bxd3**, which wins the queen on d3. If White takes with the e-pawn, you take back with the e-pawn, and that pawn attacks c4 again. If the pawn stays, you take on c4 and win a pawn.");
        CHECK(lever.wins.size() == 2);
        // It can go past, too. That's told if it loses the pawn, or if the best line does it.
        {
            const Board b = position("r1bqkb1r/ppp2ppp/2n1pn2/3p4/3PP3/2N2N2/PPP2PPP/R1BQKB1R w KQkq - 0 5");
            const auto past = goes_past(pass_from(b), D5);
            CHECK(!past);  // it is blocked
            const auto free = goes_past(b, E4);
            CHECK(free && free->past == Move(E4, E5) && !free->loses);
            const auto loses = goes_past(position("4k3/8/2n5/3p4/4P3/8/8/4K3 w - - 0 1"), E4);
            CHECK(loses && loses->loses);
            CHECK(!goes_past(b, F3) && !goes_past(b, D5));  // no pawn, and not theirs
        }
        // The same if the line doesn't get to it: the best move still comes first.
        {
            GamePlan plan;
            plan.start = position("r2q1rk1/pbpp1pp1/1p2pn1p/8/2PPP3/P1PQ1PN1/6PP/R1B2RK1 b - - 2 12"), plan.side = BLACK, plan.purpose = 0;
            std::string error;
            plan.line = {parse_san(plan.start, "Ba6", error)};
            Idea idea;
            idea.kind = IdeaKind::PAWN_BREAK; idea.moves = {parse_san(plan.start, "d5", error)};
            plan.ideas = {idea};
            PlanStory story;
            story.about = PlanStory::IDEA;
            const PlanWhy w = why_plan(plan, story, plan.line);
            CHECK(has(w.gain, "**14... Bxd3**, which wins the queen on d3"));
        }
        // Nothing is won if the pawn is taken back.
        const PlanWhy trade = why("rnbqkbnr/pp3ppp/2p1p3/3p4/3PP3/2N5/PPP2PPP/R1BQKBNR b KQkq - 0 4", IdeaKind::PAWN_BREAK, {"c5"}, 0);
        CHECK(!has(trade.gain, "wins")); CHECK(has(trade.gain, "White"));
        // Castling: which pawns the king gets in front of it.
        const PlanWhy castle = why("r1bqk2r/pppp1ppp/2n2n2/2b1p3/2B1P3/2N2N2/PPPP1PPP/R1BQK2R w KQkq - 6 5", IdeaKind::CASTLE, {"O-O"}, 0);
        SAME(castle.goal, "Castle."); SAME(castle.how, "**5. O-O** does that."); CHECK(has(castle.gain, "On g1 the king stands behind the pawns on f2, g2 and h2, and with the same move your rook gets to f1."));
        // Development: who is at home, what is in the way, and what each move does.
        const PlanWhy out = why("r1bqkbnr/ppp2ppp/2n1p3/8/2BPP3/5N2/PP3PPP/RNBQK2R b KQkq - 2 5", IdeaKind::DEVELOP, {"Nf6", "Nc3", "Bb4", "Bd3", "Ba5", "O-O", "Bb6", "Be3", "O-O"}, 0);
        SAME(out.goal, "Get your pieces out, and castle.");
        SAME(out.why, "Your bishops on c8 and f8 and knight on g8 aren't developed yet. Your king is still in the middle. Before it can castle, the bishop on f8 and the knight on g8 have to move. White has two knights and bishops out already, you only one.");
        SAME(out.how, "First **5... Nf6**, then **6... Bb4** and **9... O-O**.");
        SAME(out.gain, "On f6 the knight attacks the pawn on e4. On b4 the bishop pins the knight on c3 to the king, and the way is clear for castling. On g8 the king stands behind the pawns on f7, g7 and h7, and with the same move your rook gets to f8. Then only the bishop on c8 isn't developed yet.");
        // Theirs comes first in the line: ours is told all the same.
        SAME(why("r1bqk2r/pppp1ppp/2n2n2/2b1p3/2B1P3/2N2N2/PPPP1PPP/R1BQK2R w KQkq - 6 5", IdeaKind::DEVELOP, {"d3", "O-O", "Bg5", "d6", "O-O"}, 0).how, "Soon **6. Bg5**, then **7. O-O**.");
        // Nothing is in the way, but a square it has to cross is covered.
        CHECK(has(why("r1bqk2r/ppp2ppp/2n2n2/2bp4/5B2/3P2PN/PPP1P1BP/RN1QK2R w KQkq - 1 7", IdeaKind::DEVELOP, {"Nc3"}, 0).why, "It can't castle on the kingside yet: the bishop on c5 covers g1."));
        // The king walks in the line: then "castle" would be wrong. And a move that comes late is still named.
        const PlanWhy walks = why("rn1qk2r/pbp1npp1/1p1pp2p/4P3/3P3B/P1P2N2/2P2PPP/R2QKB1R b KQkq - 0 9", IdeaKind::DEVELOP, {"dxe5", "Nxe5", "Qd5", "Bxe7", "Qe4+", "Qe2", "Kxe7", "Qxe4", "Bxe4", "Bd3", "Bd5", "O-O", "Nd7"}, 0);
        SAME(walks.goal, "Get your last piece into the game."); SAME(walks.how, "**15... Nd7** is the move for it."); CHECK(!has(walks.why, "castle") && !has(walks.gain, "castl"));
        // An attack on the king: what's wrong with it, who is there, and what each move adds.
        const PlanWhy attack = why("4rk1r/pp1Q2p1/2p2nqp/8/1b1P4/8/PB4PP/RN3RK1 b - - 3 22", IdeaKind::ATTACK_KING, {"Re2", "Qc8+", "Kf7", "Qxb7+", "Kg8"}, 0);
        SAME(attack.goal, "Go for White's king on g1.");
        SAME(attack.why, "No pawn of its own is left on the f-file to hide behind. Your queen on g6 already aims at the squares around it, and only the rook on f1 defends.");
        SAME(attack.gain, "**22... Re2** aims the rook at f2 and g2, next to the king. That makes two pieces around the king, against one defender. Then the threat is **23... Qxg2#**, and that's checkmate.");
        CHECK(attack.threatMate == 1);
        const PlanWhy check = why("r2qk2r/pppn1ppb/4p2p/3pP3/3PP1P1/2B5/PPP3BP/R2QK2R b KQkq - 0 12", IdeaKind::ATTACK_KING, {"Qh4+", "Kd2", "dxe4"}, 0);
        SAME(check.gain, "**12... Qh4+** gives check, and after **13. Kd2** the king can't castle any more.");
        // With pawns: which one is hit, and which file opens.
        const PlanWhy storm = why("rn3rk1/3q3p/3p2p1/pp6/3pP2P/6Q1/PP2B1P1/RN2K2R w KQ - 0 23", IdeaKind::PAWN_STORM, {"h5", "Nc6"}, 0);
        CHECK(has(storm.gain, "**23. h5** attacks the pawn on g6 in front of the king (if Black takes it, the h-file is open for your rook)."));
        // Whoever trades queens isn't attacking.
        CHECK(why("r1bqkb1r/pp1p2pp/5n2/1BpQ4/4P3/8/PPP2PPP/RNB1K2R w KQkq - 2 9", IdeaKind::ATTACK_KING, {"Qg5", "a6", "Be2", "d5", "e5", "Ng8", "Qxd8+", "Kxd8"}, 0).goal.empty());
        // Trades: which move offers it, what goes off, and what is left then.
        const PlanWhy trades = why("2r3k1/3b1pp1/p2p3p/4p3/PrPpP3/3PqP1P/2Q3P1/R2R3K b - - 0 25", IdeaKind::TRADE_PIECES, {"Rcb8", "Re1", "Rb2", "Qxb2", "Rxb2", "Rxe3", "dxe3", "Re1"}, 0);
        SAME(trades.how, "Soon **26... Rb2**, then **28... dxe3**.");
        SAME(trades.gain, "That takes the queens and a pair of rooks off the board. Then you have a rook, a bishop and seven pawns left, and White has a rook and seven pawns.");
        // The king in the middle: what can open, or else who waits for it.
        const PlanWhy middle = why("r1bqk2r/ppp2ppp/2np1n2/2b1p3/2BPP3/2P2N2/PP3PPP/RNBQK2R w KQkq - 0 6", IdeaKind::CASTLE, {"O-O"}, 0);
        CHECK(has(middle.why, "The pawns on d4 and e5 can take each other, so lines can open there at any moment."));
        // A file: the way in, and who covers it. A rook on the file itself is what yours is up against.
        const PlanWhy covered = why("2k3rr/pp6/4p3/3pPpr1/8/5R1P/PP3KP1/3R4 w - - 0 27", IdeaKind::OPEN_FILE, {"Rc3+"}, 0, "Take the open c-file");
        CHECK(has(covered.gain, "The way in is c7, but the king on c8 covers it."));
        const PlanWhy against = why("3r2k1/pp3ppp/8/8/8/8/PP3PPP/R5K1 w - - 0 20", IdeaKind::OPEN_FILE, {"Rd1"}, 0, "Take the open d-file");
        CHECK(has(against.gain, "only the rook on d8 covers it: once that one is traded, the file is yours."));
        // Queens go off before the rook gets there: it's about the pawn that stands there then.
        const PlanWhy moved = why("r3k2r/1pp2p2/p1q2n2/3p2pp/Q2P4/P1N1P1PP/1P3P2/R3K2R w KQkq - 0 16", IdeaKind::OPEN_FILE, {"Qxc6+", "bxc6", "h4", "Rg8", "Rc1"}, 4, "Put pressure on the half-open c-file");
        CHECK(has(moved.gain, "The rook attacks the pawn on c6 (it's there after **16... bxc6**), and nothing protects it.")); CHECK(!has(moved.gain, "queen"));
        // A rook on a file: is it open, and who has it?
        const PlanWhy file = why("r4rk1/ppp2ppp/8/8/8/8/PPP2PPP/R4RK1 w - - 0 15", IdeaKind::OPEN_FILE, {"Rad1"}, 0, "Take the open d-file");
        SAME(file.goal, "Take the open d-file."); CHECK(has(file.why, "no pawns on it") && has(file.why, "Black has no rook on it yet")); CHECK(!file.gain.empty());
        // The king stays at home as long as their queen is there. (It was mated in this one.)
        for (const char* fen : {"3k4/8/2p1p2p/p3b3/8/6PP/2q2P2/6K1 w - - 0 30", "3k4/8/2p1p2p/p3b3/8/6PP/5P2/6K1 w - - 0 30"}) {
            GamePlan plan;
            plan.start = position(fen), plan.side = WHITE;
            std::string error;
            plan.line = {parse_san(plan.start, "Kg2", error)};
            Theme walk{};
            walk.kind = Theme::KING_WALK; walk.side = WHITE; walk.title = "Bring the king into the game";
            plan.themes = {walk};
            PlanStory story;
            story.about = PlanStory::TARGET; story.title = walk.title;
            CHECK(why_plan(plan, story, plan.line).goal.empty() == has(fen, "2q2P2"));
        }
        // The four that used to say the same for every position: now with squares and pieces.
        const auto theme = [](const char* fen, Theme::Kind kind, std::vector<const char*> line, const char* title) {
            GamePlan plan;
            plan.start = position(fen), plan.side = plan.start.side_to_move();
            Board b = plan.start;
            std::string error;
            for (const char* san : line) { const Move m = parse_san(b, san, error); CHECK(!m.is_null()); plan.line.push_back(m); b.make_move(m); }
            for (const Theme& t : find_themes(plan.start, plan.side, {plan.line})) if (t.kind == kind) plan.themes = {t};
            CHECK(!plan.themes.empty());
            PlanStory story;
            story.about = PlanStory::TARGET; story.title = title;
            return plan.themes.empty() ? PlanWhy{} : why_plan(plan, story, plan.line);
        };
        const PlanWhy walk = theme("3r4/ppk3pp/8/4R3/3p4/5B1P/PP3PP1/6K1 w - - 1 24", Theme::KING_WALK, {"Re7+", "Rd7", "Rxd7+", "Kxd7", "Bxb7", "Kd6", "Kf1", "Ke5", "Ke2", "g5", "Kd3"}, "Bring the king into the game");
        SAME(walk.goal, "Bring your king to d3."); SAME(walk.gain, "On d3 it attacks the pawn on d4.");
        CHECK(has(walk.why, "Black has only a rook left besides the pawns."));
        const PlanWhy knight = theme("r1b1r1k1/p2p2pp/1p1q4/3p4/2pP2N1/2P5/PP1Q1PPP/R4RK1 w - - 0 20", Theme::GOOD_KNIGHT, {"Rae1", "Bb7", "Qg5", "Bc6", "Ne5", "Qe7", "Qd2"}, "Play the knight against the bad bishop");
        SAME(knight.goal, "Bring your knight to e5, where that bishop can't touch it.");
        CHECK(has(knight.why, "Black's bishop on c8 stands behind its own pawns on c4, d5 and d7") && has(knight.gain, "On a dark square like e5 the bishop can never attack it"));
        const PlanWhy color = theme("1k1r3r/p1p3pp/1p6/2n2Q2/P7/3p1N1P/1q3PP1/R4RK1 w - - 0 24", Theme::COLOR, {"Ne5", "Rdf8", "Nc6+", "Kb7", "Qd5"}, "Play on the light squares");
        SAME(color.goal, "Bring your knight to c6."); SAME(color.gain, "On c6 no pawn can ever chase it away. There it attacks the pawn on a7.");
        const PlanWhy queens = why("r1bq1rk1/ppp2pb1/6pp/3n4/2B1P2P/4BN2/PPP1QPP1/2K3RR b - - 0 14", IdeaKind::TRADE_QUEENS, {"Nxe3", "Qxe3", "Qf6", "c3", "Qb6", "Re1", "Qxe3+", "Rxe3"}, 6, "Trade queens");
        SAME(queens.why, "It's about what the trade leaves behind: Black's two bishops (White has only one).");
        // Whatever the kind, there's a goal, and something changes.
        for (const PlanWhy& w : {lever, trade, castle, file}) { CHECK(!w.goal.empty() && !w.why.empty() && !w.gain.empty() && !w.how.empty()); CHECK(w.gain.back() == '.' && w.why.back() == '.'); }
    });

    // ---- What is said about a king has to be there to see ----
    {
        // Mate: who gives check, and why there's no way out.
        const Recap mate = recap(position("r6k/p1p3p1/bp2Q1B1/4n2p/6n1/2P5/P1PK1PR1/R1B4q b - - 0 21"));
        check_words(mate);
        CHECK(has(text(mate, Recap::Part::MOVE), "The knight on f3 gives check. White's own pieces and pawns stand in the king's way on c1, c2 and c3, and your pieces cover all the other squares."));
        const Recap later = recap(position("3q3r/2p1k3/r1np4/p2Bp3/P3P1n1/2PP1RB1/3Q2P1/R5K1 w - - 1 23"));
        check_words(later);
        CHECK(later.score.mateIn == 3);
        // Then the mate is the plan, and there's no other: with the whole way, as it's short.
        const Recap ends = tell_recap(later, nullptr, nullptr);
        const std::string way = text(ends, Recap::Part::PLAN);
        CHECK(way.rfind("Checkmate Black's king on ", 0) == 0); CHECK(has(way, "it's mate in 3"));
        CHECK(std::any_of(ends.parts.begin(), ends.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::PLAN && has(p.text, "The whole way: **23. "); }));
        CHECK(!has(text(later, Recap::Part::MOVE), "It ends like this"));
        // What it costs to put it off: a queen for a pawn is given up, a rook for a rook isn't.
        Recap slow;
        std::string error;
        Board at = slow.start = position("1r2r1k1/Q4pp1/3Rb2p/8/1P3P2/P3P3/5q2/3R3K b - - 1 29");
        for (const char* m : {"Bg4", "Qxf7+", "Kxf7", "Rd7+", "Re7", "Rxe7+", "Kxe7", "Rg1", "Bf3+", "Rg2", "Qxg2#"}) { slow.line.push_back(parse_san(at, m, error)); at.make_move(slow.line.back()); }
        slow.score.mateIn = 6, slow.title = "Play 29... Bg4";
        slow.parts = {{Recap::Part::MOVE, Recap::BEST, "**29... Bg4** attacks the rook.", 0, {slow.line[0]}}};
        slow = tell_recap(slow, nullptr, nullptr);
        CHECK(std::any_of(slow.parts.begin(), slow.parts.end(), [](const Recap::Part& p) { return p.name == "How" && has(p.text, "White can only put it off by giving up the queen and a rook."); }));
        // In the middle of the trades you're a knight up, but not when they're over.
        const Recap trades = recap(position("6k1/1b2qppp/p7/1P6/2B1pP2/1P1nP3/1Q2K1PP/3N4 w - - 1 28"));
        check_words(trades);
        CHECK(!has(text(trades, Recap::Part::NEXT), "up a knight"));
        // A check: what they can do about it.
        const Recap check = tell_recap(recap(position("7r/pp3pkp/2q1r1p1/3N2Q1/2p4R/7P/PP3PP1/5RK1 w - - 9 24")), nullptr, nullptr);
        check_words(check);
        if (check.line[0].to() == square_from_string("h6")) {
            CHECK(has(text(check, Recap::Part::MOVE), "gives check, and there's only one answer: **24... Kg8**"));
            CHECK(std::any_of(check.parts.begin(), check.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::USE && has(p.text, "breaks in on h6, with check."); }));
        }
    }

    // ---- The signs on the board, as rows: only if the line does something about them ----
    {
        Recap r;
        std::string error;
        r.start = position("r1bqk2r/1pppbppp/p1n2n2/4p3/B3P3/5N2/PPPP1PPP/RNBQ1RK1 w kq - 0 6");
        r.line = {parse_san(r.start, "d4", error)};
        r.title = "Play 6. d4";
        r.parts = {{Recap::Part::MOVE, "The best move now", "**6. d4** attacks the pawn on e5."}};
        GamePlan plan;
        plan.start = r.start; plan.side = WHITE; plan.line = r.line;
        BoardStudy study;
        study.start = r.start;
        const auto label = [&](BoardLabel::Kind kind, const char* square) {
            BoardLabel l{};
            l.kind = kind; l.square = square_from_string(square); l.good = WHITE; l.weight = 90; l.moves = r.line;
            study.labels.push_back(l);
        };
        label(BoardLabel::TARGET, "e5"); label(BoardLabel::PAWN_BREAK, "d2"); label(BoardLabel::TARGET, "b7");
        const Recap told = tell_recap(r, nullptr, &plan, &study);
        check_words(told);
        const Recap::Part* use = part(told, Recap::Part::USE);
        const Recap::Part* seen = part(told, Recap::Part::NOTICE);
        CHECK(use && seen); if (use) { SAME(use->name, "Target pawn on e5"); CHECK(has(use->text, "**6. d4** attacks it")); }
        if (seen) { SAME(seen->name, "Target pawn on e5"); CHECK(seen->good); CHECK(!has(seen->text, "d4")); CHECK(seen->squares & square_bb(square_from_string("e5"))); }
    }

    // ---- Nothing to stop: then what they would like to do is told, and more about a quiet move ----
    jobs.emplace_back([] {
        const Recap r = recap(position("r4rk1/pp1n1pp1/2p5/4p1Nb/3pP2P/3P4/PPP2PB1/R3K2R b KQ - 3 18"), 4);
        check_words(r);
        CHECK(!part(r, Recap::Part::THREAT));
        const std::string wish = text(r, Recap::Part::WISH), move = text(r, Recap::Part::MOVE), next = text(r, Recap::Part::NEXT);
        CHECK(has(wish, "Nothing you have to stop right now. With a free move, White would play **19. ")); CHECK(has(wish, ", which "));
        // Not only "a quiet move", and not the same attack twice.
        CHECK(!has(move, "There's nothing to win right now")); CHECK(move.size() > 40);
        CHECK(!(has(move, "attacks the ") && has(move, "It also puts pressure")));
        // If it's what they play next as well, its purpose isn't told again.
        const std::string wished = wish.substr(wish.find("**"), wish.find("**", wish.find("**") + 2) - wish.find("**") + 2);
        if (has(next, wished.c_str())) CHECK(has(next, "White goes ahead with "));
        else CHECK(has(next, "White's best answer is ") || has(next, "White takes back with "));
    });

    // ---- Why, and not only what ----
    jobs.emplace_back([] {
        // Even material, but it's your move: the queen would be lost otherwise.
        Recap r = recap(position("2kr1bnr/pppb1ppp/4pq2/n2p4/P2P4/1QP1PN2/1P3PPP/RNB1KB1R w KQ - 1 8"), 1);
        check_words(r);
        CHECK(has(text(r, Recap::Part::STAND), "Material is even, but it's your move, and that makes the difference: you're "));
        // Nothing hangs here, so that isn't said.
        r = recap(position("r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3"));
        check_words(r); CHECK(!has(text(r, Recap::Part::STAND), "makes the difference"));
    });
    jobs.emplace_back([] {
        // The queen leaves f6, and with it f5: a move before, it covered that.
        Board b = position("2k3r1/ppp2p2/3b1q2/3P3Q/1P1p1P2/P2P1RP1/4PK2/2R5 b - - 2 27");
        std::string error;
        b.make_move(parse_san(b, "Qe7", error));
        const Recap r = recap(b, 1, shows(b, {"Qf5+"}, 240));
        check_words(r);
        SAME(move_text(b, r.line[0]), "28. Qf5+");
        CHECK(r.left && r.parts[1].name == "Black's last move" && has(r.parts[1].text, "it leaves f5 alone: from f6 the queen covered it."));
        const Recap told = tell_recap(r, nullptr, nullptr);
        check_words(told);
        CHECK(has(text(told, Recap::Part::USE), "**28. Qf5+** goes right there. One move earlier, it would just have been taken."));
    });
    jobs.emplace_back([] {
        // A warning goes on until everybody can see what is wrong.
        const Recap r = recap(position("2kr4/ppp5/2n4q/3p1R2/3Pn3/4PN2/PPPQK1P1/R5N1 w - - 11 22"), 1);
        check_words(r);
        bool shown = false;
        for (const Recap::Part& p : r.parts)
            // (Which move it warns about depends on the engine.)
            if (p.kind == Recap::Part::ALTERNATIVE && has(p.text, "but then comes **23... ") && has(p.text, ", which wins ") && p.moves.size() >= 3) shown = true;
        CHECK(shown);
        // Taking back wins nothing.
        const Recap trade = recap(position("r3r1k1/5pp1/p1p4p/3pP3/PP1P1KbN/2P3P1/3B3P/R7 b - - 3 26"), 1);
        check_words(trade);
        for (const Recap::Part& p : trade.parts) CHECK(!has(p.text, "which wins the bishop on f5"));
    });
    jobs.emplace_back([] {
        // A quiet answer: what it threatens is the reason, not where the pawn comes from.
        const Board b = position("rn1qkb1r/1b1p1ppp/p3pn2/2pP4/1P2P3/2N5/BPP2PPP/R1BQK1NR b KQkq - 0 8");
        std::vector<PlanLine> both = shows(b, {"cxb4"}, -20);
        both.push_back(shows(b, {"exd5"}, -160)[0]);
        const Recap r = recap(b, 1, both);
        check_words(r);
        bool seen = false;
        for (const Recap::Part& p : r.parts)
            if (p.kind == Recap::Part::ALTERNATIVE && has(p.text, "**8... exd5**")) seen = has(p.text, "White has **9. e5**") && (has(p.text, "The threat is **10. exf6**, which wins the knight on f6") || has(p.text, "which wins a knight for a pawn after **9... d4 10. exf6**"));
        CHECK(seen);
    });
    jobs.emplace_back([] {
        // The queen isn't offered: the pawn that seems to protect the knight is pinned.
        const Recap r = recap(position("2kr1br1/p1p4p/1P2pp1p/7q/1P1P4/2PQNN2/5PPP/R4RK1 b - - 0 20"), 1);
        check_words(r);
        // It protects the knight on paper only, and that's told with it.
        SAME(who_protects(r.start, square_from_string("f3")), "only the pawn on g2 protects it, and that one is pinned to the king");
        // What is given up is no threat, unless it says what for.
        const std::string move = text(r, Recap::Part::MOVE);
        CHECK(!has(move, "is next, which gives up") || has(move, "after it"));
        if (r.line[0].to() == square_from_string("f3")) CHECK(has(text(r, Recap::Part::MOVE), "The pawn on g2 can't take back: the rook on g8 pins it to the king.") && !has(text(r, Recap::Part::MOVE), "offers"));
    });
    jobs.emplace_back([] {
        // What is lost comes with the moves that lose it.
        const Recap r = recap(position("rnbq1rk1/pp2bpp1/5n1p/3pp3/2B5/P1NP1N1P/1PP2PP1/R1BQ1RK1 w - - 0 10"), 1);
        check_words(r);
        bool seen = false;
        for (const Recap::Part& p : r.parts)
            if (p.kind == Recap::Part::ALTERNATIVE && has(p.text, "**10. Nxd5**")) seen = has(p.text, "After **11. ") && has(p.text, "you're down a knight");
        CHECK(seen);
    });
    jobs.emplace_back([] {
        // The threat had a point, and the best move takes it away.
        const Recap r = recap(position("2k1rb1r/ppP2p1p/2b4p/8/2B5/5NR1/PPP3KP/RN1n4 w - - 0 19"), 1);
        check_words(r);
        if (r.line[0].to() == square_from_string("d2") && has(text(r, Recap::Part::THREAT), "**20... Nxc4**")) CHECK(has(text(r, Recap::Part::MOVE), "the bishop on c4 is safe now: the knight protects it from d2."));
    });

    jobs.emplace_back([] {
        // What they wanted is a mistake now, and why.
        const Board b = position("5rk1/ppq5/4p1pp/2pnb2r/4N3/P1P2PB1/1P1Q2PP/R4RK1 w - - 4 23");
        const Recap r = recap(b, 1, shows(b, {"Bxe5"}, 80));
        check_words(r);
        SAME(move_text(b, r.line[0]), "23. Bxe5");
        if (has(text(r, Recap::Part::WISH), "**23... Nf4**")) CHECK(has(text(r, Recap::Part::MOVE), "And it spoils **23... Nf4**: now you'd have **24. Bxc7**, which wins the queen on c7."));
        // A warning doesn't end in something that nobody would feel.
        const Recap quiet = recap(position("rnb1kbnr/1p2pppp/p3b2q/3Q4/1B6/4PN2/P1P2PPP/1R2KB1R w Kkq - 1 16"), 1);
        check_words(quiet);
        for (const Recap::Part& p : quiet.parts) if (p.kind == Recap::Part::ALTERNATIVE) CHECK(!has(p.text, "more room") && !has(p.text, "to safety. You"));
    });

    // ---- The engine next to the board looked for longer: then it's about its move ----
    jobs.emplace_back([] {
        // White just put a bishop where it can be taken. The recap's own look liked 18... b4.
        Board b = position("r2r2k1/1bq1bppp/p3p3/1p1nP3/3N4/2PQB1N1/PP4PP/4RRK1 w - - 0 18");
        std::string error;
        b.make_move(parse_san(b, "Bh6", error));
        const Move best = parse_san(b, "Bf8", error), other = parse_san(b, "b4", error);
        const Recap r = recap(b, 1, {{{47, 0}, {best}}, {{28, 0}, {other}}});
        check_words(r);
        CHECK(r.line[0] == best); CHECK(r.line.size() >= 3); CHECK(r.score.cp == 47); SAME(r.title, "Stop the threat first: 18... Bf8");
        CHECK(has(text(r, Recap::Part::THREAT), "White would play **19. Bxg7**"));
        if (!r.traps) for (const Recap::Part& p : r.parts) std::printf("  [%s] %s: %s\n", p.heading.c_str(), p.name.c_str(), p.text.c_str());
        // First what is seen: their last move, and the bishop. It's a trap, and the recap says why.
        CHECK(r.parts.size() > 3 && r.parts[1].name == "White's last move" && has(r.parts[1].text, "**18. Bh6** "));
        CHECK(r.parts.size() > 3 && r.parts[2].name == "White's bishop on h6 can be taken" && (has(r.parts[2].text, "it looks free, as nothing") || has(r.parts[2].text, "it looks easy to win")));
        CHECK(r.traps == square_bb(square_from_string("h6")));
        const auto why = std::find_if(r.parts.begin(), r.parts.end(), [](const Recap::Part& p) { return p.answers; });
        CHECK(why != r.parts.end() && has(why->text, "**18... gxh6** grabs the bishop on h6") && has(why->text, "**19. Rxf7**"));
        // A rook is given up: what for is told, too.
        CHECK(why != r.parts.end() && (has(why->text, "What for? After **19... Kxf7 20. ") || has(why->text, "**19. Rxf7**, which gives up a rook for ") || has(why->text, "but then comes") || has(why->text, "and then comes") || has(why->text, "checkmate")));
        // The question and its answer are the last to go.
        Recap told = tell_recap(r, nullptr, nullptr);
        for (int i = 0; i < 20 && told.parts.size() > 5; ++i) if (!shorten(told)) break;
        check_words(told);
        CHECK(std::any_of(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.answers; }));
        // A move that can't be played is of no use.
        const Recap none = recap(b, 200, {{{47, 0}, {Move(square_from_string("a1"), square_from_string("a2"))}}});
        CHECK(!none.line.empty() && is_legal(b, none.line[0]));
    });

    // ---- A knight that steps out of the bishop's way: the threat is to the queen ----
    jobs.emplace_back([] {
        Board b;
        b.set_fen("r1bqk2r/p3npbp/2n1p1p1/3pP3/Q1pP4/N1P2N2/P2B1PPP/R3KB1R b KQkq - 3 11");
        std::string error;
        const Recap r = recap(b, 600, {{{-2, 0}, {parse_san(b, "Bd7", error)}}});
        const std::string move = text(r, Recap::Part::MOVE);
        CHECK(!has(move, "is next, which offers the knight for the pawn on d4."));
        CHECK(has(move, "**11... Bd7**"));
        if (has(move, "**12... Nxd4** is next"))
            CHECK(has(move, "takes the pawn on d4 and uncovers an attack on the queen on a4 by the bishop on d7"));
        std::printf("uncovered: %s\n", move.c_str());
    });

    // ---- Better, and nothing on the board says why: then what the best line brings ----
    jobs.emplace_back([] {
        Board b = position("r3k2r/1pp2p2/p1q2n2/3p2pp/Q2P4/P1N1P1PP/1P3P2/R3K2R w KQkq - 0 16");
        std::string error;
        const Recap r = recap(b, 1, {{{51, 0}, {parse_san(b, "Qxc6+", error)}}});
        Board after = b;
        BalanceStory why;
        BalanceStory::Coming c;
        for (const char* san : {"Qxc6+", "bxc6"}) { const Move m = parse_san(after, san, error); c.after.push_back(m); after.make_move(m); }
        for (const Imbalance& i : balance_of(after).all) if (i.kind == Imbalance::PAWNS && i.good == WHITE) { c.what = i; break; }
        CHECK(!c.what.detail.empty());
        why.coming = c;
        const auto row = [](const Recap& told) { for (const Recap::Part& p : told.parts) if (p.name == "What you get") return p.text; return std::string(); };
        const Recap told = tell_recap(r, &why, nullptr);
        check_words(told);
        CHECK(has(row(told), "Black's weak pawn on c6") && has(row(told), ", after **16... bxc6**."));
        // It's the only reason there is, so it stays longer than the others.
        Recap less = told;
        Recap::Part extra = *std::find_if(less.parts.begin(), less.parts.end(), [](const Recap::Part& p) { return p.name == "What you get"; });
        extra.name = "Something else";
        less.parts.push_back(extra);
        while (std::any_of(less.parts.begin(), less.parts.end(), [](const Recap::Part& p) { return p.name == "Something else"; })) { CHECK(!row(less).empty()); if (!shorten(less)) break; }
        // Whoever has more anyway needs no other reason.
        Recap rich = r;
        rich.materialValue = 3;
        CHECK(row(tell_recap(rich, &why, nullptr)).empty());
    });

    // ---- A quiet move: what can be pointed at, and not "make sure your pieces stand well" ----
    jobs.emplace_back([] {
        const auto says = [](const char* fen, const char* san) {
            const Board b = position(fen);
            std::string error;
            const Recap r = recap(b, 1, {{{10, 0}, {parse_san(b, san, error)}}});
            check_words(r);
            return text(r, Recap::Part::MOVE);
        };
        CHECK(has(says("rnbqr1k1/pp3ppp/2pb1n2/3p4/3P4/1BN4P/PPP1NPP1/R1BQ1RK1 b - - 0 9", "b5"), "**9... b5** takes a4 away from the bishop on b3 and the knight on c3"));
        CHECK(has(says("4r3/ppp5/7p/5kp1/3b4/2N5/PPP2PPP/R5K1 w - - 0 20", "Rb1"), "**20. Rb1** gets behind the pawn on b2"));
    });

    // ---- Any position: whole sentences, and always something to say ----
    std::mt19937 random(11);
    int told = 0;
    for (int game = 0; game < 60; ++game) {
        Board b;
        const int plies = 4 + int(random() % 60);
        for (int i = 0; i < plies && !over(b); ++i) {
            MoveList legal;
            generate_legal_moves(b, legal);
            b.make_move(*(legal.begin() + random() % legal.size()));
        }
        const Recap r = recap(b, 600);
        const BalanceStory none;
        const Recap whole = tell_recap(r, &none, nullptr);
        if (r.over) continue;
        ++told;
        check_words(whole);
        CHECK(!(part(whole, Recap::Part::THREAT) && part(whole, Recap::Part::WISH)));  // a threat, or no threat
        CHECK(part(whole, Recap::Part::STAND)); CHECK(part(whole, Recap::Part::MOVE)); CHECK(!whole.line.empty());
        // The line can be played.
        Board at = b;
        for (Move m : whole.line) { CHECK(is_legal(at, m)); if (!is_legal(at, m)) break; at.make_move(m); }
    }
    for (std::thread& job : jobs) job.join();
    std::printf("%d positions told\n", told);

    if (failures == 0) { std::printf("all checks passed\n"); return 0; }
    std::printf("%d FAILURES\n", failures.load());
    return 1;
}
