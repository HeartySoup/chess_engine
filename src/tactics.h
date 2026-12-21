#pragma once

#include <string>
#include <vector>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// Naming the tactics in a line of moves: "a fork", "a pin", "a back-rank mate".
//
// The engine finds the best moves, but it can't say what makes them work. This
// file looks at a line the engine found (or a puzzle's solution) and names the
// patterns in it, the way a coach or a puzzle book would.
//
// The line is seen from one side, the attacker: the side whose moves carry out
// the tactic. The other side, the defender, makes the moves in between. Most
// often the line starts with one defender move that sets things up, then
// alternates:
//
//     line[0]  the defender's move: a mistake in a game, or the move before a puzzle
//     line[1]  the attacker's first move (the start of the punishment / the solution)
//     line[2]  the defender's reply
//     ...
//
// That is how Lichess stores its puzzles, and how a game review looks at a
// mistake: the mistake, then the engine's best line against it. Patterns such
// as "the piece you just moved is now hanging" need to know that first move.
//
// Every rule here works only on the board: which pieces attack which squares,
// what is defended, what was captured. Nothing asks the engine.
//
// How the rules were made: Lichess tags its 6 million puzzles with themes,
// using rules of its own (github.com/ornicar/lichess-puzzler, tagger/cook.py).
// The rules here were written from those descriptions and then compared with
// Lichess's tags on every puzzle (tools/tactics_check.cpp), and each
// disagreement that came up often was looked at by hand and fixed, or kept
// when Lichess was the one that looked wrong. Measured on the tenth of the
// puzzles that was set aside and never looked at (616,000 puzzles), how often
// we agree with Lichess, as precision / recall:
//
//   100% / 100%:   mate, back rank, smothered, Anastasia, hook, Arabian, dovetail,
//                  skewer, double check, hanging piece, sacrifice, x-ray, promotion,
//                  advanced pawn, en passant, castling, kingside attack, f2/f7
//   99-100%:       fork, pin, discovered attack, trapped piece, deflection,
//                  attraction, capturing the defender, clearance, intermezzo,
//                  collinear move, quiet move, defensive move, exposed king,
//                  under-promotion, Boden, double bishop
//   96% / 100%:    interference
//   90% / 100%:    discovered check: Lichess added this theme later, and about
//                  a tenth of its puzzles were never tagged again. A discovered
//                  check is a plain fact on the board, so these are its gaps.
//   94% / 100%:    queenside attack: Lichess leaves out a white king on a1 (but
//                  not a black king on a8), which looks like a slip; we don't.
//   85-93% F1:     Opera, epaulette, blind swine, triangle, Pillsbury mates.
//                  Lichess added these later too (same gaps), and its rules for
//                  them aren't public: ours were worked out from its puzzles.
//   rough:         corner, swallow's tail, Morphy, kill box, Vukovic, Balestra
//                  mates (30-77% F1): we couldn't find the rule Lichess uses.
//                  motif_is_reliable() is false for these: better not to show
//                  them to a player as fact.
// ---------------------------------------------------------------------------

enum class Motif : int {
    // Checkmates. MATE is the line ending in mate; the others name the pattern.
    MATE, BACK_RANK_MATE, SMOTHERED_MATE, ANASTASIA_MATE, HOOK_MATE, ARABIAN_MATE,
    BODEN_MATE, DOUBLE_BISHOP_MATE, DOVETAIL_MATE, PILLSBURYS_MATE, OPERA_MATE, EPAULETTE_MATE,
    CORNER_MATE, SWALLOWSTAIL_MATE, TRIANGLE_MATE, MORPHYS_MATE, BLIND_SWINE_MATE, KILL_BOX_MATE,
    VUKOVIC_MATE, BALESTRA_MATE,
    // Tactics: how material (or the king) is won.
    FORK, PIN, SKEWER, DISCOVERED_ATTACK, DISCOVERED_CHECK, DOUBLE_CHECK, HANGING_PIECE, TRAPPED_PIECE,
    SACRIFICE, DEFLECTION, ATTRACTION, CAPTURING_DEFENDER, INTERFERENCE, CLEARANCE,
    X_RAY, INTERMEZZO, COLLINEAR_MOVE,
    // Kinds of moves.
    QUIET_MOVE, DEFENSIVE_MOVE, PROMOTION, UNDER_PROMOTION, ADVANCED_PAWN,
    EN_PASSANT, CASTLING,
    // Where the attack goes.
    EXPOSED_KING, KINGSIDE_ATTACK, QUEENSIDE_ATTACK, ATTACKING_F2_F7,
    COUNT
};
constexpr int MOTIF_NB = int(Motif::COUNT);

// The motif's name for people ("Back-rank mate"), and the name Lichess uses
// for the same theme ("backRankMate").
const char* motif_name(Motif m);
const char* motif_lichess_name(Motif m);

// One pattern found in the line.
struct Tactic {
    Motif motif;
    // The move that carries it out, as an index into the line: the forking
    // move, the move that gives up the piece, the mating move, ...
    // -1 when it's about the line as a whole.
    int ply = -1;
    // The piece doing it, on the square where it stands after that move: the
    // forking knight, the pinning bishop, the rook that skewers. NO_SQUARE if
    // no one piece does it.
    Square piece = NO_SQUARE;
    // The squares it's aimed at: the forked pieces, the pinned piece and what
    // stands behind it, the trapped piece, the mated king.
    Bitboard targets = 0;
};

// Finds the patterns in `line`, played from `start`. The attacker's moves are
// line[firstAttackerMove], line[firstAttackerMove + 2], ...; any move before
// the first one is the defender's setup move (see the top of this file). The
// moves must be legal. Each motif is listed at most once, at the first place
// it happens.
std::vector<Tactic> find_tactics(const Board& start, const std::vector<Move>& line, int firstAttackerMove = 1);

// False for the few motifs whose rules are rough guesses (see the top of
// this file): naming them may be wrong more often than right.
bool motif_is_reliable(Motif m);

// Is this motif in the list?
bool has_motif(const std::vector<Tactic>& tactics, Motif m);
