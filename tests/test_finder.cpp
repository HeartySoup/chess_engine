// Tests for finding candidates on the board (finder.h). No engine: where one
// would answer, the answers are given. How good the candidates are is measured
// by tools/finder_check. Prints "all checks passed", or each check that failed.
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "bitboard.h"
#include "finder.h"
#include "line_words.h"
#include "movegen.h"
#include "notation.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

namespace {
Board board(const std::string& fen) { Board b; CHECK(b.set_fen(fen)); return b; }
Move move(Board b, const char* san) { std::string e; const Move m = parse_san(b, san, e); CHECK(!m.is_null()); return m; }
const Candidate* find(const std::vector<Candidate>& all, Move m) {
    const auto it = std::find_if(all.begin(), all.end(), [&](const Candidate& c) { return c.move == m; });
    return it == all.end() ? nullptr : &*it;
}
const Hint* hint(const Candidate* c, Hint::Kind k) {
    if (c) for (const Hint& h : c->hints) if (h.kind == k) return &h;
    return nullptr;
}
bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
}  // namespace

int main() {
    init_attack_tables();
    {   // The own knight on h3 is in the way of h2-h3.
        const Board b = board("rnq2rk1/pp2b1pp/2pp4/5b2/2PP2n1/1PN3PN/P3P1BP/R1BQ1RK1 w - - 0 14");
        const auto all = candidates(b);
        const auto blocked = blocked_pushes(b);
        CHECK(blocked.size() == 1 && square_to_string(blocked[0].to) == "h3" && square_to_string(blocked[0].target) == "g4" && blocked[0].blocker == blocked[0].to);
        const Candidate* nf4 = find(all, move(b, "Nf4"));
        CHECK(hint(nf4, Hint::CLEARS_CHASE) && has(hint(nf4, Hint::CLEARS_CHASE)->text, "h2-h3, which would chase the knight on g4"));
        CHECK(hint(nf4, Hint::FROM_RIM));
        const Candidate* e4 = find(all, move(b, "e4"));
        CHECK(hint(e4, Hint::CHASES) && has(hint(e4, Hint::CHASES)->text, "bishop on f5") && hint(e4, Hint::CENTER));
        // The most promising ones come first, with what counts most first.
        CHECK(std::is_sorted(all.begin(), all.end(), [](const Candidate& x, const Candidate& y) { return x.score > y.score; }));
        for (const Candidate& c : all) CHECK(std::is_sorted(c.hints.begin(), c.hints.end(), [](const Hint& x, const Hint& y) { return weight_of(x.kind) > weight_of(y.kind); }));
        CHECK(std::find_if(all.begin(), all.begin() + 3, [&](const Candidate& c) { return c.move == e4->move; }) != all.begin() + 3);
        const std::string picture = picture_text(b, WHITE);
        CHECK(has(picture, "only the knight on g4 and bishop on f5 have come forward") && has(picture, "knight on b8"));
    }
    {   // h3 is possible now, and the knight on g4 keeps the bishop out of e3.
        const Board b = board("r1q2rk1/ppnbb1pp/2pp4/8/2PPPNn1/PPN3P1/6BP/R1BQ1RK1 w - - 1 17");
        const auto all = candidates(b);
        const Candidate* h3 = find(all, move(b, "h3"));
        CHECK(h3 && h3 == &all[0]);
        CHECK(hint(h3, Hint::FREES_SLEEPER) && has(hint(h3, Hint::FREES_SLEEPER)->text, "bishop on c1 out of e3"));
        CHECK(blocked_pushes(b).empty());
        // The comparison, with given answers.
        Finder f(b, {move(b, "h3")});
        int asked = 0;
        while (!f.done() && asked < 10) {
            // The best move is worth 1.5 pawns, the first rival as much, the second one less, the third a pawn.
            const int scores[] = {-150, -145, -60, 40};
            MoveList legal;
            generate_legal_moves(f.position(), legal);
            PlanLine l;
            l.moves = {*legal.begin()}, l.score.cp = scores[std::min(asked, 3)];
            f.answer({l});
            ++asked;
        }
        CHECK(f.done() && f.result() && f.result()->rank == 0 && f.result()->rivals.size() == 2 && asked == 3);
        CHECK(f.result()->rivals[0].verdict == Rival::AS_GOOD);
        CHECK(f.result()->rivals[1].verdict != Rival::AS_GOOD && f.result()->rivals[1].score.cp == 60);
    }
    {   // Nothing to find: in check, a capture is best, or no line at all.
        CHECK(candidates(board("4k3/8/8/8/8/8/4r3/4K3 w - - 0 1")).empty());
        const Board b = board("rnbqkbnr/ppp1pppp/8/3p4/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 0 2");
        CHECK(Finder(b, {move(b, "exd5")}).done() && !Finder(b, {move(b, "exd5")}).result());
        CHECK(Finder(b, {}).done());
        // Only one bishop and the rooks at home, as in every opening: not worth a word.
        CHECK(picture_text(board("r1bqk2r/1pppbppp/p1n2n2/4p3/B3P3/5N2/PPPP1PPP/RNBQ1RK1 w kq - 4 6"), WHITE).empty());
    }
    {   // Both colors get the same.
        const auto w = candidates(board("r1bqk2r/pppp1ppp/2n2n2/2b1p3/2B1P3/2N2N2/PPPP1PPP/R1BQK2R w KQkq - 6 5")), k = candidates(board("r1bqk2r/pppp1ppp/2n2n2/2b1p3/2B1P3/2N2N2/PPPP1PPP/R1BQK2R b KQkq - 6 5"));
        CHECK(w.size() == k.size());
        for (std::size_t i = 0; i < w.size() && i < k.size(); ++i) CHECK(w[i].score == k[i].score);
    }
    if (failures) std::printf("%d checks failed\n", failures);
    else std::printf("all checks passed\n");
    return failures != 0;
}
