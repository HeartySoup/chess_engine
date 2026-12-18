#include "evaluate.h"

#include <algorithm>
#include <bit>
#include <format>
#include <unordered_map>

int taper(Score s, int phase) {
    const int p = std::min(phase, PHASE_MAX);  // promotions can push it past 24
    return (s.mg * p + s.eg * (PHASE_MAX - p)) / PHASE_MAX;
}

namespace {

// ---------------------------------------------------------------------------
// The evaluation's numbers are in eval_values.h (what each means: see
// eval_params.h and the term code below). The few here are not tuned.
// ---------------------------------------------------------------------------

// Mobility is counted from a typical number of squares, so a piece with an
// ordinary amount of room scores about 0.
constexpr int MOBILITY_TYPICAL[PIECE_TYPE_NB] = { 0, 4, 6, 6, 12, 0 };

// King safety (off by default; middlegame only: with few pieces left,
// attacks on the king rarely work, and the king should come out and fight).
// Shield: own pawns just in front of the king (on its file or next to it).
constexpr int SHIELD_PAWN_NEAR = 12;  // one square in front
constexpr int SHIELD_PAWN_FAR = 6;    // two squares in front
// Attack: each enemy piece that hits squares around the king adds "units":
// its weight for each such square. A queen is the most dangerous attacker.
constexpr int KING_ATTACK_WEIGHT[PIECE_TYPE_NB] = { 0, 2, 2, 3, 5, 0 };
// The penalty grows with the square of the units: one piece near the king is
// a nuisance, three together are a mating attack. Only counted when at least
// two pieces join in.
constexpr int king_danger(int units) { return std::min(units * units / 6, 500); }

// Round piece values, for the endgame-scaling rule below. That rule is chess
// knowledge (a rook against a bishop is a draw), not something to tune, so
// it doesn't use the tuned values.
constexpr int NOMINAL_VALUE[PIECE_TYPE_NB] = { 100, 300, 300, 500, 900, 0 };

// ---------------------------------------------------------------------------
// Masks for the pawn terms, worked out once while compiling.
// ---------------------------------------------------------------------------
constexpr Bitboard file_bb(int file) { return FILE_A_BB << file; }

struct PawnMasks {
    Bitboard adjacentFiles[8];                  // the files either side of a file
    Bitboard forwardFile[COLOR_NB][SQUARE_NB];  // squares in front of a pawn, on its own file
    Bitboard passedSpan[COLOR_NB][SQUARE_NB];   // squares in front, on its own file and the two next to it
};

constexpr PawnMasks make_pawn_masks() {
    PawnMasks m{};
    for (int f = 0; f < 8; ++f)
        m.adjacentFiles[f] = (f > 0 ? file_bb(f - 1) : 0) | (f < 7 ? file_bb(f + 1) : 0);
    for (int s = 0; s < SQUARE_NB; ++s) {
        const int file = s % 8, rank = s / 8;
        Bitboard ahead[COLOR_NB] = {};  // the ranks in front of this square, for each side
        for (int r = 0; r < 8; ++r) {
            if (r > rank) ahead[WHITE] |= RANK_1_BB << (8 * r);  // white pawns move up
            if (r < rank) ahead[BLACK] |= RANK_1_BB << (8 * r);  // black pawns move down
        }
        for (int c = 0; c < COLOR_NB; ++c) {
            m.forwardFile[c][s] = ahead[c] & file_bb(file);
            m.passedSpan[c][s] = ahead[c] & (file_bb(file) | m.adjacentFiles[file]);
        }
    }
    return m;
}
constexpr PawnMasks PAWN_MASKS = make_pawn_masks();

// The rank as seen from c's side: 0 = c's back rank, 7 = where c promotes.
constexpr int relative_rank(Color c, Square s) { return c == WHITE ? rank_of(s) : 7 - rank_of(s); }

// Every square the pawns in `pawns` (of color c) attack, all at once.
Bitboard pawn_attacks_bb(Color c, Bitboard pawns) {
    return c == WHITE ? shift(pawns, NORTH_EAST) | shift(pawns, NORTH_WEST)
                      : shift(pawns, SOUTH_EAST) | shift(pawns, SOUTH_WEST);
}

// The value of c's pieces other than pawns and the king, in round numbers.
int piece_material(const Board& board, Color c) {
    int value = 0;
    for (PieceType pt : { KNIGHT, BISHOP, ROOK, QUEEN })
        value += NOMINAL_VALUE[pt] * std::popcount(board.pieces(c, pt));
    return value;
}

// Endgame scaling. Without pawns, the side ahead needs a clear extra piece to
// win: a rook against a bishop, or a rook and bishop against a rook, is
// usually a draw, and two knights can't force mate at all. Then the score is
// divided by 8: still a little better, but nothing to play for.
// (A queen against a rook is a win: 400 more, so the line is drawn there.)
int scale_divisor(const Board& board, int blended) {
    if (blended == 0)
        return 1;
    const Color strong = blended > 0 ? WHITE : BLACK, weak = opposite(strong);
    if (board.pieces(strong, PAWN))
        return 1;
    const int extra = piece_material(board, strong) - piece_material(board, weak);
    const Bitboard strongPieces = board.pieces(strong) & ~board.pieces(strong, KING);
    const bool justTwoKnights = strongPieces == board.pieces(strong, KNIGHT) && std::popcount(strongPieces) == 2;
    if (extra < 400 || (justTwoKnights && !board.pieces(weak, PAWN)))
        return 8;
    return 1;
}

// ---------------------------------------------------------------------------
// The terms. Written once, as a template, for two kinds of "sink" that
// receive each number as it's used:
//   SumSink   adds them up: the normal evaluation.
//   TraceSink counts how often each number was used, for the tuner (see
//             trace_evaluation below).
// One piece of code for both means the tuner's picture of the evaluation can
// never drift apart from the real one.
// ---------------------------------------------------------------------------
template <class Sink>
void add_terms(const Board& board, const EvalOptions& o, Sink& sink) {
    const EvalParams& p = EVAL_VALUES;
    const Bitboard occupied = board.occupied();
    const Bitboard pawns[COLOR_NB] = { board.pieces(WHITE, PAWN), board.pieces(BLACK, PAWN) };
    const Bitboard pawnAttacks[COLOR_NB] = { pawn_attacks_bb(WHITE, pawns[WHITE]), pawn_attacks_bb(BLACK, pawns[BLACK]) };
    const Square kingSquare[COLOR_NB] = { board.king_square(WHITE), board.king_square(BLACK) };
    // The king's square and the squares around it: what an attack aims at.
    const Bitboard kingZone[COLOR_NB] = { king_attacks(kingSquare[WHITE]) | square_bb(kingSquare[WHITE]),
                                          king_attacks(kingSquare[BLACK]) | square_bb(kingSquare[BLACK]) };
    int kingAttackers[COLOR_NB] = {}, kingAttackUnits[COLOR_NB] = {};  // on each side's king, by the other side

    for (Color us : { WHITE, BLACK }) {
        const Color them = opposite(us);
        const Bitboard ours = pawns[us], theirs = pawns[them];

        // Two bishops cover both colors of square, which one bishop never can.
        if (o.bishopPair && std::popcount(board.pieces(us, BISHOP)) >= 2)
            sink.add(BISHOP_PAIR, us, p.bishopPair);

        // Pawns, one at a time.
        for (Bitboard b = ours; b;) {
            const Square s = pop_lsb(b);
            // Of two pawns on one file, the one in front counts as the passed
            // pawn (the one behind can't pass it), and the one behind as doubled.
            const bool frontMost = (PAWN_MASKS.forwardFile[us][s] & ours) == 0;
            // Passed: no enemy pawn can ever block or take it. Worth more the
            // further it has come.
            if (o.passedPawns && frontMost && (PAWN_MASKS.passedSpan[us][s] & theirs) == 0)
                sink.add(PASSED_PAWNS, us, p.passedPawn[relative_rank(us, s)]);
            if (o.pawnStructure) {
                // Doubled: another pawn of its own stands in front of it.
                if (!frontMost)
                    sink.add(PAWN_STRUCTURE, us, p.doubledPawn);
                // Isolated: no pawns of its own on the files next to it, so no
                // pawn can ever protect it.
                if ((PAWN_MASKS.adjacentFiles[file_of(s)] & ours) == 0)
                    sink.add(PAWN_STRUCTURE, us, p.isolatedPawn);
            }
        }

        // Pieces: the squares each one attacks give mobility and king attacks.
        // Mobility doesn't count squares an enemy pawn guards: a piece can
        // rarely go there without being lost.
        const Bitboard goodSquares = ~board.pieces(us) & ~pawnAttacks[them];
        for (PieceType pt : { KNIGHT, BISHOP, ROOK, QUEEN }) {
            for (Bitboard b = board.pieces(us, pt); b;) {
                const Square s = pop_lsb(b);
                const Bitboard attacks = piece_attacks(make_piece(us, pt), s, occupied);
                if (o.mobility)
                    sink.add(MOBILITY, us, p.mobility[pt], std::popcount(attacks & goodSquares) - MOBILITY_TYPICAL[pt]);
                if (o.kingSafety) {
                    if (const Bitboard nearKing = attacks & kingZone[them]) {
                        ++kingAttackers[them];
                        kingAttackUnits[them] += KING_ATTACK_WEIGHT[pt] * std::popcount(nearKing);
                    }
                }
                // A rook on a file with no pawns at all ("open"), or with only
                // enemy pawns ("half-open"), can use the whole file.
                if (pt == ROOK && o.rookFiles) {
                    const Bitboard file = file_bb(file_of(s));
                    if ((file & (ours | theirs)) == 0)
                        sink.add(ROOK_FILES, us, p.rookOpenFile);
                    else if ((file & ours) == 0)
                        sink.add(ROOK_FILES, us, p.rookHalfOpenFile);
                }
            }
        }
    }

    if (o.kingSafety) {
        for (Color us : { WHITE, BLACK }) {
            int mg = 0;
            // The shield only counts for a king that has gone to one side
            // (castled, usually) and stays at the back. Pawns in front of a
            // king in the middle aren't a shelter, they're the center pawns:
            // counting them would stop the engine from playing e4 and d4.
            const Square k = kingSquare[us];
            if ((file_of(k) <= 2 || file_of(k) >= 5) && relative_rank(us, k) <= 1) {
                const Direction up = (us == WHITE) ? NORTH : SOUTH;
                Bitboard near = shift(square_bb(k), up);        // the square in front of the king...
                near |= shift(near, EAST) | shift(near, WEST);  // ...and the ones either side of it
                const Bitboard far = shift(near, up);
                mg += SHIELD_PAWN_NEAR * std::popcount(near & pawns[us]) + SHIELD_PAWN_FAR * std::popcount(far & pawns[us]);
            }
            if (kingAttackers[us] >= 2)
                mg -= king_danger(kingAttackUnits[us]);
            sink.add_untuned(KING_SAFETY, us, Score{ mg, 0 });
        }
    }
}

// The normal evaluation: each number, times how often it applies, added to
// its term's total for that side.
struct SumSink {
    EvalDetails& d;
    void add(EvalTerm t, Color c, const Score& value, int count = 1) { d.terms[t][c] += value * count; }
    void add_untuned(EvalTerm t, Color c, Score s) { d.terms[t][c] += s; }
};

}  // namespace

