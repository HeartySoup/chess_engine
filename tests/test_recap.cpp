// Tests for the recap of a position (recap.h). Prints "all checks passed", or
// each check that failed.
//
// How often it's right is measured by tools/recap_check, not here.

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <random>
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
static const Recap::Part* part(const Recap& r, Recap::Part::Kind kind) {
    for (const Recap::Part& p : r.parts) if (p.kind == kind) return &p;
    return nullptr;
}
static std::string text(const Recap& r, Recap::Part::Kind kind) { const Recap::Part* p = part(r, kind); return p ? p->text : ""; }

// What every recap has to be: whole sentences, moves between pairs of stars,
// nobody called by the wrong name. And in the order to think in: what is on the
// board, what they want, and only then the move.
static void check_words(const Recap& r) {
    int stage = 0;
    for (const Recap::Part& p : r.parts) {
        using P = Recap::Part;
        const int now = p.kind == P::STAND ? 0 : p.kind == P::NOTICE || p.kind == P::LINK ? 1 : p.kind == P::THREAT || p.kind == P::WISH ? 2 : p.kind == P::MOVE ? 3 : p.kind == P::USE ? 4 : 5;
        if (now < stage) { std::printf("FAIL order: [%s] %s\n   in %s\n", p.heading.c_str(), p.text.c_str(), r.start.fen().c_str()); ++failures; }
        stage = now;
        // Nothing is answered that wasn't seen first.
        // (What you're up or down is said in the first sentence.)
        if (p.kind == P::USE && p.name.rfind("Up ", 0) && p.name.rfind("Down ", 0)) CHECK(std::any_of(r.parts.begin(), r.parts.end(), [&](const P& q) { return (q.kind == P::LINK || q.kind == P::NOTICE) && q.name.rfind(p.name, 0) == 0; }));
        // The board only has what is there: no move, and nothing to do about it.
        if (p.kind == P::LINK) CHECK(p.text.empty());
        if (p.kind == P::NOTICE && !p.leads && p.name.find("last move") == std::string::npos) { if (has(p.text, "**") || has(p.text, "look for") || has(p.text, "always ")) { std::printf("FAIL board: %s: %s\n", p.name.c_str(), p.text.c_str()); ++failures; } }
    }
    CHECK(!r.title.empty()); CHECK(!has(r.title, "**"));
    for (const Recap::Part& p : r.parts) {
        const std::string& t = p.text;
        // A row has a name, and only a row.
        const bool row = p.kind == Recap::Part::LINK || p.kind == Recap::Part::NOTICE || p.kind == Recap::Part::USE;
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
        CHECK(row && row->good); CHECK(!part(told, Recap::Part::LINK)); CHECK(has(text(told, Recap::Part::STAND), "You're up a rook for two pawns"));
        if (row) { SAME(row->name, "Up a rook for two pawns"); CHECK(row->leads); }
        CHECK(has(text(told, Recap::Part::USE), "**19... Nxe3** trades pieces, and that's what you want: the fewer White has left, the harder it is to fight back."));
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

    // ---- A threat that isn't stopped, but answered with a bigger one ----
    jobs.emplace_back([] {
        const Recap r = recap(position("r2q1rk1/pp2bppp/4p3/1Q4B1/1PP3n1/P2B4/2K2PPP/6NR w - - 5 22"), 1);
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

    // ---- Taking back: the material is counted after it ----
    jobs.emplace_back([] {
        Board b;
        std::string error;
        for (const char* m : {"e4", "e5", "Nf3", "Nc6", "Bb5", "a6", "Bxc6"}) b.make_move(parse_san(b, m, error));
        const Recap r = recap(b);
        check_words(r);
        CHECK(has(r.title, "Take back: 4... ")); CHECK(has(text(r, Recap::Part::STAND), "White has just taken something, so you take back. After that material is even"));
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
        { const Recap other = tell_recap(r, &why, &plan); CHECK(part(other, Recap::Part::PLAN) && part(other, Recap::Part::PLAN)->heading == "The plan"); }
        {
            const auto first = std::find_if(told.parts.begin(), told.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::LINK; });
            CHECK(told.parts.end() - first > 2);
            SAME(first[0].name, "Your two bishops (Black has none)"); CHECK(first[0].good); CHECK(!part(told, Recap::Part::USE));
            // What to do with them comes later, and only if there's no better plan.
            CHECK(!has(text(told, Recap::Part::PLAN), "two bishops love"));
            const Recap without = tell_recap(r, &why, nullptr);
            const Recap::Part* todo = part(without, Recap::Part::PLAN);
            CHECK(todo && todo->leads); if (todo) { SAME(todo->name, "Your two bishops"); SAME(todo->text, "open the position up: two bishops love long diagonals."); SAME(todo->heading, "The plan"); }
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
            const std::string open = "open the position up: two bishops love long diagonals.", king = "bring the queen and a rook to the open lines in front of it.", bold = "**" + name + "**";
            SAME(linked(Imbalance::BISHOP_PAIR, WHITE, name + " opens lines for the bishops", ""), bold + " opens lines for the bishops.|");
            SAME(linked(Imbalance::BISHOP_PAIR, WHITE, "then " + name + " opens lines for the bishops", ""), std::string("then ")  + bold + " opens lines for the bishops.|");
            SAME(linked(Imbalance::BISHOP_PAIR, BLACK, name + " trades one of them off", ""), bold + " trades one of them off.|");
            SAME(linked(Imbalance::BISHOP_PAIR, WHITE, "", "with a knight instead of the bishop, " + name + " wouldn't be good"), open + "| And it only works because of your two bishops: with a knight instead of the bishop, it wouldn't be good.");
            SAME(linked(Imbalance::KING, WHITE, "", "without the queens, " + name + " wouldn't be good"), king + "| It only works with the queens on the board, though: without them, it wouldn't be good.");
            SAME(linked(Imbalance::PAWNS, BLACK, "", ""), "protect it, or get rid of it by trading pawns.|");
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
        CHECK(later.score.mateIn == 3); CHECK(has(text(later, Recap::Part::MOVE), "It ends like this: **23... "));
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
        CHECK(use && told.parts[0].kind == Recap::Part::NOTICE); if (use) { SAME(use->name, "Target pawn on e5"); CHECK(has(use->text, "**6. d4** attacks it")); }
        SAME(told.parts[0].name, "Target pawn on e5"); CHECK(told.parts[0].good); CHECK(!has(told.parts[0].text, "d4")); CHECK(told.parts[0].squares & square_bb(square_from_string("e5")));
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
        const Recap r = recap(b, 1);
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
            if (p.kind == Recap::Part::ALTERNATIVE && has(p.text, "**22... Ng3+**")) shown = has(p.text, "but then comes **23... Nxf5**, which wins the rook on f5.") && p.moves.size() == 3;
        CHECK(shown);
        // Taking back wins nothing.
        const Recap trade = recap(position("r3r1k1/5pp1/p1p4p/3pP3/PP1P1KbN/2P3P1/3B3P/R7 b - - 3 26"), 1);
        check_words(trade);
        for (const Recap::Part& p : trade.parts) CHECK(!has(p.text, "which wins the bishop on f5"));
    });
    jobs.emplace_back([] {
        // A quiet answer: what it threatens is the reason, not where the pawn comes from.
        const Recap r = recap(position("rn1qkb1r/1b1p1ppp/p3pn2/2pP4/1P2P3/2N5/BPP2PPP/R1BQK1NR b KQkq - 0 8"), 1);
        check_words(r);
        bool seen = false;
        for (const Recap::Part& p : r.parts)
            if (p.kind == Recap::Part::ALTERNATIVE && has(p.text, "**8... exd5**")) seen = has(p.text, "White has **9. e5**. The threat is **10. exf6**, which wins the knight on f6");
        CHECK(seen);
    });
    jobs.emplace_back([] {
        // The queen isn't offered: the pawn that seems to protect the knight is pinned.
        const Recap r = recap(position("2kr1br1/p1p4p/1P2pp1p/7q/1P1P4/2PQNN2/5PPP/R4RK1 b - - 0 20"), 1);
        check_words(r);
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
        const Recap r = recap(b, 1);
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
        CHECK(r.parts.size() > 3 && r.parts[2].name == "White's bishop on h6 can be taken" && has(r.parts[2].text, "it looks free, as "));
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
