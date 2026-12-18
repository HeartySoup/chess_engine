#pragma once

#include <string>
#include <utility>
#include <vector>

#include "board.h"
#include "psqt.h"

// ---------------------------------------------------------------------------
// Evaluation: how good the position is, without looking ahead.
//
// The score starts from material and piece squares (the PeSTO tables in
// psqt.h, kept up to date by the board as moves are made). On top of that
// come the terms below: things about the position that piece values and
// squares can't see, because they depend on where the *other* pieces are.
// Each is a middlegame/endgame pair, like everything else, blended by phase
// at the end.
//
// Every term can be switched off (setoption name Mobility value false, ...)
// so its worth can be measured: play matches with it on against it off.
// ---------------------------------------------------------------------------
struct EvalOptions {
    bool bishopPair = true;      // two bishops together are worth more than two apart
    bool passedPawns = true;     // pawns no enemy pawn can stop, more the further they are
    bool pawnStructure = true;   // doubled and isolated pawns are weak
    bool mobility = true;        // pieces with more squares to go to are better
    // Rooks belong on open files. Off: over 1600 games it was worth about 0,
    // probably because mobility already rewards a rook on an open file.
    bool rookFiles = false;
    // Pawns in front of a castled king, and enemy pieces aimed at it. Off for
    // now: in 1280-game matches it didn't win back what it costs in speed
    // (-7 Elo, give or take 14). Its numbers need proper tuning first.
    bool kingSafety = false;
    bool endgameScaling = true;  // a side with no pawns and only a little more material can't win
};

// The terms, in the order `eval` shows them.
enum EvalTerm { BISHOP_PAIR, PASSED_PAWNS, PAWN_STRUCTURE, MOBILITY, ROOK_FILES, KING_SAFETY, EVAL_TERM_NB };
inline constexpr const char* EVAL_TERM_NAMES[EVAL_TERM_NB] = {
    "Bishop pair", "Passed pawns", "Pawn structure", "Mobility", "Rook files", "King safety",
};

// Everything the evaluation worked out, for the `eval` command and for tests.
struct EvalDetails {
    Score terms[EVAL_TERM_NB][COLOR_NB];  // each side's share of each term, from that side's view (+ = good for it)
    Score total;            // material + squares + all terms, White's view
    int phase = 0;          // 0 (endgame) .. 24 (middlegame), see PHASE_WEIGHT in psqt.h
    int blended = 0;        // total blended by phase, White's view
    int scaleDivisor = 1;   // > 1 when endgame scaling cut the score down
    bool deadDraw = false;  // insufficient material: nobody can mate, so the score is 0
    int final = 0;          // the result, White's view
};

// How good the position is for the side to move, in centipawns (100 = about
// one pawn). Positive means the side to move is better.
//
// This is the number search uses. It doesn't look ahead at all; it only
// judges the position as it stands. Finding tactics is search's job.
int evaluate(const Board& board, const EvalOptions& options = {});

// The same evaluation, with each part kept (from White's view).
EvalDetails evaluate_details(const Board& board, const EvalOptions& options = {});

// --- For the tuner (tools/tune.cpp) ---

// How the evaluation of one position is put together from the numbers in
// EVAL_VALUES: which numbers it used, and how many times. With these, the
// tuner can work out the evaluation for any other choice of numbers without
// running the evaluation again:
//   score = sum of (uses x number), blended by phase, divided by scaleDivisor
struct EvalTrace {
    std::vector<std::pair<int, int>> uses;  // (number's position in for_each_param's list, White's uses minus Black's)
    int phase = 0;                          // 0 .. PHASE_MAX
    int scaleDivisor = 1;                   // endgame scaling, as the evaluation applied it
    bool exact = true;                      // false if the score isn't built from the numbers alone
                                            // (a dead draw, or king safety, which isn't tuned)
};
EvalTrace trace_evaluation(const Board& board, const EvalOptions& options = {});
// How many numbers EVAL_VALUES has (the length of for_each_param's list).
int eval_param_count();

// Blends a middlegame/endgame score into one number by game phase:
//   phase 24 (everything on the board) -> the middlegame number
//   phase 0  (only kings and pawns)    -> the endgame number
//   in between                         -> a mix in proportion
int taper(Score s, int phase);

// --- For tests and for people ---

// The same totals the board keeps as it goes (Board::psq_score and
// Board::game_phase), but added up from scratch, piece by piece. Slower, but
// obviously right, so tests can check the running totals against them.
Score psq_from_scratch(const Board& board);
int phase_from_scratch(const Board& board);

// The `eval` command: what the score is made of, term by term and side by side.
std::string eval_breakdown(const Board& board, const EvalOptions& options = {});

// The `eval board` command: the board, with each piece's square bonus.
std::string eval_board(const Board& board);
