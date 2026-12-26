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
// The facts are true, but do they matter? In 419 positions from games, played on
// by Stockfish, a target piece was taken in 21% (a piece without any label: 3%), a
// target pawn in 11% (3%), a pinned piece in 26%, a trapped one in 19%, a weak
// pawn in 16%. But a loose piece only in 2%, so those are shown only when a
// puzzle is about them. (tools/label_check)
// ---------------------------------------------------------------------------
struct BoardLabel {
    enum Kind {
        HANGING,        // it can be won right now                           (tried out)
        POISONED,       // it looks as if it can be taken, but that's bad    (tried out)
        BADLY_GUARDED,  // it looks protected, but it can be won             (tried out)
        MISPLACED,      // it would do much more on another square           (tried out)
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
const char* label_name(BoardLabel::Kind k);     // "Poisoned"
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
