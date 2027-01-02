// Tests for what can be told when there's no plan of your own: what the other side is after in
// the long run, and what the best line does about it (their_plan.h), and what comes in every
// game anyway (sure_things.h). Prints "all checks passed", or each check that failed.
//
// How often that is right was measured with Stockfish: see the headers.

#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "bitboard.h"
#include "line_words.h"
#include "notation.h"
#include "sure_things.h"
#include "their_plan.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)
#define SAME(a, b) do { const std::string x = (a), y = (b); if (x != y) { std::printf("FAIL line %d:\n  is        %s\n  should be %s\n", __LINE__, x.c_str(), y.c_str()); ++failures; } } while (0)

static Board position(const std::string& fen) {
    Board b;
    if (!b.set_fen(fen)) { std::printf("FAIL: bad position %s\n", fen.c_str()); ++failures; }
    return b;
}
static std::vector<Move> moves(const Board& start, const std::string& text) {
    std::vector<Move> line;
    Board b = start;
    std::istringstream words(text);
    std::string error;
    for (std::string w; words >> w;) {
        const Move m = parse_san(b, w, error);
        if (m.is_null()) { std::printf("FAIL: %s isn't a move in %s\n", w.c_str(), b.fen().c_str()); ++failures; break; }
        line.push_back(m), b.make_move(m);
    }
    return line;
}
// All the games go like the line.
static std::optional<TheirPlan> plan_of(const std::string& fen, const std::string& text) {
    const Board b = position(fen);
    const std::vector<Move> line = moves(b, text);
    return their_plan(b, std::vector<std::vector<Move>>(6, line), std::vector<std::vector<Move>>(6, line), line);
}

static const char* const HALF = "r1b1k2r/ppppqp1p/2n1pb1B/8/3P4/2PB1N2/PP3PPP/R2QK2R b KQkq - 3 11";
static const char* const HALF_LINE = "d5 O-O Bd7 a4 O-O-O Re1 Na5 Ne5 Bxe5 dxe5 Nc4 Bxc4 dxc4 Qh5";
static void test_files() {
    const auto half = plan_of(HALF, HALF_LINE);
    CHECK(half.has_value());
    if (half) {
        SAME(half->wants, "White wants to press on the half-open e-file (**14. Re1**): there's no pawn of its own in the way, so its rook looks at your pawn on e6.");
        CHECK(half->when == 5);
    }
    // You get a rook there yourself, before them or after them? Then it's not that much of a plan.
    CHECK(!plan_of("2kr2nr/ppp2ppp/2n5/3q4/3P2b1/2P2N2/P3BPPP/R1BQK2R w KQ - 3 10", "O-O Nf6 Re1 Rhe8 Be3 Ne4 Qc2 Qa5 Rac1 Kb8 h3 Bh5 Qb3 Bxf3 Bxf3 Qf5"));
    CHECK(!plan_of("r1bq1rk1/pp1n1ppp/3b4/3P4/1pP1n3/5NP1/PB3PBP/RN1QK2R w KQ - 0 11", "O-O Re8 Re1 Ndc5 Bd4 Bd7 Nfd2 Nf6 Rxe8+ Qxe8 Nf3 Qe7 Nbd2 Re8 Qc2 Qd8 h3"));
}

static void test_pawns() {
    // (The rook attacks it before it starts.)
    CHECK(!plan_of("4r3/R2Rnkpp/1p3p2/4p3/1r2P3/5N1P/4KPP1/8 w - - 2 26", "Nd2 h6 Rab7 Ke6 Kd3 b5 Kc3 Ra4 Nb3 Ra2 Nc5+ Kf7 Nd3 Re2 Kb4 Rxe4+ Kxb5"));
    const auto free = plan_of("3N4/5pkp/6p1/4p3/P1p5/2P2P2/1P3P2/1K6 b - - 0 31", "h5 Nc6 f6 a5 h4 a6 h3 a7 h2 a8=Q h1=Q+ Ka2 Qxf3");
    CHECK(free.has_value());
    if (free) SAME(free->wants, "White wants to push the passed pawn on a4 (**33. a5**): no pawn of yours can stop it any more, so your pieces have to.");
    const auto weak = plan_of("r4rk1/pp4pp/1q1p1p2/3P4/1P1p1PPb/P2Q3P/2P5/R1B2RK1 w - - 1 19", "Bb2 Qc7 Bxd4 Rfc8 Kg2 b6 Bf2 a6");
    if (weak) SAME(weak->wants, "Black wants to go for your pawn on c2 (**19... Qc7**): no other pawn can protect it, so your pieces have to.");
    CHECK(weak.has_value());
}