EvalDetails evaluate_details(const Board& board, const EvalOptions& o) {
    EvalDetails d;
    d.phase = std::min(board.game_phase(), PHASE_MAX);
    d.total = board.psq_score();
    if (board.is_insufficient_material()) {
        d.deadDraw = true;  // nothing else matters: nobody can win
        d.blended = taper(d.total, d.phase);
        return d;
    }

    SumSink sink{ d };
    add_terms(board, o, sink);

    for (int t = 0; t < EVAL_TERM_NB; ++t)
        d.total += d.terms[t][WHITE] - d.terms[t][BLACK];
    d.blended = taper(d.total, d.phase);
    d.final = d.blended;
    if (o.endgameScaling) {
        d.scaleDivisor = scale_divisor(board, d.blended);
        d.final = d.blended / d.scaleDivisor;
    }
    return d;
}

int evaluate(const Board& board, const EvalOptions& options) {
    // The details are from White's view. Search wants "good for the side to
    // move", so flip the sign when it's Black's turn.
    const int score = evaluate_details(board, options).final;
    return board.side_to_move() == WHITE ? score : -score;
}

// ---------------------------------------------------------------------------
// Tracing, for the tuner
// ---------------------------------------------------------------------------
namespace {

// Each number in EVAL_VALUES gets a position in the list for_each_param
// makes. The tracer finds a number's position from its address.
int param_index(const Score& value) {
    static const std::unordered_map<const Score*, int> index = [] {
        std::unordered_map<const Score*, int> m;
        int i = 0;
        for_each_param(EVAL_VALUES, [&](const std::string&, const Score& v) { m[&v] = i++; });
        return m;
    }();
    return index.at(&value);
}

// Counts the numbers instead of adding them: +1 each time White uses one,
// -1 each time Black does.
struct TraceSink {
    std::vector<std::pair<int, int>> uses;
    bool exact = true;
    void add(EvalTerm, Color c, const Score& value, int count = 1) {
        uses.push_back({ param_index(value), c == WHITE ? count : -count });
    }
    // A number that isn't one of the parameters (king safety): the tuner
    // can't model a position that has one.
    void add_untuned(EvalTerm, Color, Score s) {
        if (!(s == Score{}))
            exact = false;
    }
};

}  // namespace

