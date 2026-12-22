// Tests for what happens in a line (events.h). Prints "all checks passed", or
// each check that failed.

#include <cstdio>
#include <sstream>
#include <string>

#include "bitboard.h"
#include "events.h"
#include "notation.h"

static int failures = 0;

static std::string listed(Bitboard b) {
    std::string s;
    while (b) s += (s.empty() ? "" : " ") + square_to_string(pop_lsb(b));
    return s;
}
// Where the event is in the line (moves like "e2e4"): "yes" if it's about the
// whole position, "no" if it isn't there.
static std::string find(const std::string& fen, const std::string& moves, EventKind kind) {
    Board b;
    if (!b.set_fen(fen)) return "bad position";
    std::vector<Move> line;
    std::istringstream words(moves);
    Board at = b;
    for (std::string w; words >> w;) {
        const Move m = parse_uci(at, w);
        if (m.is_null()) return "bad move " + w;
        line.push_back(m);
        at.make_move(m);
    }
    for (const Event& e : find_events(b, line)) if (e.kind == kind) return e.where ? listed(e.where) : "yes";
    return "no";
}
#define CHECK_EVENT(fen, moves, kind, expected) do { const std::string got_ = find(fen, moves, EventKind::kind); if (got_ != (expected)) { \
    std::printf("FAIL line %d, %s:\n  got      %s\n  expected %s\n", __LINE__, #kind, got_.c_str(), expected); ++failures; } } while (0)

int main() {
    init_attack_tables();
    const char* const START = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
    CHECK_EVENT(START, "e2e4 e7e5 g1f3 b8c6", BEST_MOVE, "e2");
    CHECK_EVENT(START, "e2e4 e7e5 g1f3 b8c6", MOVES_SOON, "g1 e2");
    CHECK_EVENT(START, "e2e4 e7e5 g1f3 b8c6", GOES_THERE, "f3 e4");
    CHECK_EVENT(START, "e2e4 e7e5 g1f3 b8c6", PAWN_TWO_STEPS, "e2");
    CHECK_EVENT(START, "e2e4 e7e5 g1f3 b8c6", PAWN_LOCKS, "no");      // Black's pawn does that
    CHECK_EVENT(START, "e2e4 e7e5 g1f3 b8c6", FORCING_PLAY, "no");
    CHECK_EVENT(START, "e2e4 e7e6 e4e5 d7d5", PAWN_LOCKS, "e2 e6");
    CHECK_EVENT(START, "g2g3 e7e5 f1g2 d7d5", FIANCHETTO, "f1");

    // Exchange Ruy Lopez: a bishop for a knight, and a file for the rook's pawn.
    const char* const SPANISH = "r1bqkbnr/1ppp1ppp/p1n5/1B2p3/4P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 0 4";
    CHECK_EVENT(SPANISH, "b5c6 d7c6", TAKES_PIECE, "b5");
    CHECK_EVENT(SPANISH, "b5c6 d7c6", BISHOP_FOR_KNIGHT, "yes");
    CHECK_EVENT(SPANISH, "b5c6 d7c6", KNIGHT_FOR_BISHOP, "no");
    CHECK_EVENT(SPANISH, "b5c6 d7c6", TRADED_EQUAL, "b5 c6");
    CHECK_EVENT(SPANISH, "b5c6 d7c6", TAKEN, "c6");
    CHECK_EVENT(SPANISH, "b5c6 d7c6", LOST, "b5");
    CHECK_EVENT(SPANISH, "b5a4 b7b5 a4b3", STEPS_BACK, "b5");
    CHECK_EVENT(SPANISH, "b5a4 b7b5 a4b3", RUNS_FROM_ATTACK, "b5");   // from the pawn on a6

    // Pawns: h3 asks the bishop on g4 to leave, and it does.
    const char* const PINNED = "r2q1rk1/ppp2ppp/2np1n2/2b1p3/2B1P1b1/2NP1N2/PPP2PPP/R1BQ1RK1 w - - 0 1";
    CHECK_EVENT(PINNED, "h2h3 g4h5", PAWN_KICKS, "h2 g4");
    CHECK_EVENT(PINNED, "h2h3 g4h5", DRIVEN_AWAY, "g4");
    CHECK_EVENT(PINNED, "h2h3 g4h5", LUFT, "h2");
    CHECK_EVENT(PINNED, "h2h3 g4h5", SHIELD_MOVES, "h2");
    CHECK_EVENT(PINNED, "a2a3 a7a6", LUFT, "no");
    // ... and before it got there, h3 keeps it out.
    CHECK_EVENT("r1bq1rk1/ppp2ppp/2np1n2/2b1p3/2B1P3/2NP1N2/PPP2PPP/R1BQ1RK1 w - - 0 1", "h2h3 a7a6", PAWN_KEEPS_OUT, "h2 g4");

    // Rooks: to the open file, up the board, behind the passed pawn.
    const char* const ROOKS = "3r2k1/5ppp/8/P7/8/8/5PPP/R4RK1 w - - 0 1";
    CHECK_EVENT(ROOKS, "f1d1 d8d1 a1d1", TAKES_FILE_OVER, "d1 d2 d3 d4 d5 d6 d7 d8");
    CHECK_EVENT(ROOKS, "f1d1 d8d1 a1d1", TO_ENDGAME, "no");            // it was one already
    CHECK_EVENT("3r2k1/5ppp/8/P7/8/8/5PPP/3R2K1 w - - 0 1", "d1a1 d8a8", BACKS_PASSER, "d1");
    CHECK_EVENT("3r2k1/5ppp/8/P7/8/8/5PPP/R5K1 w - - 0 1", "a1a3 d8d1", ROOK_LIFT, "a1");
    CHECK_EVENT(ROOKS, "a5a6 g7g6 a6a7 d8a8", STAYS, "no");             // too short to say

    // Tension in the center: resolved or kept.
    const char* const TENSION = "rnbqkbnr/ppp2ppp/4p3/3p4/3PP3/2N5/PPP2PPP/R1BQKBNR w KQkq - 0 1";
    CHECK_EVENT(TENSION, "e4d5 e6d5 g1f3 g8f6 f1d3", ENDS_TENSION, "yes");
    CHECK_EVENT(TENSION, "e4d5 e6d5 g1f3 g8f6 f1d3", OPENS_FILE, "e1 e2 e3 e4 e5 e6 e7 e8");
    CHECK_EVENT(TENSION, "e4d5 e6d5 g1f3 g8f6 f1d3", OPENS_UP, "yes");
    CHECK_EVENT(TENSION, "g1f3 g8f6 f1d3 f8e7 e1g1", KEEPS_TENSION, "yes");
    CHECK_EVENT(TENSION, "e4e5 c7c5 g1f3 b8c6", LOCKS_CENTER, "yes");

    // The king.
    CHECK_EVENT("4k3/8/8/8/8/8/4PP2/6K1 w - - 0 1", "g1g2 e8e7 g2f3 e7e6 f3e4", KING_TO_CENTER, "g1");
    CHECK_EVENT("4k3/8/8/8/8/8/4r3/4K3 w - - 0 1", "e1e2 e8e7", KING_LEAVES_CHECK, "e1");
    CHECK_EVENT("6k1/5ppp/8/8/8/8/5PPP/3R2K1 w - - 0 1", "d1d8", MATES, "yes");
    CHECK_EVENT("6k1/5pp1/8/8/8/8/5PPP/3R2K1 w - - 0 1", "d1d8 g8h7", MATES, "no");

    if (!failures) std::printf("all checks passed\n");
    return failures != 0;
}
