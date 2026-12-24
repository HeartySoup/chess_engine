// Tests for what an idea is worth (purpose.h) and why a quiet move was a
// mistake (quiet.h). For the first, the engine's answers are made up, so it's
// known what must come out. Prints "all checks passed", or each check that
// failed.
//
// How often they are right in real positions is measured by
// tools/purpose_check and tools/quiet_check, not here.

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "bitboard.h"
#include "movegen.h"
#include "notation.h"
#include "purpose.h"
#include "quiet.h"
#include "reasons.h"
#include "search.h"
#include "tt.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)
#define CHECK_TEXT(text, expected) do { const std::string got_ = (text); if (got_ != (expected)) { \
    std::printf("FAIL line %d:\n  got      %s\n  expected %s\n", __LINE__, got_.c_str(), std::string(expected).c_str()); ++failures; } } while (0)

static Board position(const char* fen) {
    Board b;
    if (!b.set_fen(fen)) { std::printf("FAIL: bad position %s\n", fen); ++failures; }
    return b;
}
static Move move(const Board& at, const char* san) {
    Board b = at;
    std::string error;
    const Move m = parse_san(b, san, error);
    if (m.is_null()) { std::printf("FAIL: %s is not legal in %s\n", san, b.fen().c_str()); ++failures; }
    return m;
}
static PlanLine line(const Board& at, const char* san, int cp) { return {{cp, 0}, {move(at, san)}}; }
static double points(int cp) { return (win_chances({cp, 0}) + 1) / 2; }
static bool near(double a, double b) { return std::abs(a - b) < 1e-9; }