int eval_param_count() {
    int n = 0;
    for_each_param(EVAL_VALUES, [&](const std::string&, const Score&) { ++n; });
    return n;
}

EvalTrace trace_evaluation(const Board& board, const EvalOptions& o) {
    EvalTrace t;
    t.phase = std::min(board.game_phase(), PHASE_MAX);
    if (board.is_insufficient_material()) {
        t.exact = false;  // the score is 0, whatever the numbers
        return t;
    }
    TraceSink sink;
    // Material and squares: the board keeps these as a running total, so
    // they're counted here, piece by piece.
    for (Bitboard b = board.occupied(); b;) {
        const Square s = pop_lsb(b);
        const Piece piece = board.piece_on(s);
        const Color c = color_of(piece);
        const PieceType pt = type_of(piece);
        sink.add(EVAL_TERM_NB, c, EVAL_VALUES.pieceValue[pt]);
        sink.add(EVAL_TERM_NB, c, EVAL_VALUES.psq[pt][c == WHITE ? (s ^ 56) : s]);  // see psqt.cpp
    }
    add_terms(board, o, sink);

    // Add up the uses of each number, and keep the ones that don't cancel out.
    std::sort(sink.uses.begin(), sink.uses.end());
    // (Plain .first/.second rather than "auto [index, count]": see the note
    // in tests/test_eval.cpp about MSVC 19.52.)
    for (const std::pair<int, int>& use : sink.uses) {
        if (!t.uses.empty() && t.uses.back().first == use.first)
            t.uses.back().second += use.second;
        else
            t.uses.push_back(use);
    }
    std::erase_if(t.uses, [](const std::pair<int, int>& u) { return u.second == 0; });
    t.exact = sink.exact;
    t.scaleDivisor = o.endgameScaling ? evaluate_details(board, o).scaleDivisor : 1;
    return t;
}

