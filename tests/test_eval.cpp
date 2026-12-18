// Tests for the evaluation. Prints "all checks passed", or each check that failed.

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

#include "evaluate.h"
#include "movegen.h"

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); ++failures; } } while (0)

static const EvalOptions ALL_ON = { true, true, true, true, true, true, true };
static const EvalOptions ALL_OFF = { false, false, false, false, false, false, false };
static const EvalOptions TRACED = { true, true, true, true, true, false, true };  // all but king safety

static Board from_fen(const char* fen) {
    Board b;
    if (!b.set_fen(fen)) { std::printf("FAIL bad fen %s\n", fen); ++failures; }
    return b;
}
static EvalDetails details(const char* fen) { return evaluate_details(from_fen(fen), ALL_ON); }

// The same position with the board turned around and the colors swapped:
// White's pieces become Black's, on the mirrored squares. It must get
// exactly the same score for the side to move, or the evaluation favors a color.
static std::string flip_fen(const std::string& fen) {
    std::istringstream in(fen);
    std::string placement, side, castling, ep, halfmove = "0", fullmove = "1";
    in >> placement >> side >> castling >> ep >> halfmove >> fullmove;
    std::vector<std::string> ranks;
    std::istringstream rankText(placement);
    for (std::string r; std::getline(rankText, r, '/');)
        ranks.push_back(r);
    std::string out;
    for (int i = int(ranks.size()) - 1; i >= 0; --i) {
        for (char c : ranks[i])
            out += std::isupper(static_cast<unsigned char>(c)) ? char(std::tolower(c)) : char(std::toupper(c));
        if (i > 0)
            out += '/';
    }
    std::string flippedCastling;
    for (auto [from, to] : { std::pair{'k', 'K'}, {'q', 'Q'}, {'K', 'k'}, {'Q', 'q'} })
        if (castling.find(from) != std::string::npos)
            flippedCastling += to;
    if (ep != "-")
        ep[1] = ep[1] == '3' ? '6' : '3';
    return out + ' ' + (side == "w" ? "b" : "w") + ' ' + (flippedCastling.empty() ? "-" : flippedCastling) + ' '
         + ep + ' ' + halfmove + ' ' + fullmove;
}

