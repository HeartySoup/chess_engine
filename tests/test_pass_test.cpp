// The question "what if the player had passed?" with made-up answers from the
// engine, so it's known what must come out.
#include <cstdio>
#include <string>
#include <vector>

#include "bitboard.h"
#include "board.h"
#include "notation.h"
#include "pass_test.h"
#include "why_lost.h"

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)
#define CHECK_TEXT(text, expected) do { const std::string got_ = (text); if (got_ != (expected)) { \
    std::printf("FAIL line %d: \"%s\", not \"%s\"\n", __LINE__, got_.c_str(), std::string(expected).c_str()); ++failures; } } while (0)

Move move(const Board& b, const char* san) {
    Board at = b;
    std::string error;
    const Move m = parse_san(at, san, error);
    if (m.is_null()) { std::printf("FAIL: no move %s in %s\n", san, b.fen().c_str()); ++failures; }
    return m;
}
struct Answer { const char* san; int cp; };  // for the side to move
using Answers = std::vector<Answer>;
// What the engine says before the mistake (its best move's score), after it,
// after a pass, and then after the first answer to the one in the other.
PassTest::Result run(const char* fen, const char* played, int best, const Answers& after, const Answers& passed, int answerPassed = 0, int threatAfter = 0) {
    Board b;
    CHECK(b.set_fen(fen));
    PassTest t(b, move(b, played));
    const auto lines = [&](const Answers& all) {
        std::vector<PlanLine> found;
        for (const Answer& a : all) found.push_back({{a.cp, 0}, {move(t.position(), a.san)}});
        return found;
    };
    const auto any = [&](int cp) {  // whatever is legal
        for (const char* s : {"Kg7", "Kg8", "Kh2", "Kg1", "Kh1", "h6"}) {
            Board at = t.position();
            std::string error;
            if (const Move m = parse_san(at, s, error); !m.is_null()) return std::vector<PlanLine>{{{cp, 0}, {m}}};
        }
        return std::vector<PlanLine>{};
    };
    CHECK(!t.done()); CHECK(t.line_count() == 1); t.answer(any(best));
    CHECK(!t.done()); CHECK(t.line_count() == 2); t.answer(lines(after));
    CHECK(!t.done()); CHECK(t.line_count() == 2); t.answer(lines(passed));
    if (!t.done() && std::string(after[0].san) != passed[0].san) t.answer(any(answerPassed));
    if (!t.done()) t.answer(any(threatAfter));
    CHECK(t.done());
    return t.result();
}
}  // namespace

int main() {
    init_attack_tables();
    // White: Rf1, Kh1, pawns f2 and h3. Black: Ne4, Kh8. After f4, Ng3+ wins the rook.
    const char* knight = "7k/8/8/8/4n3/7P/5P2/5R1K w - - 0 1";
    {   // It's a threat if it hurts either way, and nothing else does.
        const auto r = run(knight, "Kg1", 200, {{"Nd2", 200}, {"Kg7", -150}}, {{"Nd2", 200}, {"Kg7", -150}});
        CHECK(r.kind == PassTest::THREAT); CHECK_TEXT(r.text, "Black was already threatening 1... Nd2, and this doesn't stop it.");
        CHECK(r.line.size() == 1);
        // If something else is about as good, there's no telling what the threat was.
        const auto two = run(knight, "Kg1", 200, {{"Nd2", 200}, {"Kg7", 195}}, {{"Nd2", 200}, {"Kg7", 195}});
        CHECK(two.kind == PassTest::URGENT); CHECK_TEXT(two.text, "White had to do something at once: this move is no better than doing nothing.");
    }
    {   // It only works after the move: and the board shows why.
        const auto r = run(knight, "f4", 200, {{"Ng3+", 200}, {"Kg7", -150}}, {{"Kg7", -190}, {"Kg8", -195}}, 700);
        CHECK(r.kind == PassTest::ALLOWED); CHECK_TEXT(r.text, "This is what makes 1... Ng3+ strong. The pawn on f2 was keeping the knight out of g3.");
        // After the mistake there's nothing that stands out: nothing to tell.
        CHECK(run(knight, "f4", 200, {{"Ng3+", 200}, {"Kg7", 200}}, {{"Kg7", -190}, {"Kg8", -195}}, 700).kind == PassTest::NOTHING);
    }
    // The same, but nothing on the board shows what the move has to do with it.
    CHECK(run(knight, "Kg1", 200, {{"Nd2", 200}, {"Kg7", -150}}, {{"Kg7", -190}, {"Kg8", -195}}, 700).kind == PassTest::NOTHING);
    // Hardly a mistake, when looked at again.
    CHECK(run(knight, "Kg1", 20, {{"Nd2", -15}, {"Kg7", -150}}, {{"Nd2", -15}, {"Kg7", -150}}).kind == PassTest::NOTHING);
    {   // In check nobody can pass, and without an answer there's nothing to say.
        Board check;
        CHECK(check.set_fen("4k3/8/8/8/8/8/4r3/4K3 w - - 0 1"));
        CHECK(PassTest(check, move(check, "Kxe2")).done());
        Board b;
        CHECK(b.set_fen(knight));
        PassTest t(b, move(b, "f4"));
        t.answer({});
        CHECK(t.done()); CHECK(t.result().kind == PassTest::NOTHING);
    }
    if (failures == 0) std::printf("all checks passed\n");
    else std::printf("%d checks failed\n", failures);
    return failures != 0;
}
