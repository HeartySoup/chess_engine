#pragma once

#include <string>
#include <vector>

#include "board.h"
#include "move.h"

// ---------------------------------------------------------------------------
// What is on the board? Before a strong player thinks of a plan, they see what
// the position offers: a knight that is pinned, a pawn that is attacked as
// often as it's protected, a rook that does nothing. This file gives pieces
// and squares such a word (a label), with what the word means and why it's
// true here.
//
// Two kinds:
//
//   facts         are read off the board: board_labels()
//   tried out     need the engine, as counting attackers doesn't tell whether
//                 a piece can really be won: see board_study.h
//
// The reason that is easily missed goes into `hidden`: a pawn that seems to
// protect something, but can't, because it's pinned.
//
// The facts are true, but do they matter? In 1,200 positions from games that
// were never used for anything else, played on by Stockfish for 12 moves (6 of
// each side), this often a labelled piece was taken:
//
//   pieces   target 22%, pinned 36%, trapped 18%, attacker 17%, unstable 11%
//            (without any label: 3%)
//   pawns    target 12%, weak 15%, overextended 25%, tension 33%, cramping 7%
//            (without any label: 3%)
//
// Overextended was too wide at first: it also stood at pawns that nobody can get at, and
// at a pawn on h6 next to a castled king, which is a strength. Counted again in 556
// positions with such a pawn: overextended 45%, cramps king 16% (an a- or h-pawn 7%),
// neither of them any more 18%, all others 5%.
//
// A pawn break was played in 18%, an unstable piece chased away by that very
// pawn in 26%, and the waiting rook went to its file in 19%.
//
// A loose piece is taken in 3%, no more than any other, so those are shown only
// when a puzzle is about them. Tried out and left away, for the same reason: a
// knight on the rim, doubled and isolated pawns, the base of a pawn chain,
// pieces still at home. (tools/label_check)
// ---------------------------------------------------------------------------
struct BoardLabel {
    enum Kind {
        HANGING,        // it can be won right now                           (tried out)
        BADLY_GUARDED,  // it looks protected, but it can be won             (tried out)
        MISPLACED,      // it would do much more on another square           (tried out; only told if the line brings it there)
        TARGET,         // as many attackers as protectors
        PINNED,         // it can't move without losing what's behind it
        OVERWORKED,     // it has to protect two things at once
        TRAPPED,        // it has no safe square to go to
        LOOSE,          // nothing protects it
        STUCK,          // it can do hardly anything
        STRONG,         // it stands where it can't be chased away, or does a lot
        WEAK_PAWN,      // no other pawn can protect it
        PASSED_PAWN,    // no enemy pawn can stop it
        EXPOSED_KING,   // little stands between it and the enemy pieces
        WEAK_SQUARE,    // a square that can't be guarded, or only seems to be
        TENSION,        // a pawn that an enemy pawn can take, and the other way round
        OVEREXTENDED,   // a pawn that went far ahead, and no pawn protects it
        CRAMPING,       // the same, but protected: it takes room away
        AT_KING,        // a pawn right next to the enemy king that takes a square away from it (king_danger.h)
        UNSTABLE,       // a pawn can chase it away
        ATTACKER,       // it aims at squares next to the enemy king
        KINGS_GUARD,    // it protects the squares next to its king
        PAWN_BREAK,     // this pawn can go and attack an enemy pawn
        FUTURE_PASSER,  // it can become a passed pawn: nothing stands in front, and it has enough help
        FREE_FILE,      // a rook that can go to an open file
        FORK_SQUARE,    // from here two things can be attacked at once           (tried out)
        LINED_UP,       // two pieces on one line: attack one, win the other      (tried out)
        BACK_RANK,      // the king can't step off its back rank (back_rank.h)
        COUNT
    } kind;
    Square square;
    Color good;                // whom it helps
    double weight = 0;         // how much it matters: only to choose and sort
    std::string here;          // why it's true here
    std::string hidden;        // what is easily missed about it; or empty
    Bitboard squares = 0;      // to show on the board with it
    std::vector<Move> moves;   // the same: how it's done, the first by `good`
    bool tried = false;        // the engine tried it out
};
// That a piece would do more somewhere else is true for most pieces in most games, and
// says nothing by itself: it only helps if it gets there. Does the line bring the piece
// of this label to its better square?
bool gets_there(const Board& b, const BoardLabel& l, const std::vector<Move>& line);
const char* label_name(BoardLabel::Kind k);     // "Pinned"
const char* label_meaning(BoardLabel::Kind k);  // what the word means, for any position

// The facts, for both sides, those that matter most first. A piece can have
// more than one.
std::vector<BoardLabel> board_labels(const Board& b);

// A piece that can't leave without losing what stands behind it: the king, or
// something worth more than the attacker, or that nothing protects.
struct Pin { Square piece, behind, by; };
std::vector<Pin> pins_on(const Board& b, Color c);  // pieces of `c`

// How often `s` is attacked by `c`, also by a rook behind a rook.
int count_attackers(const Board& b, Square s, Color c);
// "it's attacked twice, and protected once" and the like, for a piece that can be won.
std::string count_text(const Board& b, Square s);
// If a protector of `s` can't really protect it: which one, and why. The whole
// sentence, or empty. `squares`: what to show with it.
std::string paper_guard(const Board& b, Square s, Bitboard* squares = nullptr);
