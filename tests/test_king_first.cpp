// Tests for three small parts of the longer plan: the king that has to get to safety before
// extra material wins (king_first.h), a knight on its way to a strong square (trip.h), and
// moves that only look like a plan (only_saves in plan_why.h). Prints "all checks passed", or
// each check that failed.
//
// How often the plans are right was measured with Stockfish: see the headers.

#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

#include "bitboard.h"
#include "king_first.h"
#include "line_words.h"
#include "notation.h"
#include "plan_why.h"
#include "trip.h"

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
static bool has(const std::string& text, const char* words) { return text.find(words) != std::string::npos; }

int main() {
    init_attack_tables();

    // ---- The king comes first ----
    // heartysoup against Zprinc1104, move 17: a knight up, and the king stands on d1.
    const Board open = position("r1b2rk1/p4ppp/2p5/8/1P6/P1B3P1/4P2P/R2K2NR w - - 0 17");
    const std::vector<Move> walk = moves(open, "Ke1 Re8 Kf2 Be6 Nf3 Bd5 Rac1 h6 e3");
    {
        const auto k = king_first(open, walk);
        CHECK(k);
        if (k) {
            SAME(k->goal, "Get your king to safety first. **17. Ke1** and **18. Kf2** bring it to f2, where the pawns on e2 and g3 cover it.");
            SAME(k->why, "You're up a knight. What can still go wrong is your king: on d1 it has no pawn in front of it on the c-file and the d-file, it can't castle any more, and Black still has two rooks and a bishop to go after it.");
            SAME(k->then, "Once it's safe, the other pieces join in: **19. Nf3** and **20. Rac1**.");
            CHECK(k->moves.size() == 3);
        }
        CHECK((bare_files(open, WHITE) == std::vector<int>{2, 3}));
        CHECK(bare_files(open, BLACK).empty());
        // Not if the line does something else with its time,
        CHECK(!king_first(open, moves(open, "Nf3 Re8 Rf1 Bh3 Rf2 Rad8+ Bd4 h6 Nd2")));
        // nor if nobody is ahead,
        CHECK(!king_first(position("r1b2rk1/p4ppp/2p5/8/1P6/P1B3P1/4P2P/R2K3R w - - 0 17"), moves(position("r1b2rk1/p4ppp/2p5/8/1P6/P1B3P1/4P2P/R2K3R w - - 0 17"), "Ke1 Re8 Kf2 Be6")));
        // nor with too few pieces left to go after it.
        CHECK(!king_first(position("r5k1/p4ppp/2p5/8/1P6/P1B3P1/4P2P/R2K2NR w - - 0 17"), moves(position("r5k1/p4ppp/2p5/8/1P6/P1B3P1/4P2P/R2K2NR w - - 0 17"), "Ke1 Re8 Kf2 h6")));
    }
    {
        // Castling does it, too. And if something else comes first, it isn't called the first thing.
        const Board b = position("r1b1k2r/pp2bppp/1qn2n2/2p5/4P3/3P1NP1/P2B1PBP/R2QR1K1 b kq - 0 14");
        const auto now = king_first(b, moves(b, "O-O Bc3 Be6"));
        CHECK(now && has(now->goal, "Get your king to safety first. **14... O-O** does that: there the pawns on f7, g7 and h7 cover it."));
        CHECK(now && !has(now->why, "can't castle"));
        const auto later = king_first(b, moves(b, "Be6 Bc3 O-O"));
        CHECK(later && has(later->goal, "Get your king to safety next."));
    }

    // ---- On the way to a strong square ----
    // Move 23 of the same game. The knight goes back to come to c5, where no pawn can reach it.
    const Board trap = position("4r1k1/p3rppp/2p5/3b4/1P6/P1B1PNP1/5K1P/3RR3 w - - 0 23");
    const std::vector<Move> best = moves(trap, "Ne5 h6 Nd3 Bb3 Rc1 Bd5 Bd4 f6 Nc5 Bf7 Kg2");
    {
        const auto t = trip_of(trap, best);
        CHECK(t);
        if (t) {
            CHECK(square_to_string(t->to) == "c5" && t->steps.size() == 3);
            SAME(steps_text(trap, best, *t), "**24. Nd3** and **27. Nc5**");
            SAME(arrived_text(trap, best, *t), "no pawn of Black's can ever chase it away");
            CHECK(trips_in(*t, {best, moves(trap, "Nd2 h6 Ne4 Bxe4"), moves(trap, "Nd2 h6 Ne4 Re6 Nc5")}) == 2);
        }
        CHECK(!trip_of(trap, moves(trap, "Ne5 h6 Nd3 Bb3")));                    // d3 is nothing special
        CHECK(!trip_of(trap, moves(trap, "Ne5 h6 Nxc6 Bxc6")));                  // it takes something
        CHECK(!trip_of(trap, moves(trap, "Nd2 h6 Ne4 Bxe4")));                   // it's taken there
        // With a pawn that can still come to b6 or d6 the square is no home.
        CHECK(!trip_of(position("4r1k1/pp2rppp/2p5/3b4/1P6/P1B1PNP1/5K1P/3RR3 w - - 0 23"), best));
    }

    // ---- A piece more: look for trades ----
    {
        const auto t = look_for_trades(trap, best);
        CHECK(t);
        if (t) SAME(t->text, "Look for trades. You're a knight up, and Black has two rooks and a bishop left: the fewer of them there are, the more your extra knight counts.");
        CHECK(t && t->moves.empty());  // the line has none
        // With one in the line, it's named. And with queens, those first.
        const auto one = look_for_trades(trap, moves(trap, "Rxd5 cxd5 Nd4 Rxe3 Rxe3 Rxe3 Kxe3"));
        CHECK(one && !has(one->text, "**23. Rxd5**"));  // a rook for a bishop isn't an equal trade
        const Board queens = position("r2q1rk1/ppp2ppp/3b4/8/3P4/2NB1N2/PPP2PPP/R2Q1RK1 w - - 0 12");
        const auto q = look_for_trades(queens, moves(queens, "Ne5 Bxe5 dxe5 Qxd3 Qxd3"));
        CHECK(!q);  // two pieces up is another matter
        const Board queen = position("r2q1rk1/ppp2ppp/3b4/8/8/2NB4/PPP2PPP/R2Q1RK1 w - - 0 12");
        const auto first = look_for_trades(queen, moves(queen, "Qg4 Qg5 Qxg5 Be7 Qxe7"));
        CHECK(first && has(first->text, "Look for trades, above all of the queens. You're a knight up, and Black has a queen, two rooks and a bishop left"));
        const auto named = look_for_trades(queen, moves(queen, "Bxh7+ Kxh7 Qxd6 Qxd6"));
        CHECK(named && !has(named->text, "is one."));  // a bishop for a pawn, a queen for a bishop
        const auto bishops = look_for_trades(queen, moves(queen, "Ne4 Be7 Nf6+ Bxf6 Qf3 Qxd3 Qxd3"));
        CHECK(bishops && !bishops->moves.empty() == has(bishops->text, "is one."));
        // Nothing to say with few pieces left, nobody ahead, or the pawns far from equal.
        CHECK(!look_for_trades(position("4r1k1/p4ppp/2p5/3b4/1P6/P1B1PNP1/5K1P/4R3 w - - 0 23"), {}));
        CHECK(!look_for_trades(position("4r1k1/p3rppp/2p5/3b4/1P6/P1B1P1P1/5K1P/3RR3 w - - 0 23"), {}));
        CHECK(!look_for_trades(position("4r1k1/p3rppp/2p5/3b4/8/2B2NP1/5K1P/3RR3 w - - 0 23"), {}));
    }

    // ---- A move that only saves a piece is no plan ----
    {
        CHECK(only_saves(trap, best, 4));    // 25. Rc1: the bishop on b3 attacks the rook on d1
        CHECK(!only_saves(trap, best, 0));
        CHECK(!only_saves(trap, best, 6));
        const Board check = position("4k3/8/8/8/7q/8/8/R3K3 w - - 0 1");
        CHECK(only_saves(check, moves(check, "Kd2"), 0));  // out of a check
    }

    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}
