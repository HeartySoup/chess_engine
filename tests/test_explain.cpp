// Tests for explaining moves (explain.h): when a move stands out, how a
// winning line is built and where it ends, and what is said about it. The
// positions are Lichess puzzles, as in test_tactics.cpp. Prints "all checks
// passed", or each check that failed.
//
// How well it does on thousands of puzzles, with the engine finding the
// lines, is measured by tools/explain_check, not here. Here the "engine" is
// played by hand, so each rule can be checked on its own.

#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "bitboard.h"
#include "board.h"
#include "explain.h"
#include "movegen.h"
#include "notation.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)
#define CHECK_TEXT(text, expected) do { const std::string got_ = (text); if (got_ != (expected)) { \
    std::printf("FAIL line %d:\n  got      %s\n  expected %s\n", __LINE__, got_.c_str(), std::string(expected).c_str()); ++failures; } } while (0)

// The moves, in UCI, played from `start`.
static std::vector<Move> moves(const Board& start, const char* text) {
    std::vector<Move> line;
    Board b = start;
    std::istringstream in(text);
    std::string uci;
    while (in >> uci) {
        const Move m = parse_uci(b, uci);
        if (m.is_null()) { std::printf("FAIL: %s is not legal in %s\n", uci.c_str(), b.fen().c_str()); ++failures; break; }
        line.push_back(m);
        b.make_move(m);
    }
    return line;
}

static Board position(const char* fen) {
    Board b;
    b.set_fen(fen);
    return b;
}

static std::vector<Move> slice(const std::vector<Move>& line, std::size_t from) {
    return std::vector<Move>(line.begin() + std::min(from, line.size()), line.end());
}