int main() {
    init_attack_tables();

    // ---- 1. Over many positions from random games ----
    // The board's running totals match a count from scratch; the score is the same
    // for both colors; the details add up; and with every term off, the score is
    // the old one (material and squares only).
    // The numbers, in the order the tracer numbers them.
    std::vector<Score> values;
    for_each_param(EVAL_VALUES, [&](const std::string&, const Score& v) { values.push_back(v); });
    CHECK(int(values.size()) == eval_param_count());
    std::srand(7);
    long positions = 0, traced = 0;
    for (int game = 0; game < 400; ++game) {
        Board b;
        for (int ply = 0; ply < 200; ++ply) {
            MoveList moves;
            generate_legal_moves(b, moves);
            if (moves.size() == 0 || b.halfmove_clock() >= 100)
                break;
            ++positions;
            CHECK(b.psq_score() == psq_from_scratch(b));
            CHECK(b.game_phase() == phase_from_scratch(b));
            const EvalDetails d = evaluate_details(b, ALL_ON);
            Score sum = b.psq_score();
            for (int t = 0; t < EVAL_TERM_NB; ++t)
                sum += d.terms[t][WHITE] - d.terms[t][BLACK];
            if (!d.deadDraw)
                CHECK(sum == d.total);
            const std::string flipped = flip_fen(b.fen());
            Board mirror;
            CHECK(mirror.set_fen(flipped));
            if (evaluate(mirror, ALL_ON) != evaluate(b, ALL_ON)) {
                std::printf("FAIL not symmetric: %+d for %s, %+d for %s\n", evaluate(b, ALL_ON), b.fen().c_str(),
                            evaluate(mirror, ALL_ON), flipped.c_str());
                ++failures;
            }
            // The trace rebuilds the same score from the numbers (to within rounding: the
            // evaluation works in whole centipawns, the rebuilt score in fractions).
            // Every term is on except king safety, which isn't built from tunable numbers.
            const EvalTrace trace = trace_evaluation(b, TRACED);
            if (trace.exact) {
                ++traced;
                const int expected = evaluate_details(b, TRACED).final;
                double mg = 0, eg = 0;
                // (Written without "auto [index, count]" on purpose: with that, the
                // optimizer of MSVC 19.52 read every index as 0 here.)
                for (const auto& use : trace.uses) {
                    const Score& v = values[use.first];
                    mg += double(v.mg) * use.second;
                    eg += double(v.eg) * use.second;
                }
                const double rebuilt = (mg * trace.phase + eg * (PHASE_MAX - trace.phase)) / PHASE_MAX / trace.scaleDivisor;
                if (std::abs(rebuilt - expected) > 2.0) {
                    std::printf("FAIL trace gives %.1f, evaluation %d: %s\n", rebuilt, expected, b.fen().c_str());
                    ++failures;
                }
            }
            const int old = taper(b.psq_score(), b.game_phase());
            CHECK(evaluate(b, ALL_OFF) == (b.is_insufficient_material() ? 0 : (b.side_to_move() == WHITE ? old : -old)));
            if (failures > 10)
                return 1;
            b.make_move(moves.moves[std::rand() % moves.size()]);
        }
    }
    std::printf("%ld positions from random games checked (%ld of them traced)\n", positions, traced);
    CHECK(traced * 10 > positions * 9);

    // ---- 2. Each term, on positions worked out by hand ----
    // The expected values are written in terms of the numbers in eval_values.h (which the
    // tuner changes): what's checked is which numbers each position uses, and how often.
    const EvalParams& v = EVAL_VALUES;
    // The starting position: both sides have the bishop pair. The kings are in the middle, so
    // the pawns in front of them don't count as a shield.
    { const EvalDetails d = details("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
      for (Color c : { WHITE, BLACK }) {
          CHECK(d.terms[BISHOP_PAIR][c] == v.bishopPair);
          CHECK(d.terms[PASSED_PAWNS][c] == Score{});
          CHECK(d.terms[PAWN_STRUCTURE][c] == Score{});
          CHECK(d.terms[ROOK_FILES][c] == Score{});
          CHECK(d.terms[KING_SAFETY][c] == Score{});
      }
      CHECK(d.final == 0); }
    // Passed pawns: d5 is passed (on rank 5: passedPawn[4], counting from 0). A black pawn on e7
    // can take it on its way, so then it isn't.
    CHECK(details("4k3/8/8/3P4/8/8/8/4K3 w - - 0 1").terms[PASSED_PAWNS][WHITE] == v.passedPawn[4]);
    CHECK(details("4k3/4p3/8/3P4/8/8/8/4K3 w - - 0 1").terms[PASSED_PAWNS][WHITE] == Score{});
    // A black pawn on e4 is behind d5 (from White's side), so both are passed, as far along as each other.
    { const EvalDetails d = details("4k3/8/8/3P4/4p3/8/8/4K3 w - - 0 1");
      CHECK(d.terms[PASSED_PAWNS][WHITE] == v.passedPawn[4]); CHECK(d.terms[PASSED_PAWNS][BLACK] == v.passedPawn[4]); }
    // Doubled and isolated: d3 and d4. d3 is doubled (d4 in front), both are isolated;
    // only d4, the front one, counts as passed.
    { const EvalDetails d = details("4k3/8/8/8/3P4/3P4/8/4K3 w - - 0 1");
      CHECK(d.terms[PAWN_STRUCTURE][WHITE] == v.doubledPawn + v.isolatedPawn * 2);
      CHECK(d.terms[PASSED_PAWNS][WHITE] == v.passedPawn[3]); }
    // c2-d3 protect each other: not isolated.
    CHECK(details("4k3/8/8/8/8/3P4/2P5/4K3 w - - 0 1").terms[PAWN_STRUCTURE][WHITE] == Score{});
    // Rooks: a1 on a file with only a black pawn (half-open), h1 on an empty file (open).
    CHECK(details("4k3/p7/8/8/8/8/1P6/R3K2R w - - 0 1").terms[ROOK_FILES][WHITE] == v.rookOpenFile + v.rookHalfOpenFile);
    // Mobility: a knight in the middle reaches 8 squares (4 more than typical)...
    CHECK(details("4k3/8/8/8/3N4/8/7P/4K3 w - - 0 1").terms[MOBILITY][WHITE] == v.mobility[KNIGHT] * 4);  // (h2 pawn: so it is not a dead draw)
    // ...but f5 is guarded by the e6 pawn, so that one doesn't count.
    CHECK(details("4k3/8/4p3/8/3N4/8/8/4K3 w - - 0 1").terms[MOBILITY][WHITE] == v.mobility[KNIGHT] * 3);
    // King shield: f2 g2 h2 in front of g1 = 3 x 12; with g3 instead of g2, 2 x 12 + 6.
    CHECK(details("6k1/8/8/8/8/8/5PPP/6K1 w - - 0 1").terms[KING_SAFETY][WHITE] == (Score{ 36, 0 }));
    CHECK(details("6k1/8/8/8/8/6P1/5P1P/6K1 w - - 0 1").terms[KING_SAFETY][WHITE] == (Score{ 30, 0 }));
    // The same pawns in front of a king that walked up to g3 shelter nothing.
    CHECK(details("6k1/8/8/8/5PPP/6K1/8/8 w - - 0 1").terms[KING_SAFETY][WHITE] == Score{});
    // Castled queenside (c1): b2 c2 d2 count.
    CHECK(details("6k1/8/8/8/8/8/1PPP4/2K5 w - - 0 1").terms[KING_SAFETY][WHITE] == (Score{ 36, 0 }));
    // King attack: the queen on h5 hits f7 and h7 (2 squares x 5), the knight on g5 the same two
    // (2 x 2): 14 units from 2 pieces, 14 x 14 / 6 = 32 off Black's shield of 36.
    CHECK(details("6k1/5ppp/8/6NQ/8/8/8/6K1 w - - 0 1").terms[KING_SAFETY][BLACK] == (Score{ 4, 0 }));
    // One attacker alone doesn't count.
    CHECK(details("6k1/5ppp/8/7Q/8/8/8/6K1 w - - 0 1").terms[KING_SAFETY][BLACK] == (Score{ 36, 0 }));
    // Bishop pair, with no pawns: still a win, so no scaling.
    { const EvalDetails d = details("4k3/8/8/8/8/8/8/2B1KB2 w - - 0 1");
      CHECK(d.terms[BISHOP_PAIR][WHITE] == v.bishopPair); CHECK(d.scaleDivisor == 1); }

    // ---- 3. Endgame scaling ----
    CHECK(details("4k3/8/8/8/8/8/2b5/R3K3 w - - 0 1").scaleDivisor == 8);   // rook against bishop: a draw
    CHECK(details("4k3/8/8/8/8/8/2r5/R3KB2 w - - 0 1").scaleDivisor == 8);  // rook and bishop against rook: a draw
    CHECK(details("4k3/8/8/8/8/8/8/1N2KN2 w - - 0 1").scaleDivisor == 8);   // two knights can't force mate
    CHECK(details("4k3/8/8/8/8/8/2r5/Q3K3 w - - 0 1").scaleDivisor == 1);   // queen against rook: a win
    CHECK(details("4k3/8/8/8/8/8/8/R3K3 w - - 0 1").scaleDivisor == 1);     // rook against nothing: a win
    CHECK(details("4k3/8/8/8/8/8/8/1N2KB2 w - - 0 1").scaleDivisor == 1);   // bishop and knight: a win
    CHECK(details("4k3/8/8/8/8/8/4p3/R3K3 w - - 0 1").scaleDivisor == 1);   // the rook side is clearly ahead of a pawn
    { const EvalDetails d = details("4k3/8/8/8/3p4/8/8/1B2K3 w - - 0 1");   // bishop against pawn: the bishop can't win
      CHECK(d.blended > 0); CHECK(d.scaleDivisor == 8); CHECK(d.final == d.blended / 8); }
    { const EvalDetails off = evaluate_details(from_fen("4k3/8/8/8/8/8/2b5/R3K3 w - - 0 1"), EvalOptions{ .endgameScaling = false });
      CHECK(off.scaleDivisor == 1); CHECK(off.final == off.blended); }

    // ---- 4. Dead draws score 0, whatever the rest says ----
    for (const char* fen : { "4k3/8/8/8/8/8/8/4K3 w - - 0 1", "4k3/8/8/8/8/8/8/1N2K3 w - - 0 1",
                             "4k3/8/8/8/8/8/8/2B1K3 b - - 0 1", "5b2/4k3/8/8/8/8/8/2B1K3 w - - 0 1" }) {
        const EvalDetails d = details(fen);
        CHECK(d.deadDraw); CHECK(d.final == 0); CHECK(evaluate(from_fen(fen)) == 0);
    }

    // ---- 5. Switches: each term off removes exactly that term ----
    { const Board b = from_fen("r1bq1rk1/pp3ppp/2n1pn2/2bp4/2P5/2N1PN2/PP1BBPPP/R2QK2R w KQ - 0 8");
      const EvalDetails all = evaluate_details(b, ALL_ON);
      for (int t = 0; t < EVAL_TERM_NB; ++t) {
          EvalOptions off = ALL_ON;
          bool* terms[EVAL_TERM_NB] = { &off.bishopPair, &off.passedPawns, &off.pawnStructure,
                                        &off.mobility, &off.rookFiles, &off.kingSafety };
          *terms[t] = false;
          const EvalDetails one = evaluate_details(b, off);
          CHECK(one.terms[t][WHITE] == Score{}); CHECK(one.terms[t][BLACK] == Score{});
          CHECK(one.total == all.total - (all.terms[t][WHITE] - all.terms[t][BLACK]));
      } }

    // The text shows without crashing, and mentions what it should.
    CHECK(eval_breakdown(from_fen("4k3/8/8/8/8/8/2b5/R3K3 w - - 0 1"), ALL_ON).find("divided by 8") != std::string::npos);
    CHECK(eval_breakdown(from_fen("4k3/8/8/8/8/8/8/1N2K3 w - - 0 1")).find("insufficient material") != std::string::npos);

    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}