// The engine's answer in a rook endgame where only the first move matters:
// 1. Rd1 is worth `best`, anything else `other`. Then the kings go to and fro.
static std::vector<PlanLine> rook_answer(const Board& b, int best, int other) {
    if (b.moves_made() == 0) return {line(b, "Rd1", best), line(b, "h3", other)};
    for (const char* san : {"h6", "Kh2", "Kh7", "Kg1", "Kg8"}) {
        Board c = b;
        std::string error;
        if (!parse_san(c, san, error).is_null()) return {line(b, san, b.side_to_move() == WHITE ? other : -other)};
    }
    return {};
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // so that a crash doesn't swallow what was found before it
    init_attack_tables();

    // ---- The worth of one idea, with made-up answers ----
    const Board rook = position("6k1/pp3ppp/8/8/8/8/PP3PPP/R5K1 w - - 0 1");
    Idea file;
    for (const Idea& i : find_ideas(rook, {move(rook, "Rd1")})) if (i.kind == IdeaKind::OPEN_FILE) file = i;
    CHECK(!file.moves.empty());
    const auto answers = [&](const Board& b, int best, int other) {
        return rook_answer(b, best, other);
    };
    {
        WithoutIdea w(rook, file);
        CHECK(!w.done()); CHECK(w.line_count() == 4);
        w.answer(answers(w.position(), 100, 40));
        CHECK(w.line().size() == 1 && w.line()[0] == move(rook, "h3"));  // not the rook move
        CHECK(w.line_count() == 1);                                      // the other side just plays its best
        for (int i = 0; i < 20 && !w.done(); ++i) w.answer(answers(w.position(), 100, 40));
        CHECK(w.done()); CHECK(!w.unavoidable()); CHECK(near(w.worth(), points(100) - points(40)));
    }
    {   // Another move is just as good: the idea isn't the point.
        WithoutIdea w(rook, file);
        for (int i = 0; i < 20 && !w.done(); ++i) w.answer(answers(w.position(), 40, 40));
        CHECK(w.done()); CHECK(near(w.worth(), 0));
    }
    {   // All moves it's given have the idea: it asks for more, and then it can't be avoided.
        WithoutIdea w(rook, file);
        const std::vector<PlanLine> all(4, line(rook, "Rd1", 100));
        w.answer(all); CHECK(!w.done()); CHECK(w.line_count() == 10); CHECK(w.line().empty());
        w.answer(all); CHECK(w.done()); CHECK(w.unavoidable());
        IdeaWorth both(rook, file);
        both.answer(all); both.answer(all); CHECK(both.done()); CHECK(!both.worth());
    }
    {   // No answer, or no game: it ends.
        WithoutIdea w(rook, file); w.answer({}); CHECK(w.done()); CHECK(near(w.worth(), 0));
        const Board mated = position("R5k1/5ppp/8/8/8/8/8/6K1 b - - 0 1");
        CHECK(WithoutIdea(mated, file).done()); CHECK(IdeaWorth(mated, file).done());
    }
    {   // Two tries: the second with twice the nodes, and the lower number counts.
        IdeaWorth w(rook, file);
        const int first = w.nodes();
        for (int i = 0; i < 40 && !w.done(); ++i) w.answer(answers(w.position(), 100, w.nodes() == first ? 40 : 70));
        CHECK(w.done()); CHECK(w.nodes() == 2 * first); CHECK(w.worth() && near(*w.worth(), points(100) - points(70)));
        IdeaWorth v(rook, file);
        for (int i = 0; i < 40 && !v.done(); ++i) v.answer(answers(v.position(), 100, v.nodes() == first ? 70 : 40));
        CHECK(v.worth() && near(*v.worth(), points(100) - points(70)));
        // Too little the first time: no second one.
        IdeaWorth u(rook, file, 0.9);
        for (int i = 0; i < 40 && !u.done(); ++i) u.answer(answers(u.position(), 100, 40));
        CHECK(u.done()); CHECK(u.nodes() == first);
    }

    // ---- In words ----
    {
        GamePlan plan;
        plan.score = {0, 0};  // even: 50%
        Idea i;
        CHECK_TEXT(worth_text(plan, i), "");
        i.valued = true; CHECK_TEXT(worth_text(plan, i), "It comes by itself: every good move leads to it.");
        i.worth = 0.0; CHECK_TEXT(worth_text(plan, i), "Not much by itself: there's a way without it that is about as good.");
        i.worth = 0.15; CHECK_TEXT(worth_text(plan, i), "Without it, your chances drop from about 50% to 35%.");
        i.worth = 0.03; CHECK_TEXT(worth_text(plan, i), "Without it, your chances drop from about 50% to 45%.");  // never "from 50% to 50%"
        i.worth = 0.8; CHECK_TEXT(worth_text(plan, i), "Without it, your chances drop from about 50% to almost none.");
        plan.score = {0, -3}; CHECK_TEXT(worth_text(plan, i), "Without it, your chances get even worse.");
        // The order in which ideas get one: the purpose, then the other likely ones.
        plan.ideas.resize(3);
        plan.ideas[0].weight = plan.ideas[1].weight = 0.9; plan.ideas[2].weight = 0.45; plan.purpose = 1;
        CHECK(next_to_value(plan) == 1); plan.ideas[1].valued = true;
        CHECK(next_to_value(plan) == 0); plan.ideas[0].valued = true; CHECK(next_to_value(plan) == -1);
    }
    CHECK_TEXT(in_names("Your knight can go to d5, and no pawn of theirs guards it", WHITE), "White's knight can go to d5, and no pawn of Black's guards it");
    CHECK_TEXT(in_names("You control d5 more than they do", BLACK), "Black controls d5 more than White does");
    CHECK_TEXT(in_names("Trade pieces: you're ahead, and every trade makes that count for more", BLACK), "Trade pieces: Black is ahead, and every trade makes that count for more");
    CHECK_TEXT(in_names("Take a bishop, so that only you have two", WHITE), "Take a bishop, so that only White has two");
    CHECK_TEXT(in_names("The young theirs-ish yourself", WHITE), "The young Black's-ish yourself");  // whole words only
    // No text of the table is left speaking to "you".
    for (const ReasonRule& r : reason_rules()) {
        std::string text = " " + in_names(r.text, WHITE) + " ";
        for (char& c : text) c = std::isalpha(static_cast<unsigned char>(c)) ? char(std::tolower(static_cast<unsigned char>(c))) : ' ';
        for (const char* word : {" you ", " your ", " yours ", " they ", " their ", " theirs ", " white have ", " black have "})
            if (text.find(word) != std::string::npos) { std::printf("FAIL: \"%s\" has \"%s\"\n", in_names(r.text, WHITE).c_str(), word); ++failures; }
    }

    // ---- What a mistake costs in pieces ----
    {
        const auto play = [](const Board& from, std::initializer_list<const char*> text) {
            std::vector<Move> all;
            Board b = from;
            for (const char* san : text) { all.push_back(move(b, san)); b.make_move(all.back()); }
            return all;
        };
        // A knight takes a knight and is taken back: nobody won anything.
        const Board trade = position("4k3/4p3/5n2/8/4N3/8/4P3/4K3 w - - 0 1");
        CHECK(material_cost(trade, play(trade, {"Kd2", "Kd7"}), play(trade, {"Nxf6+", "exf6"})) == 0);
        // It moves where it can be taken for nothing. And the other way round.
        CHECK(material_cost(trade, play(trade, {"Kd2", "Kd7"}), play(trade, {"Nd6+", "exd6"})) == 300);
        CHECK(material_cost(trade, play(trade, {"Nd6+", "exd6"}), play(trade, {"Kd2", "Kd7"})) == -300);

        // The same in words, with the line up to where it's lost.
        const auto quietly = play(trade, {"Kd2", "Kd7"});
        CHECK(!plain_loss(trade, quietly, play(trade, {"Nxf6+", "exf6"})));
        CHECK(!plain_loss(trade, play(trade, {"Nd6+", "exd6"}), quietly));  // the "mistake" was better
        const auto lost = plain_loss(trade, quietly, play(trade, {"Nd6+", "exd6", "Kd2", "Kd7"}));
        CHECK(lost && !lost->missed && !lost->back); CHECK_TEXT(lost ? lost->won : "", "wins a knight"); CHECK(lost && lost->line.size() == 1);
        // The best move wins a rook, the other one leaves it.
        const Board free = position("4k3/8/8/3r4/8/8/3Q4/4K3 w - - 0 1");
        const auto missed = plain_loss(free, play(free, {"Qxd5", "Ke7"}), play(free, {"Qe2+", "Re5"}));
        CHECK(missed && missed->missed && !missed->back); CHECK_TEXT(missed ? missed->won : "", "wins a rook"); CHECK(missed && missed->line.size() == 1);
        // Taking back is told as that.
        Board recapture = position("4k3/4p3/5n2/8/4N3/8/4P3/4K3 w - - 0 1");
        recapture.make_move(move(recapture, "Nxf6+"));
        const auto back = plain_loss(recapture, play(recapture, {"exf6", "Kd2"}), play(recapture, {"Kd8", "Nd5"}));
        CHECK(back && back->missed && back->back); CHECK_TEXT(back ? back->won : "", "wins a knight");
    }

    // ---- Quiet mistakes, with the real engine but less time ----
    TranspositionTable tt(8);
    const auto run = [&](const Board& b, const char* played, double lost) {
        QuietMistake q(b, move(b, played), lost);
        tt.clear();
        for (int steps = 0; !q.done() && steps < 2000; ++steps) {
            SearchLimits limits;
            limits.nodes = std::uint64_t(q.nodes()) / 50;
            SearchOptions options;
            options.multiPv = q.line_count();
            std::atomic<bool> stop{false};
            SearchReport last{};
            search(q.position(), limits, options, tt, stop, [&](const SearchReport& r) { last = r; });
            const auto score = [](int s) { return is_mate_score(s) ? LineScore{0, mate_in_moves(s)} : LineScore{s, 0}; };
            std::vector<PlanLine> lines;
            if (!last.pv.empty()) lines.push_back({score(last.score), last.pv});
            for (const SearchLine& l : last.others) lines.push_back({score(l.score), l.pv});
            q.answer(lines);
        }
        CHECK(q.done());
        for (std::size_t i = 0; i < q.differences().size(); ++i) {
            const QuietReason& r = q.differences()[i];
            const std::vector<Move>& way = r.missed ? q.best_line() : q.answer_line();
            CHECK(std::find(r.idea.moves.begin(), r.idea.moves.end(), way[0]) != r.idea.moves.end());  // it starts at once
            if (i) CHECK(q.differences()[i - 1].worth >= r.worth);
        }
        if (q.reason()) CHECK(!q.told().text.empty());
        if (q.reason()) { CHECK(q.reason()->always || q.reason()->worth >= std::max(q.reason()->missed ? QuietMistake::LEAST_MISSED : QuietMistake::LEAST_ALLOWED, QuietMistake::PART * lost)); std::printf("%s: %s\n", played, q.told().text.c_str()); }
        return q;
    };
    const Board ruy = position("r1bqkb1r/1ppp1ppp/p1n2n2/4p3/B3P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 2 5");
    const Board sveshnikov = position("r1bqk2r/5ppp/p1np1b2/1p1Np3/4P3/N1P5/PP3PPP/R2QKB1R b KQkq - 0 11");
    run(ruy, "h4", 0.1); run(sveshnikov, "h5", 0.1); run(rook, "h3", 0.2);
    CHECK(QuietMistake(ruy, move(ruy, "h4"), 0.05).done());  // too small a mistake
    if (failures == 0) std::printf("all checks passed\n");
    else std::printf("%d checks failed\n", failures);
    return failures != 0;
}
