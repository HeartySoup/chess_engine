#pragma once

#include <map>
#include <string>
#include <vector>

#include "board.h"
#include "line_words.h"
#include "move.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// Which pieces matter most here, and which don't matter at all? A pawn is worth a
// pawn, and a bishop three, but only on average. So one piece at a time is taken
// off the board, and the engine says how much is really lost:
//
//   KEY_PAWN     a pawn that is worth well over two pawns, and why: what it keeps out,
//                or protects, or whose way it blocks
//   IN_THE_WAY   a pawn that its own side would rather be without
//   PASSENGER    a piece that hardly does anything: without it little would change
//
// Why it matters has to be seen on the board, and is put to the test as well: if a
// pawn matters because it shuts a bishop out, then without that bishop it should
// matter far less. What has no such reason isn't told.
//
// A pawn next to the enemy king (king_danger.h) has its own test: it is worth clearly more
// than a pawn, and clearly less once the queens are off. Stockfish agreed in 34 of 35. If
// the queens make no difference: 81 of 93. On fresh games: 10 of 12.
// (It takes a long look: in a short one most of them are worth no more than any pawn.)
//
// Dropped: "it shelters the king" (13 of 16) and "it's a passed pawn" (4 of 6).
//
// Dropped: a knight or bishop that is worth a rook (take both off, and nothing is
// lost). Stockfish said the same in 10 of 10, but half of them were accidents: the
// rook was missing somewhere else.
//
// The first look at everything is short, and what stands out gets a long one.
//
// Measured with tools/key_check, on games that nothing was tuned on (1071 quiet
// positions, 5% with something): Stockfish agrees with the worth and with the reason
// in 57 of 60. Key pawns 15 of 15, pawns in the way 27 of 28, passengers 15 of 17.
//
// Used like PlanBuilder: search position() with one line and nodes() nodes, and
// give the lines to answer(), until done().
// ---------------------------------------------------------------------------
struct KeyPiece {
    enum Kind { KEY_PAWN, IN_THE_WAY, PASSENGER } kind = KEY_PAWN;
    // What can be seen of it on the board.
    enum Why {
        NONE,
        STANDS_THERE,  // the others would like to have its square
        BLOCKS,        // it stands in the way of `piece`
        KEEPS_OUT,     // it guards `about`, where `piece` would like to go
        PROTECTS,      // it protects what stands on `about`
        SHUTS,         // a line of `piece` would go on through it, to `about`
        STOPS,         // without it the pawn `piece` would be a passed pawn
        TAKES_SQUARE,  // it takes `about` away from the king: a queen there would be mate
        SHUT_IN        // PASSENGER: hardly a square to go to
    } why = NONE;
    Square square = NO_SQUARE;
    bool own = false;          // it belongs to the side to move
    Square piece = NO_SQUARE, about = NO_SQUARE;
    int worth = 0;             // centipawns, for the side that has it
    int alone = 0;             // ... if `piece` weren't there
    LineScore now, then_;      // TAKES_SQUARE: the scores with it and without it, for the side to move
    Board without;             // the board without it
    Move then;                 // what becomes strong there. Null if it isn't the first move
};
// The usual worth of a kind of piece, measured in the same way (centipawns): the middle
// of 1,000 pieces, tools/key_check with "usual". It's less than one would think: like
// Stockfish, the neural network counts less and less once one side is clearly ahead.
int usual_worth(PieceType t);

// In words, for "you" (the side to move). `name`: "White's key pawn on h3"; `text`:
// "it keeps your knight on f6 out of g4. It's worth over two pawns here.";
// `does`: what the best move does about it, "attacks it", or empty.
struct KeyWords { std::string name, text, does; Bitboard squares = 0; bool good = false, used = false; int by = 0; };  // `by`: which move of the line does it
KeyWords key_words(const Board& start, const KeyPiece& k, const std::vector<Move>& line);

class KeyFinder {
public:
    explicit KeyFinder(const Board& start);
    bool done() const { return finished; }
    const Board& position() const { return wanted; }
    int line_count() const { return 1; }
    int nodes() const { return size; }
    void answer(const std::vector<PlanLine>& lines);
    double progress() const { return finished ? 1 : std::min(0.95, double(answers.size()) / 40); }
    const std::vector<KeyPiece>& result() const { return found; }

    static constexpr int LOOK = 100000, SURE = 800000, TEST = 200000;  // nodes
    // Centipawns. Small effects are not to be trusted: with 200 and -25 only 54 of 64
    // were right on fresh games. (Own pawns need more: 7 of 10 above 250.)
    static constexpr int KEY = 230, OWN = 330;
    static constexpr int AT_KING = 120, LOST = 450;     // a pawn next to their king; and with such a score it doesn't matter either
    static constexpr int WAY = -75;                     // so much better without it
    static constexpr double LAZY = 0.5;                 // of what such a piece is usually worth
    // Without the reason not more than that is left of it. The stricter, the more
    // often all of it is right: a key pawn 45 of 50 with 0.65, 39 of 43 with 0.5, 33
    // of 35 with 0.4. For a pawn in the way it makes no difference (34 of 36).
    static constexpr double PROVES = 0.4, PROVES_WAY = 0.65, PROVES_KING = 0.7;
    static constexpr int TACTIC = 500;                  // more than that isn't the pawn: something is won at once

private:
    struct Missing {};  // as in Commentator (commentary.h)
    const PlanLine& ask(const Board& at, int nodes);
    void study();
    Board start, wanted;
    int size = 0;
    bool finished = false;
    std::map<std::string, PlanLine> answers;
    std::vector<KeyPiece> found;
};
