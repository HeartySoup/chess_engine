#pragma once

#include "board.h"

// ---------------------------------------------------------------------------
// What the pawns make of the squares: which pawns are weak, and which squares
// a side can't guard with a pawn any more.
//
// Pawns never go back. So once the pawns next to a square have gone past it,
// or are gone, no pawn can ever guard it again: a hole. A piece of the other
// side that settles there can only be chased away by pieces. The same goes
// for pawns: one that no other pawn can protect has to be looked after by
// pieces.
//
// These are facts about the board, not opinions. Which of them matter is
// another question, and the board alone doesn't tell: a position has about 14
// holes, and strong play uses one in 17 of them. The plan (plan.h) looks at
// which ones the engine goes for.
// ---------------------------------------------------------------------------

// 0 = c's back rank, 7 = where c promotes.
constexpr int relative_rank(Color c, Square s) { return c == WHITE ? rank_of(s) : 7 - rank_of(s); }
Bitboard file_bb(int file);           // empty for files off the board
Bitboard ahead_of(Color c, Square s);  // all squares on the ranks ahead of s, as c moves
Bitboard neighbour_files(Square s);
Bitboard pawn_attacks_of(const Board& b, Color c);  // what c's pawns attack now

// Passed: no enemy pawn in front of it, on its file or the ones next to it.
// Of two on one file, only the front one counts.
bool is_passed(const Board& b, Color c, Square s);
Bitboard passed_pawns(const Board& b, Color c);

// Isolated: no pawn of its own side on the files next to it.
bool is_isolated(const Board& b, Color c, Square s);
// Backward: its neighbours have all gone ahead of it, so none can protect it,
// and an enemy pawn guards the square in front of it, so it can't follow.
bool is_backward(const Board& b, Color c, Square s);
// Weak: isolated or backward, and no enemy pawn in front of it on its file,
// so pieces can attack it down the file. (Not a passed pawn: that is a
// strength at least as often.)
Bitboard weak_pawns(const Board& b, Color c);

// The squares that no pawn of c can ever guard, wherever its pawns go.
Bitboard never_guarded(const Board& b, Color c);
// ... of these, the ones in c's own camp that a piece of the other side would
// like to stand on: c's third and fourth rank, without c's own pawns.
Bitboard holes(const Board& b, Color c);
// A hole of the other side, or a square just before its camp, that a pawn of
// c protects: the best place for a piece.
bool is_outpost(const Board& b, Color c, Square s);
