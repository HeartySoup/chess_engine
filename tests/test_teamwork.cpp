// Tests for plans in which several pieces work together (teamwork.h). The games
// and lines are given, so nothing here depends on what an engine finds. Prints
// "all checks passed", or each check that failed.
//
// How often they are right is measured by tools/team_check, not here.

#include <cstdio>
#include <string>
#include <vector>

#include "bitboard.h"
#include "dream.h"
#include "movegen.h"
#include "notation.h"
#include "teamwork.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)
#define SAME(a, b) do { const std::string x = (a), y = (b); if (x != y) { std::printf("FAIL line %d: \"%s\" instead of \"%s\"\n", __LINE__, x.c_str(), y.c_str()); ++failures; } } while (0)

static Board position(const std::string& fen) {
    Board b;
    if (!b.set_fen(fen)) { std::printf("FAIL: bad position %s\n", fen.c_str()); ++failures; }
    return b;
}
static std::vector<Move> moves_of(Board b, const std::vector<const char*>& names) {
    std::vector<Move> all;
    std::string error;
    for (const char* n : names) { all.push_back(parse_san(b, n, error)); CHECK(!all.back().is_null()); b.make_move(all.back()); }
    return all;
}
using Games = std::vector<std::vector<Move>>;

int main() {
    init_attack_tables();
    // A knight that several moves drive away together.
    const Board knight = position("rnq2rk1/pp1bb1pp/2pp4/5p2/2PPP1n1/1PN3PN/P3P1BP/R1BQ1RK1 w - - 1 13");
    const std::vector<Move> line = moves_of(knight, {"exf5", "Rxf5", "Nf4", "Rf7", "e4", "Nf6", "h3", "g5", "Nd3"});
    // Two rooks down, with an attack.
    const Board attack = position("r2q3k/ppn3pp/2p5/3P3Q/2Pb1Nb1/PPNB1KP1/1B5P/6r1 w - - 1 30");
    const std::vector<Move> back = moves_of(attack, {"Kxg4", "g6", "Bxg6", "Qg8", "dxc6", "Ne8", "Qxh7+", "Qxh7", "Bxh7", "Kxh7", "cxb7", "Rb8"});

    // ---- How soon do two pieces meet? ----
    {
        CHECK(meet_in(knight, C1, B8) == 2);  // the far-off trade that was once the whole plan
        CHECK(meet_in(knight, G2, B8) == 2);
        CHECK(meet_in(position("4k3/8/8/8/3n4/8/8/2B1K3 w - - 0 1"), C1, D4) == 1);
        CHECK(meet_in(position("4k3/8/8/4n3/8/8/1B6/4K3 w - - 0 1"), B2, E5) == 0);
    }
    // ---- What every game brings ----
    {
        const std::vector<Aim> aims = find_aims(knight, Games(4, line));
        CHECK(aims.size() == 1);
        if (!aims.empty()) { CHECK(aims[0].kind == Aim::DRIVES_OFF); CHECK(aims[0].at == G4); CHECK(aims[0].soonest <= SOON + 1); }
        CHECK(brings(knight, line, {Aim::DRIVES_OFF, G4}));
        CHECK(!brings(knight, moves_of(knight, {"exf5", "Rxf5", "Nf4", "Rf7"}), {Aim::DRIVES_OFF, G4}));
        CHECK(find_aims(knight, Games(2, line)).empty());  // two games say too little
        // One game of three where it stays: not sure enough. One of four is.
        const std::vector<Move> stays = moves_of(knight, {"exf5", "Rxf5", "Nf4", "Rf7", "Bb2", "Na6", "Qd2", "Qc7"});
        CHECK(find_aims(knight, {line, line, stays}).empty());
        CHECK(find_aims(knight, {line, line, line, stays}).size() == 1);
        // It has to come soon: only after five quiet moves, it isn't told.
        const std::vector<Move> late = moves_of(knight, {"exf5", "Rxf5", "Nf4", "Rf7", "Bb2", "Na6", "Qd2", "Qc7", "h3", "Nf6"});
        CHECK(find_aims(knight, Games(4, late)).empty());
        // A queen that is traded isn't won, even if something else is.
        const Board queens = position("3qk2n/8/8/8/8/8/3Q4/4K2R w - - 0 1");
        const std::vector<Move> trade = moves_of(queens, {"Qxd8+", "Kxd8", "Rxh8+", "Ke7"});
        CHECK(!brings(queens, trade, {Aim::WINS_PIECE, D8}));
        CHECK(brings(queens, trade, {Aim::WINS_PIECE, H8}));
        for (const Aim& a : find_aims(attack, Games(3, back))) CHECK(a.at == G4 || a.kind == Aim::WINS_PAWN);
    }
    // ---- And against every good answer? ----
    {
        const std::vector<Aim> aims = find_aims(knight, Games(4, line));
        const std::vector<Move> stays = moves_of(knight, {"exf5", "Rxf5", "Nf4", "Rf7", "Bb2", "Na6", "Qd2", "Qc7"});
        CHECK(holding(knight, aims, {line, line}).size() == 1);
        CHECK(holding(knight, aims, {line, stays}).empty());
        CHECK(holding(knight, aims, {}).empty());
        // Only the good answers count, and the best move comes first in each.
        const auto lines = [&](int cp, const std::vector<Move>& all) { PlanLine l; l.score.cp = cp; l.moves = {all.begin() + 1, all.end()}; return l; };
        const std::vector<std::vector<Move>> good = good_answers({line[0]}, {lines(-160, line), lines(-170, stays), lines(-600, stays)});
        CHECK(good.size() == 2);
        if (good.size() == 2) { CHECK(good[0] == line); CHECK(good[1] == stays); }
        CHECK(good_answers({line[0]}, {}).empty());
    }
    // ---- One target, several pieces ----
    {
        const auto plan = team_plan(knight, line, find_aims(knight, Games(4, line)));
        CHECK(plan.has_value());
        if (plan) {
            SAME(plan->goal, "Drive the knight on g4 away.");
            SAME(plan->why, "It's the only piece Black has that is aimed at your king.");
            SAME(plan->together, "**13. exf5** takes the pawn on f5, which protected it, **14. Nf4** makes room for the pawn on h2: on h3 it attacks the knight, and **15. e4** opens the line from the queen on d1 to it.");
            CHECK(plan->moves.size() == 3);
            CHECK(plan->squares & square_bb(G4));
        }
        // The line that is told has to do it.
        CHECK(!team_plan(knight, moves_of(knight, {"exf5", "Rxf5", "Nf4", "Rf7"}), find_aims(knight, Games(4, line))));
        CHECK(!team_plan(knight, {}, find_aims(knight, Games(4, line))));
    }
    // ---- Several targets, one after the other ----
    {
        const auto plan = team_plan(attack, back, find_aims(attack, Games(3, back)));
        CHECK(plan.has_value());
        if (plan) {
            CHECK(plan->goal.rfind("Win your material back, one thing after another: ", 0) == 0);
            CHECK(plan->why.find("behind in material") != std::string::npos);
            CHECK(plan->together.rfind("**30. Kxg4** takes the bishop on g4", 0) == 0);
            CHECK(plan->together.find("the pawn on h7 can't take back, because it's pinned to the king") != std::string::npos);
            CHECK(plan->aims.size() >= 2);
        }
    }
    // ---- Who isn't playing yet ----
    {
        CHECK(asleep(position("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"), WHITE) == (square_bb(A1) | square_bb(B1) | square_bb(C1) | square_bb(F1) | square_bb(G1) | square_bb(H1)));
        CHECK(asleep(knight, WHITE) == (square_bb(A1) | square_bb(C1)));
        CHECK(asleep(knight, BLACK) == (square_bb(A8) | square_bb(B8)));
        CHECK(!asleep(position("4k3/8/8/8/8/8/8/R3K3 w - - 0 1"), WHITE));  // its file is open

        Sleepers s;
        s.side = BLACK, s.woken = {{A8, D8}, {B8, D7}}, s.moves = 3, s.gain = 150, s.points = 0.1;
        CHECK(matters(s));
        // As many in play on both sides: then it isn't said that there are more.
        CHECK(sleepers_text(knight, s, WHITE, 0).find("at the moment") == std::string::npos);
        CHECK(sleepers_text(knight, s, WHITE, 0).rfind("Black's knight on b8 and rook on a8 aren't playing yet", 0) == 0 || sleepers_text(knight, s, WHITE, 0).rfind("Black's rook on a8 and knight on b8 aren't playing yet", 0) == 0);
        const Board ahead = position("rnbqkbnr/pppp1ppp/8/4p3/2B1P3/2N2N2/PPPP1PPP/R1BQ1RK1 w kq - 0 1");
        Sleepers home;
        home.side = BLACK, home.woken = {{B8, C6}, {G8, F6}}, home.moves = 2, home.gain = 150, home.points = 0.1;
        CHECK(sleepers_text(ahead, home, WHITE, 100).find("of your pieces are in play against one of Black's") != std::string::npos);
        home.gain = Waker::WORTH - 1; CHECK(!matters(home));

        SAME(joining_text(ahead, moves_of(ahead, {"d4", "exd4", "Bg5", "Be7"}), square_bb(C1) | square_bb(A1)), "**2. Bg5** brings the bishop on c1 out.");
        SAME(joining_text(ahead, moves_of(ahead, {"d4", "exd4"}), square_bb(C1)), "");
        const Board castles = position("4k3/pppppppp/8/8/8/8/PPPPPPPP/4K2R w K - 0 1");
        SAME(joining_text(castles, moves_of(castles, {"O-O"}), square_bb(H1)), "**1. O-O** brings the rook on h1 out.");
    }
    // ---- The questions to the engine: a stand-in that only likes black's knight on c6 ----
    {
        const Board b = position("rnbqkbnr/pppp1ppp/8/4p3/2B1P3/2N2N2/PPPP1PPP/R1BQ1RK1 w kq - 0 1");
        for (const int likes : {200, 20}) {
            Waker w(b);
            int looks = 0;
            while (!w.done() && ++looks < 5000) {
                PlanLine l;
                l.score.cp = (w.position().pieces(BLACK, KNIGHT) & square_bb(C6)) ? 100 - likes : 100;
                w.answer({l});
                CHECK(w.progress() >= 0 && w.progress() <= 1);
            }
            CHECK(w.done());
            CHECK(w.theirs().has_value() == (likes == 200));
            CHECK(!w.ours());
        }
        CHECK(Waker(position("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1")).done());  // it's over
    }
    // ---- Do the moves go at the king? ----
    {
        const Board b = position("6k1/5ppp/8/8/8/3B4/5PPP/3QR1K1 w - - 0 1");
        CHECK(king_share(b, {moves_of(b, {"Bxh7+", "Kh8", "Qh5", "g6"})}) == 1);
        CHECK(king_share(b, {moves_of(b, {"f3", "f6", "g3", "g6"})}) == 0);
        CHECK(king_share(b, {}) == 0);
    }
    if (failures) std::printf("%d checks failed\n", failures);
    else std::printf("all checks passed\n");
    return failures != 0;
}
