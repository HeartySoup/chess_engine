// Tests for the patterns that may be the reason for a plan (causes.h). Prints
// "all checks passed", or each check that failed.

#include <cstdio>
#include <set>
#include <string>

#include "bitboard.h"
#include "causes.h"

static int failures = 0;

static std::string listed(Bitboard b) {
    if (b == ~Bitboard{0}) return "yes";
    std::string s;
    while (b) s += (s.empty() ? "" : " ") + square_to_string(pop_lsb(b));
    return s;
}
static Board position(const std::string& fen) {
    Board b;
    if (!b.set_fen(fen)) { std::printf("FAIL: bad position %s\n", fen.c_str()); ++failures; }
    return b;
}
// Where a cause holds: "yes" if it's about the whole board, "" for nowhere.
static std::string where(const std::string& fen, const std::string& key) {
    const Board b = position(fen);
    for (const Cause& c : all_causes()) if (c.key == key) return listed(c.find(Scene(b)));
    return "no such cause";
}
#define CHECK_CAUSE(fen, key, expected) do { const std::string got_ = where(fen, key); if (got_ != (expected)) { \
    std::printf("FAIL line %d, %s:\n  got      %s\n  expected %s\n", __LINE__, key, got_.c_str(), expected); ++failures; } } while (0)

// The same position with the colors swapped (see test_squares.cpp).
static Board swapped(const Board& b) {
    std::string rows[8], row, rights;
    int n = 0;
    const std::string fen = b.fen(), pieces = fen.substr(0, fen.find(' '));
    auto other = [](char ch) { return ch >= 'a' && ch <= 'z' ? char(ch - 32) : ch >= 'A' && ch <= 'Z' ? char(ch + 32) : ch; };
    for (char ch : pieces + "/") {
        if (ch == '/') { rows[n++] = row; row.clear(); continue; }
        row += other(ch);
    }
    std::string turned;
    for (int r = 7; r >= 0; --r) turned += rows[r] + (r ? "/" : "");
    const int have = b.castling_rights();
    if (have & BLACK_OO) rights += "K";
    if (have & BLACK_OOO) rights += "Q";
    if (have & WHITE_OO) rights += "k";
    if (have & WHITE_OOO) rights += "q";
    return position(turned + (b.side_to_move() == WHITE ? " b " : " w ") + (rights.empty() ? "-" : rights) + " - 0 1");
}
static Bitboard upside_down(Bitboard b) {
    Bitboard turned = 0;
    while (b) turned |= square_bb(Square(pop_lsb(b) ^ 56));
    return turned;
}