Score psq_from_scratch(const Board& board) {
    Score total;
    for (int s = 0; s < SQUARE_NB; ++s) {
        const Piece p = board.piece_on(Square(s));
        if (p != NO_PIECE)
            total += PSQT[p][s];
    }
    return total;
}

int phase_from_scratch(const Board& board) {
    int phase = 0;
    for (int pt = PAWN; pt <= KING; ++pt)
        phase += PHASE_WEIGHT[pt] * std::popcount(board.pieces(PieceType(pt)));
    return phase;
}

namespace {

// c's material alone (piece values, no squares), from c's view.
Score material_of(const Board& board, Color c) {
    Score total;
    for (int pt = PAWN; pt <= KING; ++pt)
        total += PIECE_VALUE[pt] * std::popcount(board.pieces(c, PieceType(pt)));
    return total;
}

// The square bonus of the piece on s, without its value, from its own
// side's view: positive means it's a good square for that piece.
Score square_bonus(Piece p, Square s) {
    const Score whiteView = PSQT[p][s];
    const Score ownView = (color_of(p) == WHITE) ? whiteView : -whiteView;
    return ownView - PIECE_VALUE[type_of(p)];
}

// All of c's square bonuses, from c's view.
Score squares_of(const Board& board, Color c) {
    Score total;
    for (Bitboard b = board.pieces(c); b;) {
        const Square s = pop_lsb(b);
        total += square_bonus(board.piece_on(s), s);
    }
    return total;
}

// A score in centipawns written as pawns: 35 -> "+0.35".
std::string as_pawns(int cp) {
    return std::format("{:+.2f}", cp / 100.0);
}

// One row of the breakdown table: a name, then White's, Black's and the
// difference's middlegame and endgame numbers.
std::string table_row(const char* name, Score white, Score black) {
    const Score diff = white - black;
    return std::format("{:<16}{:>6}{:>6}  {:>8}{:>6}  {:>9}{:>6}\n", name, white.mg, white.eg, black.mg, black.eg,
                       std::format("{:+}", diff.mg), std::format("{:+}", diff.eg));
}

}  // namespace

