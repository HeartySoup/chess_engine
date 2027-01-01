// Tests for the target of a positional plan (theme.h) and for how a plan is
// told (plan_story.h). Prints "all checks passed", or each check that failed.
//
// How often the targets are the right ones is measured by tools/theme_check
// and tools/story_check, not here.

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "bitboard.h"
#include "notation.h"
#include "plan_story.h"
#include "theme.h"
#include "../tools/play_out.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

static Board position(const std::string& fen) {
    Board b;
    if (!b.set_fen(fen)) { std::printf("FAIL: bad position %s\n", fen.c_str()); ++failures; }
    return b;
}
static std::vector<Move> moves(const Board& start, const char* line) {
    Board b = start;
    std::vector<Move> all;
    std::istringstream words(line);
    std::string san, error;
    while (words >> san) {
        const Move m = parse_san(b, san, error);
        if (m.is_null()) { std::printf("FAIL: %s is not legal in %s\n", san.c_str(), b.fen().c_str()); ++failures; break; }
        all.push_back(m);
        b.make_move(m);
    }
    return all;
}
static std::vector<Theme> themes(const std::string& fen, const char* line) {
    const Board b = position(fen);
    return find_themes(b, b.side_to_move(), {moves(b, line)});
}
static const Theme* titled(const std::vector<Theme>& all, const std::string& title) {
    for (const Theme& t : all) if (t.title == title) return &t;
    return nullptr;
}
// The target is there, and the line goes for it or not.
static void check_theme(int row, const std::string& fen, const char* line, const char* title, bool goes) {
    const std::vector<Theme> all = themes(fen, line);
    const Theme* t = titled(all, title);
    if (t && (t->often > 0) == goes) return;
    std::printf("FAIL line %d: \"%s\" %s\n", row, title, !t ? "isn't offered" : goes ? "isn't gone for" : "is gone for");
    for (const Theme& o : all) std::printf("    %s (%.0f%%, sure %.2f)\n", o.title.c_str(), 100 * o.often, o.sure);
    ++failures;
}
#define GOES_FOR(...) check_theme(__LINE__, __VA_ARGS__, true)
#define LEAVES(...) check_theme(__LINE__, __VA_ARGS__, false)

static GamePlan plan_for(const std::string& fen) {
    const Board b = position(fen);
    TranspositionTable tt(32);
    PlanBuilder p(b, b.side_to_move());
    while (!p.done()) p.answer(plan_lines(look(p.position(), p.nodes(), p.line_count(), tt)));
    return p.plan();
}
static std::string all_text(const PlanStory& s) {
    std::string t = s.title + "\n" + s.because.text + "\n";
    for (const auto& x : s.sections) { t += "[" + x.heading + "]\n"; for (const auto& p : x.parts) t += p.tag + " " + p.text + "\n"; }
    return t;
}