// A plan that the line doesn't carry out isn't told, and neither is one without games.
static void test_nothing() {
    const Board b = position(HALF);
    const std::vector<Move> game = moves(b, HALF_LINE), line = moves(b, "d5 O-O Bd7 a4 O-O-O b4 Rhg8 a5");
    CHECK(!their_plan(b, std::vector<std::vector<Move>>(6, game), std::vector<std::vector<Move>>(6, game), line));
    CHECK(!their_plan(b, {}, {}, line));
    CHECK(!their_plan(b, std::vector<std::vector<Move>>(6, game), std::vector<std::vector<Move>>(6, game), {}));
}

// The pawns may look different once everything is settled: then it isn't told.
static void test_later() {
    const Board start = position(HALF);
    const auto plan = plan_of(HALF, HALF_LINE);
    CHECK(plan.has_value());
    if (!plan) return;
    CHECK(still_true(*plan, start, position("r1b1k2r/ppppqp1p/4pb1B/4n3/3P4/2PB1N2/PP3PPP/R2QK2R b KQkq - 0 11")));
    CHECK(!still_true(*plan, start, position("r1b1k2r/ppppqp1p/2n1pb1B/8/3P4/2PBPN2/PP3PPP/R2QK2R b KQkq - 0 11")));
}

static std::vector<SureThing> sure_of(const std::string& fen, const std::string& text, const std::string& other = "", std::size_t from = 2) {
    const Board b = position(fen);
    const std::vector<Move> line = moves(b, text);
    std::vector<std::vector<Move>> games(WholePlan::GAMES, line);
    if (!other.empty()) games.back() = moves(b, other);
    return sure_things(read_games(b, games), line, from);
}
static void test_sure_things() {
    const std::string queens = "3r2k1/pp3ppp/4p3/q2p4/4P3/8/PP1Q1PPP/3R2K1 w - - 0 20", line = "h3 h6 exd5 Qxd2 Rxd2 exd5 Rd3 Kf8";
    SAME(sure_text(sure_of(queens, line)), "the queens come off (**22. Rxd2**)");
    // Not what is over by then, and not what one of the games does without.
    SAME(sure_text(sure_of(queens, line, "", 5)), "");
    SAME(sure_text(sure_of(queens, line, "h3 h6 Qe3 b6 e5 Rc8")), "");
    // (The pawns that are traded on d5 on the way are won by nobody, and a file that opens by itself isn't sure enough.)
    // A pawn that falls.
    SAME(sure_text(sure_of("r4rk1/pp4pp/1q1p1p2/3P4/1P1p1PPb/P2Q3P/2P5/R1B2RK1 w - - 1 19", "Bb2 Qc7 Bxd4 Rfc8 Rac1 a6 Kg2 h6")), "you win the pawn on d4 (**20. Bxd4**)");
    // The pawn in front of the king is one thing, not two.
    SAME(sure_text(sure_of("r4rk1/pp3pp1/2n4p/q7/8/3Q4/PP3PPP/2B1R1K1 w - - 0 20", "h3 Rad8 Bxh6 Rfe8 Bd2 Qb6")), "you win the pawn on h6, right in front of Black's king (**21. Bxh6**)");
    // And a pawn that was the last one on its file.
    const auto file = sure_of("r4rk1/p4ppp/8/q7/2p5/1B6/PP3PPP/3Q1RK1 w - - 0 20", "h3 h6 Bxc4 Rac8 b3 Qb4");
    SAME(sure_text(file), "you win the pawn on c4, which opens the c-file (**21. Bxc4**)");
    CHECK(file.size() == 1 && file[0].opens);
}

int main() {
    init_attack_tables();
    test_files();
    test_pawns();
    test_nothing();
    test_later();
    test_sure_things();
    if (!failures) std::printf("all checks passed\n");
    return failures ? 1 : 0;
}