int main() {
    init_attack_tables();

    // Where things are heading. A king in the endgame: from d4 (and on) it
    // would attack the pawn on d5, which no pawn protects.
    const char* const KINGS = "4k3/5ppp/8/3p4/8/8/5PPP/5K2 w - - 0 1";
    CHECK_CAUSE(KINGS, "your.king.way_to_center", "yes");
    CHECK_CAUSE(KINGS, "your.king.pawn_in_reach", "yes");
    CHECK_CAUSE(KINGS, "your.king_walk.hits_pawn", "d4 c5 e5");
    CHECK_CAUSE(KINGS, "your.king_walk.center", "c3 d3 e3 f3 d4 f4 c5 e5 f5");
    CHECK_CAUSE(KINGS, "your.king_walk.stops_passer", "d1 d2 d3 d4");
    CHECK_CAUSE(KINGS, "their.king_walk.helps_passer", "c4 d4 e4 c5 e5 c6 d6 e6");
    CHECK_CAUSE(KINGS, "your.king.on_edge", "yes");
    CHECK_CAUSE(KINGS, "your.king.left_alone", "yes");
    CHECK_CAUSE(KINGS, "your.king.nothing_to_fear", "yes");
    CHECK_CAUSE("4k3/5ppp/8/8/3r4/8/5PPP/5K2 w - - 0 1", "your.king.way_to_center", "yes");
    CHECK_CAUSE("3rk3/5ppp/8/8/8/8/3r1PPP/6K1 w - - 0 1", "your.king.way_to_center", "");
    CHECK_CAUSE("3rk3/5ppp/8/8/8/8/3r1PPP/6K1 w - - 0 1", "your.king.nothing_to_fear", "");
    // Castled on opposite sides: the pawns on the g- and h-file can run, and
    // the pawn on h6 is something to run at.
    const char* const STORM = "r1bq1rk1/ppp2pp1/2np1n1p/8/8/2N1BP2/PPPQ2PP/2KR1B1R w - - 0 1";
    CHECK_CAUSE(STORM, "your.pawn.runner", "g2 h2 f3");
    CHECK_CAUSE(STORM, "your.pawn.runner_free", "g2 h2 f3");
    CHECK_CAUSE(STORM, "your.pawn.runner_rook", "h2");
    CHECK_CAUSE(STORM, "your.pawn.runner_two_from_hit", "");
    CHECK_CAUSE("r1bq1rk1/ppp2pp1/2np1n1p/8/6P1/2N1BP2/PPPQ3P/2KR1B1R w - - 0 1", "your.pawn.runner_ahead", "g4");
    CHECK_CAUSE(STORM, "their.pawn.hook", "h6");
    CHECK_CAUSE(STORM, "their.king.pawns_moved", "yes");
    // e4-e5 attacks the knight on f6, with the pawn on d4 to protect it.
    const char* const STEP = "r1bqkb1r/ppp1pppp/2n2n2/8/3PP3/8/PPP2PPP/RNBQKBNR w KQkq - 0 1";
    CHECK_CAUSE(STEP, "your.pawn_step.hits_piece", "d5 e5");
    CHECK_CAUSE(STEP, "your.pawn_step.guarded", "a3 b3 c3 f3 g3 h3 d5 e5");
    CHECK_CAUSE(STEP, "your.pawn.can_step_hits_piece", "d4 e4");
    CHECK_CAUSE(STEP, "their.pawn.center_at_home", "e7");
    // Only the b-pawn can guard c5, and only the e-pawn d5, which the pawn on
    // d4 can challenge.
    const char* const GUARDS = "r2q2k1/1p3ppp/4p3/8/2PP4/2N5/5PPP/R2Q2K1 w - - 0 1";
    CHECK_CAUSE(GUARDS, "their.one_guard.any", "c4 d4 e4 c5 d5 e5 c6 e6 f6");
    CHECK_CAUSE(GUARDS, "their.one_guard.can_be_hit", "d4 d5");
    CHECK_CAUSE(GUARDS, "their.one_guard.minor_looks", "e4 d5");
    // If the bishop takes on c6, only the b-pawn takes back.
    const char* const SPANISH = "r1bqkbnr/1ppp1ppp/p1n5/1B2p3/4P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 0 1";
    CHECK_CAUSE("r1bqkbnr/ppp2ppp/2n5/1B2p3/4P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 0 1", "their.only_pawn_takes_back", "c6");
    CHECK_CAUSE(SPANISH, "their.only_pawn_takes_back", "");  // (two pawns can)
    // Queens on d1 and d8 with one pawn, or two, between them.
    CHECK_CAUSE("3qk3/8/8/8/3P4/8/8/3QK3 w - - 0 1", "queens.one_between", "yes");
    CHECK_CAUSE("3qk3/3p4/8/8/3P4/8/8/3QK3 w - - 0 1", "queens.one_between", "");
    CHECK_CAUSE("3qk3/3p4/8/8/3P4/8/8/3QK3 w - - 0 1", "queens.facing", "yes");
    CHECK_CAUSE("4k3/2q5/8/8/8/8/8/3QK3 w - - 0 1", "queens.facing", "");
    CHECK_CAUSE("4k3/2q5/8/8/8/8/8/1K1Q4 w - - 0 1", "your.queens.can_offer", "yes");
    CHECK_CAUSE("4k3/2q5/8/8/8/1P6/8/3QK3 w - - 0 1", "queens.one_between", "");
    // Knights: to the center, or at a bishop.
    CHECK_CAUSE("4k3/8/3b4/8/3P4/2N5/8/4K3 w - - 0 1", "your.knight_can_hit_bishop", "c3");
    CHECK_CAUSE("4k3/8/3b4/5N2/3P4/8/8/4K3 w - - 0 1", "your.knight_takes_bishop", "f5");
    CHECK_CAUSE("4k3/8/3b4/5N2/3P4/8/8/4K3 w - - 0 1", "their.bishop_by_knight", "d6");
    CHECK_CAUSE("4k3/8/8/8/3P4/1N6/8/4K3 w - - 0 1", "your.knight_to.pawn_guards", "c5");
    CHECK_CAUSE("4k3/2p5/8/8/8/5N2/8/4K3 w - - 0 1", "your.knight_to.no_kick", "e5");

    // Names are what the study and the plan know causes by.
    std::set<std::string> keys;
    for (const Cause& c : all_causes()) {
        if (!keys.insert(c.key).second) { std::printf("FAIL: two causes called %s\n", c.key.c_str()); ++failures; }
        if (c.text.find('{') != std::string::npos) { std::printf("FAIL: %s: %s\n", c.key.c_str(), c.text.c_str()); ++failures; }
    }

    // Lines. The bishop on g5 pins the knight to the queen; the one on b5 pins to the king.
    const char* const PINS = "r2qkb1r/ppp2ppp/2np1n2/1B2p1B1/4P3/2N2N2/PPPP1PPP/R2QK2R w KQkq - 0 1";
    CHECK_CAUSE(PINS, "their.pinned_queen.knight", "f6");
    CHECK_CAUSE(PINS, "their.pinned_king.knight", "c6");
    CHECK_CAUSE(PINS, "your.pinned_king.knight", "");
    CHECK_CAUSE(PINS, "their.pieces.has_pin", "yes");
    CHECK_CAUSE(PINS, "your.king.can_castle_now", "yes");
    CHECK_CAUSE(PINS, "their.king.can_castle_now", "");
    CHECK_CAUSE(PINS, "their.bishop_behind_pawns", "");  // e7 is free
    // The queen in front of the rook, on the bishop's line.
    CHECK_CAUSE("6k1/5r2/8/3q4/8/1B6/8/6K1 w - - 0 1", "their.skewered.queen", "d5");
    CHECK_CAUSE("6k1/5q2/4r3/8/8/1B6/8/6K1 w - - 0 1", "their.pinned_queen.rook", "e6");
    // The knight on e4 can move and open the e-file on the king.
    CHECK_CAUSE("4k3/8/8/8/4N3/8/4R3/6K1 w - - 0 1", "your.masks.knight", "e4");
    CHECK_CAUSE("3k4/8/8/8/4N3/8/4R3/6K1 w - - 0 1", "your.masks.knight", "");

    // Loose and hanging: attacked twice and protected once, by equals, is
    // outnumbered but not for free.
    const char* const HANGS = "6k1/8/3p4/4n3/2b5/3N4/1P6/2R3K1 w - - 0 1";
    CHECK_CAUSE(HANGS, "their.loose.bishop", "");         // e5 guards c4
    CHECK_CAUSE(HANGS, "their.hanging.knight", "");       // d6 guards e5
    CHECK_CAUSE(HANGS, "their.attacked.knight", "e5");
    CHECK_CAUSE(HANGS, "their.attacked_guarded_once.bishop", "c4");
    CHECK_CAUSE(HANGS, "your.loose.knight", "d3");
    CHECK_CAUSE(HANGS, "your.hanging.knight", "d3");
    CHECK_CAUSE(HANGS, "their.kickable.bishop", "c4");    // b3
    CHECK_CAUSE(HANGS, "your.pawn.can_kick", "b2");

    // Forks: from c7 the knight attacks king and rook; with a pawn on b6 or a
    // bishop on d8 it would be lost there.
    CHECK_CAUSE("r3k3/8/8/1N6/8/8/8/6K1 w - - 0 1", "your.can_fork.knight", "b5");
    CHECK_CAUSE("r3k3/8/8/1N6/8/8/8/6K1 w - - 0 1", "your.fork_square", "c7");
    CHECK_CAUSE("r2bk3/8/8/1N6/8/8/8/6K1 w - - 0 1", "your.fork_square", "");
    CHECK_CAUSE("6k1/8/8/2n1b3/8/8/3P4/6K1 w - - 0 1", "your.pawn.can_fork", "d2");

    // One safe move.
    CHECK_CAUSE("3qk3/8/5n2/8/7B/8/3P4/2B1K3 w - - 0 1", "your.hits_pinned.bishop", "h4");
    CHECK_CAUSE("3q2k1/8/5n2/8/7B/2NP4/8/6K1 w - - 0 1", "your.can_hit_pinned.knight", "c3");  // e4, which d3 guards
    CHECK_CAUSE("6k1/8/1n6/3p4/8/1R3B2/8/6K1 w - - 0 1", "your.can_take_guard.rook", "");  // it's worth more
    CHECK_CAUSE("6k1/8/1r6/3p4/8/1R3B2/8/6K1 w - - 0 1", "your.can_take_guard.rook", "");  // no guard of d5
    CHECK_CAUSE("6k1/8/3r4/3p4/8/3R1B2/8/6K1 w - - 0 1", "your.can_take_guard.rook", "");  // the pawn is in the way
    CHECK_CAUSE("6k1/8/3r4/3p4/5B2/5B2/8/6K1 w - - 0 1", "your.can_take_guard.bishop", "f4");
    CHECK_CAUSE("6k1/8/8/8/p7/7R/8/6K1 b - - 0 1", "their.can_block_passer.rook", "h3");
    CHECK_CAUSE("3q2k1/8/8/8/8/8/8/3Q2K1 w - - 0 1", "your.pieces.queens_meet", "yes");
    CHECK_CAUSE("3q2k1/8/8/8/8/8/8/Q3K3 w - - 0 1", "your.can_offer_trade.queen", "a1");  // d1, next to the king
    CHECK_CAUSE("3q2k1/8/8/8/8/8/8/Q5K1 w - - 0 1", "your.can_offer_trade.queen", "");      // nothing protects it there

    // Room. The knight on a1 has b3 and c2; the bishop on c1 is behind b2 and d2.
    const char* const SHUT = "6k1/8/8/8/8/8/1P1P4/N1B3K1 w - - 0 1";
    CHECK_CAUSE(SHUT, "your.cramped.knight", "a1");
    CHECK_CAUSE(SHUT, "your.stuck.bishop", "c1");
    CHECK_CAUSE(SHUT, "your.bishop_behind_pawns", "c1");
    CHECK_CAUSE(SHUT, "your.rim_knight", "a1");
    CHECK_CAUSE(SHUT, "your.laziest.bishop", "c1");

    // The Sveshnikov hole on d5: the knight on c3 can go there.
    const char* const HOLE = "r1bqkb1r/5ppp/p1np1n2/1p2p3/4P3/N1N5/PPP2PPP/R1BQKB1R w KQkq - 0 1";
    CHECK_CAUSE(HOLE, "their.hole.outpost", "d5");
    CHECK_CAUSE(HOLE, "their.pawn.weak", "d6");
    CHECK_CAUSE(HOLE, "your.knight_near_outpost", "c3");
    CHECK_CAUSE(HOLE, "your.near_center_hole.knight", "c3");
    CHECK_CAUSE(HOLE, "their.file.half_open_weak", "");
    CHECK_CAUSE(HOLE, "their.hole.before_weak_pawn", "d5");

    // Pawns. c4 hits d5, the base of the chain is d5 too (it guards e4).
    const char* const FRENCH = "4k3/pp3ppp/4p3/2ppP3/3P4/2P5/PP3PPP/4K3 b - - 0 1";
    CHECK_CAUSE(FRENCH, "your.pawn.tension", "c5");
    CHECK_CAUSE(FRENCH, "your.pawn.can_take_pawn", "c5");
    CHECK_CAUSE(FRENCH, "your.pawn.lever", "f7");         // f6 hits e5
    CHECK_CAUSE(FRENCH, "their.pawn.challenged", "e5");
    CHECK_CAUSE(FRENCH, "your.pawn.fixed", "d5 e6");
    CHECK_CAUSE(FRENCH, "center.closed", "yes");
    CHECK_CAUSE(FRENCH, "their.center.pawn_on_fifth", "yes");
    // Passed pawns: the king is outside the square of a5's way to a8.
    const char* const RACE = "8/8/8/P5k1/8/8/6K1/8 w - - 0 1";
    CHECK_CAUSE(RACE, "your.pawn.passed_unstoppable", "a5");
    CHECK_CAUSE("8/8/8/P3k3/8/8/6K1/8 b - - 0 1", "their.pawn.passed_unstoppable", "");
    CHECK_CAUSE(RACE, "your.pawn.passed_outside", "a5");
    CHECK_CAUSE(RACE, "your.before_passer", "a6");
    CHECK_CAUSE("6k1/1p6/8/PP6/8/8/8/6K1 w - - 0 1", "your.pawn.candidate", "a5");
    CHECK_CAUSE("6k1/pp6/8/PPP5/8/8/8/6K1 w - - 0 1", "your.pawn.majority", "a5 b5 c5");

    // Files and rooks.
    const char* const FILES = "3r2k1/pp3ppp/8/8/8/8/PPP2PPP/R4RK1 w - - 0 1";
    CHECK_CAUSE(FILES, "file.open", "d1 e1 d2 e2 d3 e3 d4 e4 d5 e5 d6 e6 d7 e7 d8 e8");
    CHECK_CAUSE(FILES, "file.open_empty", "e1 e2 e3 e4 e5 e6 e7 e8");
    CHECK_CAUSE(FILES, "your.rook_can_take_free_open", "a1 f1");
    CHECK_CAUSE(FILES, "your.rooks.connected", "yes");
    CHECK_CAUSE(FILES, "their.rook_on_open", "d8");
    CHECK_CAUSE(FILES, "your.king.back_rank", "yes");
    CHECK_CAUSE(FILES, "your.king.back_rank_bare", "");
    CHECK_CAUSE("3r2k1/pp3ppp/8/8/8/7P/PPP2PP1/R4RK1 w - - 0 1", "your.king.back_rank", "");  // h2
    CHECK_CAUSE("8/8/8/8/5k2/8/8/R3K3 b - - 0 1", "your.king.cut_off", "");
    CHECK_CAUSE("8/8/8/8/5k2/8/4R3/4K3 b - - 0 1", "your.king.cut_off", "yes");

    // The king in the middle, facing a rook.
    const char* const CENTER = "r1bqkb1r/pppp1ppp/2n2n2/8/8/2N2N2/PPPP1PPP/R1BQRBK1 b kq - 0 1";
    CHECK_CAUSE(CENTER, "your.king.center_open", "yes");
    CHECK_CAUSE(CENTER, "your.king.center_facing_heavy", "yes");
    CHECK_CAUSE(CENTER, "their.king.can_castle", "");
    CHECK_CAUSE(CENTER, "your.king.in_check", "yes");

    // Material.
    CHECK_CAUSE("6k1/1b6/8/8/8/8/2B5/6K1 w - - 0 1", "material.opposite_bishops", "");
    CHECK_CAUSE("6k1/2b5/8/8/8/8/2B5/6K1 w - - 0 1", "material.opposite_bishops", "yes");
    CHECK_CAUSE("6k1/2b5/8/8/8/8/2R5/6K1 w - - 0 1", "your.material.exchange_up", "yes");
    CHECK_CAUSE("6k1/2b5/8/8/8/8/2R5/6K1 b - - 0 1", "their.material.exchange_up", "yes");

    // What could happen next: weak pawns, queen trades, the bishop pair.
    // d5 is isolated: attacked by the rook and the bishop, protected by the knight and the rook.
    const char* const ISOLATED = "3r2k1/pp3ppp/5n2/3p4/8/4PB2/PP2NPPP/3R2K1 w - - 0 1";
    CHECK_CAUSE(ISOLATED, "their.pawn.weak_just_held", "d5");
    CHECK_CAUSE(ISOLATED, "their.pawn.weak_one_more", "d5");      // Nc3 or Nf4
    CHECK_CAUSE(ISOLATED, "their.pawn.weak_outnumbered", "");
    CHECK_CAUSE(ISOLATED, "their.pawn.weak_only_big_guards", "");
    CHECK_CAUSE("3r2k1/pp3ppp/8/3p4/8/4PB2/PP2NPPP/3R2K1 w - - 0 1", "their.pawn.weak_outnumbered", "d5");
    CHECK_CAUSE("3r2k1/pp3ppp/8/3p4/8/4PB2/PP2NPPP/3R2K1 w - - 0 1", "their.pawn.weak_only_big_guards", "d5");
    // Only the pawns on d4 and d5, which can take c4 and be taken, stand between the queens.
    CHECK_CAUSE("3qk3/8/8/3p4/2P5/8/8/3QK3 w - - 0 1", "your.queens.line_opens", "yes");
    CHECK_CAUSE("3qk3/8/8/3p4/8/8/8/3QK3 w - - 0 1", "your.queens.offer_guarded", "");
    // The bishop on g4 looks at the knight on f3, and h3 asks it what it wants.
    const char* const PIN = "r2qkbnr/ppp2ppp/2np4/4p3/2B1P1b1/5N2/PPPP1PPP/RNBQ1RK1 w kq - 0 1";
    CHECK_CAUSE(PIN, "their.bishop.on_knight", "g4");
    CHECK_CAUSE(PIN, "their.bishop.pins_knight", "g4");
    CHECK_CAUSE(PIN, "their.bishop.pawn_can_ask", "g4");
    CHECK_CAUSE(PIN, "their.bishop.asked_on_knight", "g4");
    CHECK_CAUSE("6k1/8/8/8/N7/8/8/R5K1 w - - 0 1", "your.on_rim.knight", "a4");

    // With the colors swapped, everything is the same upside down.
    const char* const ANY[] = {PINS, HANGS, HOLE, FRENCH, FILES, CENTER,
        "r1bq1rk1/pp2ppbp/2np1np1/8/3NP3/2N1BP2/PPPQ2PP/R3KB1R w KQ - 0 1", "2rq1rk1/pb1nbppp/1p2pn2/2pp4/2PP4/1PNBPN2/PB2QPPP/2R2RK1 b - - 0 1",
        "r6r/1pNk1ppp/2np4/b3p3/4P1b1/N1Q5/P4PPP/R3KB1R w KQ - 0 1", "8/5pk1/1p2p1p1/p2pP2p/P2P1P1P/1P2K1P1/8/8 w - - 0 1", "1rb2rk1/q5P1/4p2p/3p3p/3P1P2/2P5/2QK3P/3R2R1 b - - 0 1",
        "8/1r3pk1/4p1p1/P2pP2p/3R1P1P/6P1/5K2/8 w - - 0 1", "r2q1rk1/pp1b1ppp/2n1pn2/3p4/1bPP4/2NBPN2/PP3PPP/R1BQ1RK1 w - - 0 1"};
    for (const char* fen : ANY) {
        const Board b = position(fen), turned = swapped(b);
        const Scene one(b), two(turned);
        for (const Cause& c : all_causes()) {
            const Bitboard here = c.find(one), there = c.find(two);
            if (upside_down(here) == there) continue;
            std::printf("FAIL %s, %s: %s, but with colors swapped %s\n", fen, c.key.c_str(), listed(here).c_str(), listed(there).c_str());
            ++failures;
        }
    }

    if (!failures) std::printf("all checks passed\n");
    return failures != 0;
}
