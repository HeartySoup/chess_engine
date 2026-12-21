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

// A finer word for a move, for the icons of the review, like the websites
// have. The bad ones are the judgments above. Of the others, a book move is
// one the list of openings has; the rest say how close it came to the best.
// NONE: not known (yet).
enum class Grade { NONE, BOOK, BEST, EXCELLENT, GOOD, INACCURACY, MISTAKE, BLUNDER };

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
    bool book = false;                   // the list of openings has it, and all moves before it
    std::optional<PositionScore> score;  // nothing until the engine has looked at it
    bool lookedCloser = false;           // take_doubtful has given it out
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
    Judgment judgment(int i) const { return judge(points_lost(i)); }
    // The positions that deserve a longer look, because a move there seems to
    // lose something: the one before the move and the one after it. Each is
    // given out only once. Ask again after every new score: it can raise
    // doubts about the next move too.
    std::vector<int> take_doubtful();

    // How often this side got this judgment.
    int count(bool white, Judgment judgment) const;

    // The grade of move i. A bad move is always graded by its judgment, even
    // if it's in the list of openings: those have a few traps too.
    Grade grade(int i) const;
    int count(bool white, Grade grade) const;

    // How well this side played, from 0 to 100: the average of its moves,
    // each worth 100 if it lost nothing and less the more it lost. Nothing
    // as long as none of its moves has both scores.
    std::optional<double> accuracy(bool white) const;

    // The game has changed: forgets the moves that aren't in its main line any
    // more, and everything after them.
    void keep_common(const Game& game);

private:
    // Both scores around move i are there.
    bool known(int i) const { return i >= 1 && positions[i - 1].score && positions[i].score; }
    // By how many points the player can expect less after move i. 0 if it's the
    // engine's own choice, or as long as one of the two scores is missing.
    double points_lost(int i) const;

    std::vector<ReviewedPosition> positions;
};

// Writes the review into the game: a symbol after each bad move (?! ? or ??)
// and the better line as a variation. A symbol somebody else already gave the
// move stays. Returns the symbols it added, as (node, symbol), to take them
// out again before another review.
std::vector<std::pair<int, int>> annotate(Game& game, const Review& review);
