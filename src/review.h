#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "game.h"
#include "move.h"

// ---------------------------------------------------------------------------
// Reviewing a game: which moves were mistakes?
//
// The engine can't say "this move was bad", it only gives scores to
// positions. But a move is bad if the player stands worse after it than
// before it, so two scores are enough: the one before the move, which assumes
// the best move is played, and the one after the move that was played.
//
// They are compared in points: how many the player can expect from the game,
// from 0 (a sure loss) to 1 (a sure win). Centipawns wouldn't be fair. Losing
// a pawn in an even game hurts, but going from +9 to +8 changes nothing.
//
// This file only has the rules. Asking the engine for the scores is the job
// of gui/reviewer.h.
// ---------------------------------------------------------------------------

enum class Judgment { FINE, INACCURACY, MISTAKE, BLUNDER };

// By how many points the player can expect less after the move.
Judgment judge(double pointsLost);

// What the engine says about one position.
struct PositionScore {
    double points = 0.5;     // what White can expect, from 0 to 1
    std::string text;        // the score for people: "+0.35", "#3", or "1-0" if the game is over
    std::vector<Move> best;  // the best move, and how the game would go on. Empty if the game is over
    std::string bestText;    // the best move for people: "12... Nf6"
};

struct ReviewedPosition {
    int node = Game::ROOT;               // the move that led to this position
    Move played;                         // ... as a move (the null move for the starting position)
    std::string move;                    // ... and as text: "12... Qh4"
    bool whiteMoved = false;             // it was White's move
    std::optional<PositionScore> score;  // nothing until the engine has looked at it
};

// The main line of a game, with the score of every position in it as far as
// they are known.
class Review {
public:
    Review() = default;                  // of nothing
    explicit Review(const Game& game);   // no scores yet

    // Position 0 is the start, and move i leads from position i - 1 to i.
    int size() const { return int(positions.size()); }
    const ReviewedPosition& at(int i) const { return positions[i]; }
    int index_of(int node) const;  // -1 if the review doesn't have this move

    void set_score(int i, PositionScore score) { positions[i].score = std::move(score); }

    // What to think of move i. FINE if it's the engine's own choice, or as long
    // as one of its two scores is missing.
    Judgment judgment(int i) const;
    // How often this side got this judgment.
    int count(bool white, Judgment judgment) const;

    // The game has changed: forgets the moves that aren't in its main line any
    // more, and everything after them.
    void keep_common(const Game& game);

private:
    std::vector<ReviewedPosition> positions;
};

// Writes the review into the game: a symbol after each bad move (?! ? or ??)
// and the better line as a variation. A symbol somebody else already gave the
// move stays. Returns the symbols it added, as (node, symbol), to take them
// out again before another review.
std::vector<std::pair<int, int>> annotate(Game& game, const Review& review);