int main() {
    init_attack_tables();

    // ---- A weak square: d5 can't be guarded by a pawn any more ----
    const std::string hole = "r1bqr1k1/pp3pbp/2np1np1/4p3/4P3/2N1BN2/PPP1BPPP/R2Q1RK1 w - - 0 10";
    GOES_FOR(hole, "Nd5 h6 c3 a6", "Use the weak square d5");
    LEAVES(hole, "a4 h6 h3 a6", "Use the weak square d5");
    LEAVES(hole, "Nd5 h6 Nxf6+ Bxf6", "Use the weak square d5");  // it doesn't stay there
    LEAVES(hole, "Qd5 h6 Qb3 a6", "Use the weak square d5");      // a queen settles nowhere
    {
        const std::vector<Theme> all = themes(hole, "Nd5 h6 c3 a6");
        const Theme* t = titled(all, "Use the weak square d5");
        CHECK(t && t->now && t->roles.size() == 1 && t->roles[0].name == "Knight c3" && t->roles[0].text == "goes to d5");
        CHECK(t && t->because == "No black pawn can guard d5 any more, so a piece there is hard to chase away.");
        // The surest first, and always between 0 and 1.
        for (std::size_t i = 0; i < all.size(); ++i) { CHECK(all[i].sure >= 0 && all[i].sure <= 1); if (i) CHECK(all[i - 1].sure >= all[i].sure); }
    }

    // ---- Pawns ----
    GOES_FOR("3r2k1/5ppp/3p4/8/4P3/8/5PPP/R5K1 w - - 0 20", "Rd1 g6 g3 h6", "Attack the weak pawn on d6");
    GOES_FOR("6k1/5ppp/8/P7/8/8/5PPP/6K1 w - - 0 1", "a6 Kf8 a7 Ke7", "Bring the passed pawn on a5 forward");
    GOES_FOR("6k1/5ppp/8/8/p7/2N5/5PPP/6K1 w - - 0 1", "Nxa4 Kf8", "Stop the passed pawn on a4");
    const std::string center = "rnbqkbnr/ppp2ppp/4p3/3pP3/3P4/8/PPP2PPP/RNBQKBNR b KQkq - 0 3";
    GOES_FOR(center, "c5 c3 Nc6 Nf3", "Play the pawn break c5");
    LEAVES(center, "Nc6 Nf3 Nge7 c3", "Play the pawn break c5");

    // ---- Lines, pieces and kings ----
    GOES_FOR("r4rk1/pp3ppp/8/8/8/8/PP3PPP/R4RK1 w - - 0 20", "Rad1 Rad8 g3 g6", "Take the open d-file");
    LEAVES("r4rk1/pp3ppp/8/8/8/8/PP3PPP/R4RK1 w - - 0 20", "Rad1 h6 Ra1 h5", "Take the open d-file");
    GOES_FOR("rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 2", "Nf3 Nc6 Bc4 Nf6 O-O d6", "Finish development first");
    GOES_FOR("8/5kpp/8/8/8/8/5KPP/8 w - - 0 40", "Ke3 Ke6 Ke4 g6", "Bring the king into the game");
    // A move that is forced says nothing: taking back on c3 opens no file on purpose.
    {
        const Board b = position("r4rk1/pp3ppp/8/8/8/2n5/PP3PPP/R1R3K1 w - - 0 20");
        const std::vector<Theme> all = find_themes(b, WHITE, {moves(b, "Rxc3 Rfd8 h3 h6")});
        const Theme* t = titled(all, "Take the open d-file");
        CHECK(t && t->often == 0);
    }
    // The other way round for Black.
    {
        const auto flip = [](const std::string& fen) {
            std::istringstream in(fen);
            std::string board, side, castling, ep, rest, row, out;
            in >> board >> side >> castling >> ep;
            std::getline(in, rest);
            std::vector<std::string> rows;
            for (std::istringstream b(board); std::getline(b, row, '/');) rows.insert(rows.begin(), row);
            for (const auto& x : rows) out += (out.empty() ? "" : "/") + x;
            for (char& c : out) c = char(std::isupper(static_cast<unsigned char>(c)) ? std::tolower(c) : std::toupper(c));
            return out + (side == "w" ? " b " : " w ") + "- -" + rest;
        };
        const std::vector<Theme> white = themes(hole, "Nd5 h6 c3 a6"), black = themes(flip(hole), "Nd4 h3 c6 a3");
        CHECK(white.size() == black.size());
        const Theme* t = titled(black, "Use the weak square d4");
        CHECK(t && t->often == 1 && t->roles.size() == 1 && t->roles[0].text == "goes to d4");
    }

    // ---- Two sets of games, and the line that is told (shared_theme) ----
    {
        const Board b = position("r4rk1/pp3ppp/8/8/8/8/PP3PPP/R4RK1 w - - 0 20");
        const auto there = moves(b, "Rad1 Rad8 g3 g6"), around = moves(b, "h3 h6 Rfd1 Rfd8 g3 g6"), away = moves(b, "h3 h6 a3 a6");
        const std::vector<std::vector<Move>> both(6, there), none(6, away);
        const std::optional<Theme> t = shared_theme(b, WHITE, both, both, there);
        CHECK(t.has_value());
        if (t) {
            CHECK(is_clear(*t)); CHECK(goes_for(*t, b, there)); CHECK(!goes_for(*t, b, away));
            // The line doesn't go for it, or only one set of games does, or there's only one.
            CHECK(!shared_theme(b, WHITE, both, both, away)); CHECK(!shared_theme(b, WHITE, none, none, there));
            CHECK(!shared_theme(b, WHITE, both, {}, there)); CHECK(!shared_theme(b, WHITE, {}, both, there));
            if (const std::optional<Theme> one = shared_theme(b, WHITE, both, none, there)) CHECK(one->sure < t->sure);
            // Another way to the same place: the roles are those of the line that is told.
            if (goes_for(*t, b, around)) {
                const Theme other = as_in(*t, b, around);
                CHECK(other.kind == t->kind && other.target == t->target);
                for (const Theme::Role& r : other.roles) for (const Move m : r.moves) CHECK(std::find(around.begin(), around.end(), m) != around.end());
            }
        }
    }

    // ---- Which kind of position is it? ----
    {
        const GamePlan fork = plan_for("8/2q1k1pp/8/8/8/2N5/PP3PPP/6K1 w - - 0 1");
        CHECK(fork.puzzle); CHECK(fork.ahead >= PlanBuilder::STANDS_OUT); CHECK(fork.themes.empty());
        const PlanStory s = tell_plan(fork, nullptr);
        CHECK(s.kind == PlanStory::PUZZLE); CHECK(s.title == "One move stands out: 1. Nd5+"); CHECK(s.waiting);
        CHECK(s.sections.size() == 2 && s.sections[0].heading == "What to notice" && s.sections[1].heading == "Why it works");
        CHECK(all_text(s).find("Black's queen on c7 and king on e7 can be attacked at the same time.") != std::string::npos);
        CHECK(all_text(s).find("1. Nd5+ forks the king and the queen") != std::string::npos);

        const GamePlan mate = plan_for("6k1/5ppp/8/8/8/8/5PPP/4R1K1 w - - 0 1");
        CHECK(mate.puzzle); CHECK(tell_plan(mate, nullptr).title == "1. Re8# is checkmate");

        const GamePlan only = plan_for("7k/8/8/8/8/8/6q1/7K w - - 0 1");
        CHECK(only.onlyLegal); CHECK(tell_plan(only, nullptr).title.find("is the only legal move") != std::string::npos); CHECK(!tell_plan(only, nullptr).waiting);

        const GamePlan quiet = plan_for("r1bqk1nr/pppp1ppp/2n5/2b1p3/2B1P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 4 4");
        CHECK(!quiet.puzzle); CHECK(quiet.tactic.empty()); CHECK(quiet.prize.empty()); CHECK(!quiet.themes.empty());
        CHECK(tell_plan(quiet, nullptr).kind == PlanStory::POSITIONAL);

        const GamePlan over = plan_for("R5k1/5ppp/8/8/8/8/8/6K1 b - - 0 1");
        CHECK(tell_plan(over, nullptr).kind == PlanStory::OVER); CHECK(tell_plan(over, nullptr).sections.empty());
    }

    // ---- Told in few words, whatever there is to say ----
    {
        GamePlan plan;
        plan.start = position(hole);
        plan.line = moves(plan.start, "Nd5 h6 c3 a6");
        plan.themes = themes(hole, "Nd5 h6 c3 a6");
        Commentary why;
        using P = Commentary::Part;
        for (int i = 0; i < 5; ++i) {
            why.reasons.push_back({P::POINT, "10. Nd5 attacks something.", 0, {}});
            why.instead.push_back({P::INSTEAD, "10. a4 is worse.", 0, {}});
        }
        why.reasons.push_back({P::URGENT, "White has to act now: otherwise Black plays 10... d5, which wins a pawn.", 0, {}});
        plan.themes[0].sure = 0.9;
        PlanStory s = tell_plan(plan, &why);
        CHECK(s.title == plan.themes[0].title); CHECK(!s.waiting); CHECK(s.sections.size() == 3);
        for (const auto& x : s.sections) CHECK(!x.parts.empty() && x.parts.size() <= 4);
        CHECK(s.sections.back().heading == "Watch out");
        plan.puzzle = true;
        s = tell_plan(plan, &why);
        CHECK(s.kind == PlanStory::PUZZLE); CHECK(s.sections.size() == 3);
        for (const auto& x : s.sections) CHECK(!x.parts.empty() && x.parts.size() <= 2);
        // Nothing sure to say: then it says so.
        plan.puzzle = false; plan.themes.clear();
        why.reasons.resize(1);
        s = tell_plan(plan, &why);
        CHECK(s.title == "Improve the pieces"); CHECK(s.about == PlanStory::NOTHING);

        // ... and what the engine played for most, if it did so often enough.
        Idea idea;
        idea.kind = IdeaKind::TRADE_PIECES;
        idea.goal = "Trade pieces: you're ahead, and every trade makes that count for more";
        idea.because = {{}};
        idea.because[0].text = "You are a pawn ahead.";
        idea.weight = 0.5;
        idea.inPlayed = 0.625;
        plan.ideas = {idea, idea, idea};
        plan.ideas[1].inPlayed = 0.25;  // too rare
        plan.played.assign(8, plan.line);
        s = tell_plan(plan, &why);
        CHECK(s.title == "Improve the pieces"); CHECK(s.sections.size() == 2);
        CHECK(s.sections[1].heading == "What the engine played for most"); CHECK(s.sections[1].parts.size() == 2);
        CHECK(s.sections[1].parts[0].text == "Trade pieces (5 of 8 times).");
        // Sure enough: it's the plan, told in names, with its reason below.
        plan.purpose = 0;
        s = tell_plan(plan, &why);
        CHECK(s.about == PlanStory::IDEA); CHECK(s.title == "Trade pieces"); CHECK(s.because.text == "White is a pawn ahead.");
        // But a threat goes first, and the plan comes after it.
        why.reasons.push_back({P::URGENT, "White has to act now: otherwise Black plays 10... d5, which wins a pawn.", 0, {}});
        why.passCost = 0.15;
        s = tell_plan(plan, &why);
        CHECK(s.about == PlanStory::IDEA); CHECK(s.sections.back().heading == "Watch out");  // a small one
        why.passCost = 0.3;
        s = tell_plan(plan, &why);
        CHECK(s.about == PlanStory::THREAT); CHECK(s.title == "First deal with Black's threat"); CHECK(s.because.text.rfind("White has to act now", 0) == 0);
        CHECK(s.sections.size() == 2); CHECK(s.sections.back().heading == "The plan after that"); CHECK(s.sections.back().parts[0].text == "Trade pieces.");
        why.reasons[0].text = "10. Nd5 saves the knight, which Black was attacking.";
        CHECK(tell_plan(plan, &why).title == "First save the knight on c3");
        // Nothing urgent is no threat.
        why.reasons.back().text = "Nothing is urgent: Black has no threat, so White has time to improve the position.";
        why.reasons[0].text = "10. Nd5 attacks something.";
        CHECK(tell_plan(plan, &why).about == PlanStory::IDEA);
    }

    // ---- No clear target: the best move is played out more often ----
    {
        int more = 0, none = 0;
        for (const char* fen : {"r2q2k1/p1p2pp1/1p1p1n1p/3P4/2P2PPP/1PB2Q2/1P6/4R1K1 b - - 0 24", "6k1/pp4pp/6r1/4p3/3p4/P2P4/1P3KPP/R7 b - - 0 26", "r1bqk1nr/pppp1ppp/2n5/2b1p3/2B1P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 4 4"}) {
            const GamePlan plan = plan_for(fen);
            const bool settled = plan.puzzle || !plan.tactic.empty() || !plan.prize.empty() || (!plan.themes.empty() && is_clear(plan.themes[0]));
            CHECK(plan.played.size() == (settled ? 3u : 8u));
            for (const auto& line : plan.played) CHECK(line[0] == plan.line[0]);
            ++(settled ? none : more);
            if (settled || plan.purpose < 0) continue;
            // The line that is shown carries out the idea that is told.
            const std::vector<Idea> shown = find_ideas(plan.start, to_quiet_end(plan.start, plan.line));
            CHECK(std::any_of(shown.begin(), shown.end(), [&](const Idea& i) { return same_idea(i, plan.ideas[plan.purpose]); }));
        }
        CHECK(more > 0);
    }

    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}
