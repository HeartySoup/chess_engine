#pragma once

#include <vector>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// Events: what happens in a line, in small steps a player can see on the
// board. "The knight steps back", "a pawn takes away a square from their
// bishop", "the position is opened".
//
// The ideas in plan.h are plans with a name; these are the building blocks
// below and between them, and what they lead to. An event says what happened
// and with which pieces or squares, not whether it was good: the lines come
// from the engine's best play, and tools/cause_study.cpp measures which
// patterns on the board (causes.h) they go with.
//
// Everything is seen from the side that moves first in the line ("we").
// ---------------------------------------------------------------------------

enum class EventKind : int {
    // Any piece or square.
    BEST_MOVE, MOVES_SOON, GOES_THERE, TAKEN, ATTACKED_MORE, GUARDED_MORE, LOST,
    // What our pieces do.
    TAKES_PIECE, TAKES_PAWN, CHECKS, STEPS_BACK, RUNS_FROM_ATTACK, TRADED_EQUAL, REROUTED, STAYS, HITS_QUEEN, HITS_LOOSE, PINS,
    UNPINNED, BLOCKS_CHECK, DEFENDS_KING, BACKS_PASSER, ROOK_LIFT, LINES_UP, TO_EDGE, FIANCHETTO, INTO_THEIR_HALF, GUARDS_ATTACKED,
    // Our king.
    KING_STEPS_ASIDE, KING_LEAVES_CHECK, KING_TO_CENTER,
    // Our pawns.
    LUFT, PAWN_TAKES_PAWN, PAWN_TAKES_PIECE, PAWN_LOCKS, PAWN_KICKS, PAWN_GUARDS, PAWN_TWO_STEPS, ROOK_PAWN_RUNS, PAWN_QUEENS, PAWN_GIVEN,
    PAWN_KEEPS_OUT, SHIELD_MOVES,
    // Files and squares.
    OPENS_FILE, HALF_OPENS_FILE, TAKES_FILE_OVER, COVERS_OWN_HOLE, CENTER_GRIP, ENTRY_CLOSED,
    // Their pieces.
    DRIVEN_AWAY, SHUT_IN, PASSER_WON, THEIR_KING_MOVES, SHIELD_BROKEN,
    // The position as a whole.
    TO_ENDGAME, TO_PAWN_ENDGAME, OPENS_UP, LOCKS_CENTER, KEEPS_TENSION, ENDS_TENSION, KEEPS_QUEENS, MORE_ROOM, LESS_ROOM_FOR_THEM,
    PLAYS_KINGSIDE, PLAYS_QUEENSIDE, PLAYS_CENTER, QUIET_PLAY, FORCING_PLAY, WINS_PAWN, WINS_PIECE, GIVES_MATERIAL, MATES,
    BISHOP_FOR_KNIGHT, KNIGHT_FOR_BISHOP, TRADES_BAD_BISHOP, PLAYS_IN_OWN_HALF, REPEATS,
    COUNT
};
constexpr int EVENT_NB = int(EventKind::COUNT);
const char* event_name(EventKind k);  // "steps back"

struct Event {
    EventKind kind;
    // The pieces (where they stand at the start of the line) and squares it's
    // about. Empty if it's about the position as a whole.
    Bitboard where = 0;
};
// Each kind at most once, with all its places together. The moves must be
// legal. The line should stop at a quiet position: see to_quiet_end.
std::vector<Event> find_events(const Board& start, const std::vector<Move>& line);

// Where the piece that makes each move stood at the start of the line, and
// where the piece on each square came from in the end (NO_SQUARE: promoted, or
// nothing there).
struct Trace {
    std::vector<Board> at;        // before each move, and at the end
    std::vector<Square> origin;   // of each move's piece
    std::vector<Square> victim;   // of each capture's victim; NO_SQUARE if none
    Square came[SQUARE_NB];
    Trace(const Board& start, const std::vector<Move>& line);
};