int main() {
    init_attack_tables();
    const LineScore none{};
    auto cp = [](int v) { return LineScore{v, 0}; };
    auto mate = [](int n) { return LineScore{0, n}; };

    // ---- When does the best move stand out? ----
    CHECK(is_only_move(cp(300), std::nullopt));        // the only legal move
    CHECK(is_only_move(cp(300), cp(-200)));            // winning, against losing
    CHECK(!is_only_move(cp(300), cp(250)));            // two moves about as good
    CHECK(is_only_move(mate(1), cp(500)));             // mate in one
    CHECK(!is_only_move(mate(3), mate(5)));            // two ways to mate
    CHECK(!is_only_move(cp(900), cp(500)));            // far ahead either way: nothing stands out
    CHECK(is_only_move(cp(50), cp(-400)));             // even games too
    CHECK(win_chances(cp(0)) == 0 && win_chances(mate(-2)) == -1);
    (void)none;

    // ---- Building the line: 0017R ----
    // 12... Nxc4 takes a pawn, and 13. Bxc4 Nxc4 14. Qa4+ forks the king and
    // the knight. The "engine" answers as the puzzle goes.
    {
        const Board start = position("r2qk2r/pp2ppbp/1n1p2p1/3Pn3/2P5/2NBBP1P/PP3P2/R2QK2R b KQkq - 0 12");
        const std::vector<Move> solution = moves(start, "e5c4 d3c4 b6c4 d1a4 d8d7 a4c4");
        WinningLine w(start, {solution[0]});
        CHECK(!w.done());
        w.answer(slice(solution, 1), cp(250), cp(-100));  // Bxc4: the only good move
        CHECK(!w.done());
        w.answer(slice(solution, 3), cp(250), cp(-50));   // Qa4+
        CHECK(!w.done());
        // Qxc4, and then an answer by the defender (any legal one)...
        Board after = w.position();
        after.make_move(solution[5]);
        MoveList legal;
        generate_legal_moves(after, legal);
        w.answer({solution[5], legal.moves[0]}, cp(300), cp(-200));
        CHECK(!w.done());
        // ... and now nothing stands out: the line ends, with the attacker's move.
        w.answer({}, cp(300), cp(280));
        CHECK(w.done());
        CHECK(w.line() == solution);
        CHECK(w.attacker_moves() == 3);
    }
    // A last move that was the only legal one isn't part of the line: nothing
    // to find there.
    {
        const Board start = position("r2qk2r/pp2ppbp/1n1p2p1/3Pn3/2P5/2NBBP1P/PP3P2/R2QK2R b KQkq - 0 12");
        const std::vector<Move> solution = moves(start, "e5c4 d3c4 b6c4 d1a4 d8d7 a4c4");
        WinningLine w(start, {solution[0]});
        w.answer(slice(solution, 1), cp(250), cp(-100));
        w.answer(slice(solution, 3), cp(250), std::nullopt);  // as if Qa4+ were forced
        w.answer({}, cp(250), cp(240));
        CHECK(w.done());
        // Qa4+ goes, and with it the answer before it: the line ends with Bxc4.
        CHECK(w.line() == std::vector<Move>(solution.begin(), solution.begin() + 2));
    }
    // Nothing stands out at the first move: no line.
    {
        const Board start = position("r2qk2r/pp2ppbp/1n1p2p1/3Pn3/2P5/2NBBP1P/PP3P2/R2QK2R b KQkq - 0 12");
        const std::vector<Move> solution = moves(start, "e5c4 d3c4 b6c4 d1a4 d8d7 a4c4");
        WinningLine w(start, {solution[0]});
        w.answer(slice(solution, 1), cp(250), cp(200));
        CHECK(w.done());
        CHECK(w.line().size() == 1 && w.attacker_moves() == 0);
    }
    // A mate: the engine's line is taken whole, to the mate.
    {
        const Board start = position("r4q1k/1p4pp/1n2Q1pN/p3P3/Pbp1P3/3p4/1P2B1PP/5RK1 b - - 5 25");
        const std::vector<Move> solution = moves(start, "d3e2 f1f8 a8f8 e6g8 f8g8 h6f7");
        WinningLine w(start, {solution[0]});
        w.answer(slice(solution, 1), mate(3), cp(-300));
        CHECK(w.done());
        CHECK(w.line() == solution);
    }

    // ---- What is said ----
    {
        const Board start = position("r2qk2r/pp2ppbp/1n1p2p1/3Pn3/2P5/2NBBP1P/PP3P2/R2QK2R b KQkq - 0 12");
        const LineStory s = tell(start, moves(start, "e5c4 d3c4 b6c4 d1a4 d8d7 a4c4"));
        CHECK_TEXT(s.sentence("White"), "White wins a knight for a pawn: 14. Qa4+ forks the king and the knight on c4.");
        CHECK(s.named.size() == 1 && s.named[0].motif == Motif::FORK);
    }
    {
        // 25... Bxe2 26. Rxf8+ Rxf8 27. Qg8+ Rxg8 28. Nf7#: the queen is given up.
        const Board start = position("r4q1k/1p4pp/1n2Q1pN/p3P3/Pbp1P3/3p4/1P2B1PP/5RK1 b - - 5 25");
        const LineStory s = tell(start, moves(start, "d3e2 f1f8 a8f8 e6g8 f8g8 h6f7"));
        CHECK(s.mateIn == 3 && s.mateMotif == Motif::SMOTHERED_MATE);
        CHECK_TEXT(s.sentence("White"), "White mates in 3 (a smothered mate): 27. Qg8+ gives up material on purpose.");
    }
    {
        const Board start = position("r4r1k/1pp1NppR/3p4/p3n3/4P3/1PPP2P1/1P1K2P1/3R4 b - - 0 22");
        CHECK_TEXT(tell(start, moves(start, "h8h7 d1h1")).sentence("White"), "White mates with 23. Rh1# (Anastasia's mate).");
    }
    {
        // 25. Re7 takes a rook nobody defends.
        const Board start = position("r6k/pp2r2p/4Rp1Q/3p4/8/1N1P2R1/PqP2bPP/7K b - - 0 24");
        const LineStory s = tell(start, moves(start, "f2g3 e6e7 b2b1 b3c1 b1c1 h6c1"));
        CHECK(!s.empty() && s.named.size() >= 1 && s.named[0].motif == Motif::HANGING_PIECE);
        CHECK(s.how.size() >= 1 && s.how[0] == "25. Rxe7 takes the rook on e7, which was left undefended");
    }
    // A line that wins nothing gets no story: the names were only measured on
    // lines that win something.
    {
        const Board start;
        const LineStory s = tell(start, moves(start, "e2e4 e7e5"));
        CHECK(s.empty() && s.sentence("Black").empty());
    }

    if (failures == 0) std::printf("all checks passed\n");
    return failures == 0 ? 0 : 1;
}
