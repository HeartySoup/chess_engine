// Tests for naming tactics (tactics.h). The positions are Lichess puzzles
// (lichess.org/training/<id>), each one where Lichess and we agree on the
// theme, checked by hand. Prints "all checks passed", or each check that failed.
//
// How well the rules do on millions of puzzles is measured by
// tools/tactics_check, not here: these only make sure each rule keeps working.

#include <cstdio>
#include <initializer_list>
#include <sstream>
#include <string>
#include <vector>

#include "bitboard.h"
#include "board.h"
#include "notation.h"
#include "tactics.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

struct Puzzle {
    Board start;
    std::vector<Move> line;
    std::vector<Tactic> found;
};

// Plays a puzzle: its FEN, then its moves in UCI (the first one is the
// defender's setup move, as Lichess stores them).
static Puzzle play(const char* fen, const char* moves) {
    Puzzle p;
    p.start.set_fen(fen);
    Board b = p.start;
    std::istringstream in(moves);
    std::string uci;
    while (in >> uci) {
        const Move m = parse_uci(b, uci);
        if (m.is_null()) { std::printf("FAIL: %s is not legal in %s\n", uci.c_str(), b.fen().c_str()); ++failures; break; }
        p.line.push_back(m);
        b.make_move(m);
    }
    p.found = find_tactics(p.start, p.line);
    return p;
}

static const Tactic* find(const Puzzle& p, Motif m) {
    for (const Tactic& t : p.found)
        if (t.motif == m) return &t;
    return nullptr;
}

static void show(const Puzzle& p) {
    std::printf("    found:");
    for (const Tactic& t : p.found) std::printf(" %s@%d", motif_lichess_name(t.motif), t.ply);
    std::printf("\n");
}

// The puzzle has every motif in `yes` and none in `no`.
static void expect(int line, const char* id, const Puzzle& p, std::initializer_list<Motif> yes, std::initializer_list<Motif> no = {}) {
    for (Motif m : yes)
        if (!find(p, m)) { std::printf("FAIL line %d (%s): no %s\n", line, id, motif_lichess_name(m)); show(p); ++failures; }
    for (Motif m : no)
        if (find(p, m)) { std::printf("FAIL line %d (%s): has %s\n", line, id, motif_lichess_name(m)); show(p); ++failures; }
}
#define EXPECT(...) expect(__LINE__, __VA_ARGS__)

static Bitboard squares(std::initializer_list<Square> list) {
    Bitboard b = 0;
    for (Square s : list) b |= square_bb(s);
    return b;
}

