// Tests for what is said about a king (king_view.h). Prints "all checks passed",
// or each check that failed.
//
// Whether the named square matters is measured by tools/king_check, not here.

#include <cstdio>
#include <string>

#include "bitboard.h"
#include "king_view.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)
#define SAME(a, b) do { const std::string x = (a), y = (b); if (x != y) { std::printf("FAIL line %d: \"%s\" instead of \"%s\"\n", __LINE__, x.c_str(), y.c_str()); ++failures; } } while (0)

static Board position(const char* fen) {
    Board b;
    if (!b.set_fen(fen)) { std::printf("FAIL: bad position %s\n", fen); ++failures; }
    return b;
}
static Square at(const char* s) { return square_from_string(s); }

int main() {
    init_attack_tables();
    // Two attackers, and nobody but the king.
    {
        const Board b = position("rnbq1rk1/pp4p1/2p1p2p/3p2N1/2PP1p1P/3BP1b1/PP6/RNBQ1RK1 w - - 0 13");
        const KingView v = king_view(b, BLACK);
        CHECK(v.weight >= KingView::ENOUGH); CHECK(v.spot == at("h7")); CHECK(!v.guards);
        SAME(v.name(), "Black's exposed king on g8");
        SAME(attack_plan(b, v), "h7 is where to break in: the bishop on d3 and the knight on g5 attack h7, and only the king protects it");
        CHECK(defence_plan(b, v).rfind("watch h7: ", 0) == 0); CHECK(defence_plan(b, v).find("Trading queens") != std::string::npos);
    }
    // One other piece holds it.
    {
        const Board b = position("2k4r/1pp2p2/p2p3q/4n2r/4P3/1BP2P2/PP2RQ1P/6RK b - - 8 26");
        const KingView v = king_view(b, WHITE);
        CHECK(v.spot == at("h2")); CHECK(v.guards == square_bb(at("f2")));
        CHECK(attack_plan(b, v).find("That queen holds it together") != std::string::npos);
    }
    // In front of its own pawns.
    {
        const KingView v = king_view(position("r6r/6k1/3p1p2/p3p1p1/PpPnP1K1/1P3P1P/3N4/R6R b - - 1 30"), WHITE);
        CHECK(v.place == KingView::OUT); SAME(v.name(), "White's king out in the open on g4");
    }
    // In the middle: what is in the way of castling?
    {
        const Board b = position("rnbqkb1r/ppp2ppp/5n2/8/8/5N2/PPP2PPP/RNBQR1K1 b kq - 0 8");
        const KingView v = king_view(b, BLACK);
        CHECK(v.place == KingView::MIDDLE); SAME(v.castling, "the bishop on f8 is still in the way of castling");
        SAME(v.cover, "the rook on e1 looks straight at it down the open e-file");
        CHECK(defence_plan(b, v).rfind("get castled: the bishop on f8", 0) == 0);
        // A queen on a6 covers f1.
        SAME(king_view(position("r3k2r/pp2ppbp/q1n3p1/2p5/3P4/2P1PNP1/PB3PBP/R2QK2R w KQkq - 0 11"), WHITE).castling, "the queen on a6 covers f1, so it can't castle short right now");
        SAME(king_view(position("r3k2r/pp2ppbp/q1n3p1/2p5/3P4/2P1PNP1/PB3PBP/R2QK2R w Qkq - 0 11"), WHITE).castling, "the queen on d1 is still in the way of castling long");
    }
    // Who looks where: next to the king, or at what stands in front of it.
    SAME(king_view(position("r7/3r3k/2R3p1/N1p2pP1/4p3/P1Q1Pn2/1PP1bP2/2K1B3 w - - 3 29"), WHITE).cover, "the rook on d7 looks down the open d-file at d1 and d2, right next to it");
    SAME(king_view(position("5r1r/6kn/p2q2nR/1ppp4/5PQ1/2P1P3/PP1NBP2/2K4R b - - 2 27"), BLACK).cover, "the queen on g4 stands against it on the open g-file, with only the knight on g6 in between");
    // Behind its pawns, with nothing near: not worth a word.
    CHECK(king_view(position("r1bq1rk1/pppp1ppp/2n2n2/4p3/4P3/2N2N2/PPPP1PPP/R1BQ1RK1 w - - 0 8"), BLACK).weight < KingView::ENOUGH);
    // Hardly any pieces left: a king in the middle of the board is fine then.
    CHECK(king_view(position("8/8/4k3/8/3K4/8/5R2/8 w - - 0 50"), BLACK).weight == 0);
    // A pinned pawn guards nothing.
    {
        const Board b = position("6k1/5p2/8/8/8/1B3R2/8/3Q2K1 w - - 0 1");
        const KingView v = king_view(b, BLACK);
        CHECK(!(v.guards & square_bb(at("f7"))));
    }
    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures ? 1 : 0;
}
