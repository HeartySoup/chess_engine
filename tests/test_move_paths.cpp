// Tests for the way to the moves that a text names (move_paths.h). Prints "all
// checks passed", or each check that failed.
#include <cstdio>
#include <string>
#include <vector>

#include "bitboard.h"
#include "line_words.h"
#include "move_paths.h"
#include "notation.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

namespace {
Move move(const Board& b, const char* san) { std::string error; const Move m = parse_san(b, san, error); CHECK(!m.is_null()); return m; }
std::vector<Move> line(Board b, std::initializer_list<const char*> sans) {
    std::vector<Move> all;
    for (const char* san : sans) all.push_back(move(b, san)), b.make_move(all.back());
    return all;
}
}  // namespace

int main() {
    init_attack_tables();
    Recap r;
    r.start.set_fen("r1bq1rk1/p1p1npbp/2Pp2p1/3Pp2n/Q3P3/2NBBN2/P4PPP/1R2R1K1 w - - 1 17");
    r.line = line(r.start, {"Qa5", "Nf4", "Bxf4", "exf4", "Nb5", "a6"});
    using P = Recap::Part;
    const auto first = [&](std::size_t n) { return std::vector<Move>(r.line.begin(), r.line.begin() + std::ptrdiff_t(n)); };
    {   // Later in the line: with everything before it.
        const MovePaths p = move_paths(r, {P::PLAN, "", "After **18... exf4** comes **19. Nb5**, and some day **24. Rb7**."});
        CHECK(p.name.empty() && p.text.size() == 3);
        CHECK(p.text[0] == first(4) && p.text[1] == first(5) && p.text[2].empty());
    }
    {   // One after the other, off the line.
        const MovePaths p = move_paths(r, {P::ALTERNATIVE, "", "**17. Bxa7** is tempting. But then comes **17... Bg4**. Your best answer is **18. Nd2**, but **18... Nf4** follows."});
        const std::vector<Move> way = line(r.start, {"Bxa7", "Bg4", "Nd2", "Nf4"});
        CHECK(p.text.size() == 4);
        for (std::size_t i = 0; i < p.text.size(); ++i) CHECK(p.text[i] == std::vector<Move>(way.begin(), way.begin() + std::ptrdiff_t(i) + 1));
    }
    {   // The name of a row is a move, and the text goes on from there.
        P idea{P::IDEA, "", "attacks the pawn. But then comes **17... Bxb7**."};
        idea.name = "17. Rb7";
        const MovePaths p = move_paths(r, idea);
        CHECK(p.name == line(r.start, {"Rb7"}) && p.text[0] == line(r.start, {"Rb7", "Bxb7"}));
    }
    {   // After the best move; and after it and a pass, which no game gets to.
        const MovePaths p = move_paths(r, {P::MOVE, "", "It spoils **17... Bg4**. If nothing is done, **18. Nb5** is next."});
        CHECK(p.text[0] == line(r.start, {"Qa5", "Bg4"}));
        CHECK(move_paths(r, {P::MOVE, "", "If nothing is done, **18. Nb5** is next."}).text[0].empty());
    }
    // What they'd like to do comes after a pass, too.
    CHECK(move_paths(r, {P::WISH, "", "With a free move, Black would play **17... Nf4**."}).text[0].empty());
    // Other known lines count as well; and a name without a number, or an earlier move, isn't found.
    r.lines = {line(r.start, {"Qa5", "a6", "Nd2"})};
    CHECK(move_paths(r, {P::PLAN, "", "Then **18. Nd2**."}).text[0] == r.lines[0]);
    CHECK(move_paths(r, {P::PLAN, "", "Then **Nd2** or **16. Nd2**, and **"}).text == std::vector<std::vector<Move>>(2));
    std::printf(failures ? "%d checks failed\n" : "all checks passed\n", failures);
    return failures != 0;
}