int main() {
    init_attack_tables();
    using M = Motif;

    // ---- Tactics, with where they happen ----

    // 13. Qa4+ forks the king on e8 and the knight on c4.
    {
        const Puzzle p = play("r2qk2r/pp2ppbp/1n1p2p1/3Pn3/2P5/2NBBP1P/PP3P2/R2QK2R b KQkq - 0 12", "e5c4 d3c4 b6c4 d1a4 d8d7 a4c4");
        EXPECT("0017R", p, {M::FORK});
        if (const Tactic* t = find(p, M::FORK)) {
            CHECK(t->ply == 3);
            CHECK(t->piece == A4);
            CHECK(t->targets == squares({E8, C4}));
        }
    }
    // 16. Ne6+: the f7 pawn can't take the knight, because the queen on f3
    // pins it to the king. (Not a fork: the knight stands where a pawn attacks it.)
    {
        const Puzzle p = play("r4k1r/pNqnppb1/6pn/2p3Np/7P/2P2Q2/PP3PP1/R1B1K2R b KQ - 2 15", "a8b8 g5e6 f8g8 e6c7");
        EXPECT("003S3", p, {M::PIN}, {M::FORK});
        if (const Tactic* t = find(p, M::PIN)) {
            CHECK(t->ply == 1);
            CHECK(t->piece == F3);
            CHECK(has_motif(p.found, M::PIN) && (t->targets & square_bb(F7)));
        }
    }
    // Rooks and a king: the rook checks along the rank and takes the rook behind.
    EXPECT("000qP", play("8/7R/8/5p2/4bk1P/8/2r2K2/6R1 w - - 7 51", "f2f1 f4f3 f1e1 c2c1 e1d2 c1g1"),
           {M::SKEWER, M::EXPOSED_KING});
    EXPECT("003wQ", play("2r2rk1/6pp/3Q1q2/8/3N1B2/6P1/PP1K3P/R4b2 w - - 0 24", "a1f1 f6d6 f4d6 f8f1"),
           {M::DISCOVERED_ATTACK, M::PIN});
    EXPECT("009zS", play("r3r1k1/1p3p1p/p1p3p1/8/6bP/Q3b3/PP2B1P1/R3K2R w KQ - 2 20", "g2g3 g4e2 e1e2 e3c5 e2f3 c5a3"),
           {M::DISCOVERED_ATTACK, M::DISCOVERED_CHECK, M::EXPOSED_KING});
    // A double check is named as a double check and a discovered check, not a discovered attack.
    EXPECT("00ZEc", play("1r3bk1/5p2/3P1qRP/r1n1p3/ppB5/P2Q1P2/1PP5/1K6 b - - 0 35", "g8h7 g6g7 h7h6 d3h7"),
           {M::DOUBLE_CHECK, M::DISCOVERED_CHECK, M::MATE}, {M::DISCOVERED_ATTACK});
    // 25. Re7: the rook on e7 just takes the undefended rook.
    {
        const Puzzle p = play("r6k/pp2r2p/4Rp1Q/3p4/8/1N1P2R1/PqP2bPP/7K b - - 0 24", "f2g3 e6e7 b2b1 b3c1 b1c1 h6c1");
        EXPECT("00008", p, {M::HANGING_PIECE});
        if (const Tactic* t = find(p, M::HANGING_PIECE)) CHECK(t->ply == 1 && t->targets == square_bb(E7));
    }
    EXPECT("009FP", play("r1b1k1nr/ppp2pbp/3ppqp1/8/2BnP3/N2P2QP/PPP2PP1/R1B1K2R b KQkq - 4 9", "e6e5 c1g5 f6g5 g3g5"),
           {M::TRAPPED_PIECE});
    EXPECT("005wy", play("1r6/pp2kpp1/2n1p1n1/3p2PQ/5P2/2PqP3/PP1N4/2KR3R w - - 3 27", "h5h7 c6b4 c3b4 b8c8 d2c4 c8c4"),
           {M::SACRIFICE, M::MATE, M::QUEENSIDE_ATTACK});
    EXPECT("004LZ", play("8/7R/5p2/p7/7P/2p5/3k2r1/1K2N3 w - - 3 48", "e1g2 c3c2 b1a2 c2c1q h7d7 d2e2"),
           {M::DEFLECTION, M::PROMOTION, M::ADVANCED_PAWN, M::DEFENSIVE_MOVE});
    EXPECT("00761", play("3r2k1/1b3pbR/p2P2P1/3p2N1/2p5/2P2N2/PP6/2K5 b - - 0 28", "f7g6 h7g7 g8g7 g5e6 g7g8 e6d8"),
           {M::ATTRACTION, M::FORK, M::SACRIFICE, M::EXPOSED_KING});
    EXPECT("00Bp0", play("1r2kr2/pp3p1p/2b1pn2/4N3/2P5/1N1B4/P3KP1P/6R1 b - - 4 21", "f6e4 e5c6 b7c6 d3e4"),
           {M::CAPTURING_DEFENDER});
    EXPECT("004Ud", play("r1bqk2r/p3Bppp/3p4/1ppn4/4P3/4Q3/PPP2PPP/2KR1B1R b kq - 0 11", "d5e7 f1b5 c8d7 d1d6 d7b5 d6d8"),
           {M::INTERFERENCE});
    EXPECT("00AhO", play("r1b2rk1/2q2p1p/1p2pbp1/pP6/2P1Q3/P2B1N2/5PPP/3R1RK1 w - - 0 20", "e4a8 c8b7 a8a7 f8a8 a7a8 b7a8"),
           {M::CLEARANCE, M::TRAPPED_PIECE});
    EXPECT("01GBu", play("5r1k/3p2bp/p4pp1/qp1br3/4P3/1Q4B1/PP2RPPP/4R1K1 w - - 0 23", "e4d5 a5e1 e2e1 e5e1"),
           {M::X_RAY, M::BACK_RANK_MATE, M::MATE});
    EXPECT("009XT", play("rn1qk2r/pp3ppp/3bp1b1/3p4/3Pn2N/3BB3/PPP2PPP/RN1Q1RK1 w kq - 4 10", "h4g6 d6h2 g1h1 h7g6"),
           {M::INTERMEZZO});
    EXPECT("01acW", play("2kr4/ppp4p/6p1/5p2/1bPrp3/1P1P3P/P1B1KPP1/3R3R w - - 0 19", "d3e4 d4d2 d1d2 d8d2 e2f3 d2c2"),
           {M::COLLINEAR_MOVE, M::FORK});

    // ---- Kinds of moves ----
    EXPECT("00MWz", play("8/8/2B5/4pK2/3k1pPp/5n1P/8/8 b - - 3 57", "f3g1 g4g5 g1e2 g5g6"), {M::QUIET_MOVE});
    EXPECT("002Uy", play("8/8/1p6/k7/P1R5/1K5r/8/8 w - - 26 64", "c4c3 h3c3 b3c3 a5a4 c3b2 a4b4"), {M::DEFENSIVE_MOVE});
    EXPECT("0iUQl", play("4r3/2p3kp/1pP1Pqp1/p2QRp2/P4P2/6P1/5K1P/8 b - - 1 36", "e8d8 e6e7 d8d5 e7e8n g7f7 e8f6"),
           {M::UNDER_PROMOTION, M::PROMOTION, M::FORK, M::SACRIFICE});
    EXPECT("0040n", play("r7/p2k1pp1/p1p1pn2/3p4/3P4/P3PQp1/1PP2P1q/2K4R w - - 0 20", "h1h2 g3h2 f3h3 f6g4"), {M::ADVANCED_PAWN});
    EXPECT("04GhF", play("8/5p2/p6p/3k4/1P2p1PP/2K1P3/5P2/3bN3 w - - 1 42", "e1c2 d1c2 c3c2 d5c4 f2f4 e4f3"), {M::EN_PASSANT});
    EXPECT("037u7", play("r1b1kb1r/pp3ppp/1qnppn2/2p5/4P3/2NPBN2/PPPQBPPP/R3K2R b KQkq - 1 7", "b6b2 a1b1 b2a3 c3b5 a3a2 e1g1"),
           {M::CASTLING, M::DEFENSIVE_MOVE});
    EXPECT("00FF5", play("r3k3/ppp1qp2/1b1p3p/4p2r/2B1P1b1/P1PP1P2/1P4PQ/RN3R1K b q - 2 18", "e7h4 c4f7 e8e7 f7h5"),
           {M::ATTACKING_F2_F7});

    // ---- Checkmates ----
    EXPECT("01oma", play("r4q1k/1p4pp/1n2Q1pN/p3P3/Pbp1P3/3p4/1P2B1PP/5RK1 b - - 5 25", "d3e2 f1f8 a8f8 e6g8 f8g8 h6f7"),
           {M::SMOTHERED_MATE, M::SACRIFICE, M::KINGSIDE_ATTACK});
    EXPECT("01J5O", play("r4r1k/1pp1NppR/3p4/p3n3/4P3/1PPP2P1/1P1K2P1/3R4 b - - 0 22", "h8h7 d1h1"), {M::ANASTASIA_MATE});
    EXPECT("023E4", play("1r5N/1p1kR1bp/p7/2pN3B/2Pn1P2/8/b5PP/6K1 b - - 1 25", "d7d6 h8f7 d6c6 e7c7"), {M::HOOK_MATE});
    EXPECT("00dt1", play("Q7/8/3B4/2p5/Krkn4/8/8/8 w - - 1 54", "a4a3 d4b5 a3a2 b5c3 a2a1 b4b1"), {M::ARABIAN_MATE, M::FORK});
    EXPECT("05Kk4", play("1k1r3r/pp1nbpp1/2p1pn1p/q4b2/3P4/1BP1BN1P/PP2QPP1/1NKR3R w - - 1 16", "b1d2 a5c3 b2c3 e7a3"),
           {M::BODEN_MATE, M::SACRIFICE}, {M::DOUBLE_BISHOP_MATE});
    EXPECT("0EFOe", play("rn2r1k1/1b4N1/1p1pN2p/p1bp4/2P2PP1/1B6/PP5P/R1B2R1K w - - 0 24", "g7e8 d5c4 f1f3 b7f3"),
           {M::DOUBLE_BISHOP_MATE}, {M::BODEN_MATE});
    EXPECT("01QgQ", play("r1qk4/pp4Q1/2p1p3/4Pp1B/7P/6P1/P5K1/8 b - - 4 41", "c6c5 g7f8 d8c7 f8d6"), {M::DOVETAIL_MATE});

    // ---- Lines that are no tactic at all ----
    // A quiet developing move: nothing to name.
    EXPECT("start", play(START_FEN, "e2e4 e7e5"), {}, {M::FORK, M::PIN, M::HANGING_PIECE, M::MATE, M::SACRIFICE});
    // An empty line, or one that starts past its end, gives nothing.
    {
        Board b;
        CHECK(find_tactics(b, {}).empty());
        CHECK(find_tactics(b, {}, 0).empty());
    }

    // ---- Which names can be trusted ----
    CHECK(motif_is_reliable(M::FORK) && motif_is_reliable(M::BACK_RANK_MATE) && motif_is_reliable(M::OPERA_MATE));
    CHECK(!motif_is_reliable(M::CORNER_MATE) && !motif_is_reliable(M::BALESTRA_MATE));
    // Every motif has a name of each kind.
    for (int m = 0; m < MOTIF_NB; ++m) {
        CHECK(std::string(motif_name(Motif(m))) != "?");
        CHECK(std::string(motif_lichess_name(Motif(m))) != "?");
    }

    if (failures == 0) std::printf("all checks passed\n");
    return failures == 0 ? 0 : 1;
}
