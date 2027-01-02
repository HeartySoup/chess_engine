#pragma once

#include <string>
#include <vector>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// What there is to see on the board before anybody thinks of a move: files,
// weak pawns and squares, pieces that can't move, who has more pieces on which
// side, who can open the position and where.
//
// Each is a few words long, so that several can stand next to each other. The
// ones that the best line does something about (link_sights) matter most, and
// are shown like that. How often such a thing really matters was counted in
// Stockfish's lines (tools/sights_check.cpp): see `weight` in sights.cpp.
// ---------------------------------------------------------------------------
struct Sight {
    enum Kind {
        OPEN_FILE,     // no pawns on it: who has it?
        HALF_FILE,     // no own pawn on it, and one of theirs that needs protecting
        WEAK_PAWN,     // no other pawn can protect it
        PASSED_PAWN,   // no enemy pawn can stop it
        WEAK_SQUARE,   // no pawn can guard it any more, and a piece can get there
        STUCK,         // a knight, bishop or rook with next to nowhere to go
        AT_HOME,       // several pieces that haven't moved
        RIM_KNIGHT,    // a knight at the edge
        PINNED,        // it can't move without losing what's behind it
        LOOSE,         // nothing protects it
        TARGET,        // attacked as often as it's protected
        OVERWORKED,    // it has to protect two things at once
        KING_OPEN,     // few pawns in front of a king
        KING_ALONE,    // more attackers than defenders near a king
        KING_MIDDLE,   // it hasn't castled, and lines can open there
        WING,          // more pieces on one side of the board
        MAJORITY,      // more pawns on one side of the board
        PAWN_BREAK,    // a pawn can attack another one
        TENSION,       // two pawns can take each other
        CRAMPING,      // a protected pawn far ahead takes squares away
        LOCKED,        // the pawns in the center block each other
        CHASED,        // a pawn can attack this piece
        BACK_RANK,     // a king that can't step off its back rank
        COUNT
    } kind;
    Color good;             // whom it helps
    std::string name;       // "Weak pawn on c7"
    std::string detail;     // "no pawn can protect it"
    Bitboard squares = 0;   // to show on the board
    Bitboard about = 0;     // the pawn, the piece, the file: what a move has to do with
    std::vector<Move> moves;  // PAWN_BREAK, CHASED: that pawn move
    double weight = 0;      // how much it matters, before anything is known about the best line
    int when = -1;          // which own move of the line uses it (0: the best move); -1: none
    Move used;              // that move
};
const char* sight_name(Sight::Kind k);  // for the tools

// Everything there is to see, for both sides, what matters most first. The names
// say "Black's", or "your" to `you`.
std::vector<Sight> sights_of(const Board& b, Color you);

// Does this move of the side to move do something about it?
bool uses(const Board& at, Move m, const Sight& s);
// Fills in `when` and `used`, for the first `moves` own moves of the line, and
// puts those that are used first.
constexpr int SIGHT_MOVES = 4;
void link_sights(const Board& start, const std::vector<Move>& line, std::vector<Sight>& all, int moves = SIGHT_MOVES);