std::string eval_breakdown(const Board& board, const EvalOptions& options) {
    const EvalDetails d = evaluate_details(board, options);
    const bool termOn[EVAL_TERM_NB] = { options.bishopPair, options.passedPawns, options.pawnStructure,
                                        options.mobility, options.rookFiles, options.kingSafety };

    std::string out = "Each side's numbers are from its own view (+ = good for that side).\n"
                      "The last two columns are White minus Black: + is good for White.\n\n";
    out += std::format("{:<16}{:>12}  {:>14}  {:>15}\n", "", "White", "Black", "White - Black");
    out += std::format("{:<16}{:>6}{:>6}  {:>8}{:>6}  {:>9}{:>6}\n", "", "mid", "end", "mid", "end", "mid", "end");
    out += table_row("Material", material_of(board, WHITE), material_of(board, BLACK));
    out += table_row("Squares", squares_of(board, WHITE), squares_of(board, BLACK));
    for (int t = 0; t < EVAL_TERM_NB; ++t) {
        if (termOn[t] && !d.deadDraw)
            out += table_row(EVAL_TERM_NAMES[t], d.terms[t][WHITE], d.terms[t][BLACK]);
        else
            out += std::format("{:<16}{:>12}  {:>14}  {:>15}\n", EVAL_TERM_NAMES[t], "-", "-", termOn[t] ? "-" : "(off)");
    }
    out += std::format("{:<16}{:>12}  {:>14}  {:>9}{:>6}\n\n", "Total", "", "",
                       std::format("{:+}", d.total.mg), std::format("{:+}", d.total.eg));

    const int mgPercent = (d.phase * 100 + PHASE_MAX / 2) / PHASE_MAX;
    out += std::format("Phase    : {} of {}  ->  {}% middlegame, {}% endgame\n", d.phase, PHASE_MAX, mgPercent, 100 - mgPercent);
    out += std::format("Blended  : {:+} centipawns\n", d.blended);
    if (d.deadDraw)
        out += "Draw     : neither side can ever checkmate (insufficient material), so the score is 0\n";
    else if (d.scaleDivisor > 1)
        out += std::format("Scaled   : {} is ahead but has no pawns and too little extra material to force a win,\n"
                           "           so the score is divided by {}: {:+}\n",
                           d.blended > 0 ? "White" : "Black", d.scaleDivisor, d.final);

    const std::string verdict = (d.final > 0) ? "White is better" : (d.final < 0) ? "Black is better" : "equal";
    out += std::format("Score    : {} ({})\n", as_pawns(d.final), verdict);
    out += std::format("Search   : {:+} (the same score from the side to move's view, {} to move)\n",
                       evaluate(board, options), board.side_to_move() == WHITE ? "White" : "Black");
    return out;
}

std::string eval_board(const Board& board) {
    const std::string line = "  +-----+-----+-----+-----+-----+-----+-----+-----+\n";
    int whiteSum = 0, blackSum = 0;

    std::string out = "Each piece's square bonus, blended for this phase.\n"
                      "Plus means a good square for that piece, whichever side it's on.\n\n";
    out += "     a     b     c     d     e     f     g     h\n" + line;
    for (int rank = 7; rank >= 0; --rank) {
        out += std::to_string(rank + 1) + " |";
        for (int file = 0; file < 8; ++file) {
            const Square s = make_square(file, rank);
            const Piece p = board.piece_on(s);
            if (p == NO_PIECE) {
                out += "     |";
                continue;
            }
            const int bonus = taper(square_bonus(p, s), board.game_phase());
            (color_of(p) == WHITE ? whiteSum : blackSum) += bonus;
            out += std::format("{}{:>+4}|", piece_to_char(p), bonus);
        }
        out += '\n' + line;
    }
    out += std::format("\nSquare bonuses: White {:+}, Black {:+}, difference {:+} (White's view)\n",
                       whiteSum, blackSum, whiteSum - blackSum);
    return out;
}
