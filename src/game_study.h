#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "explain.h"
#include "game.h"
#include "pass_test.h"
#include "plan.h"
#include "quiet.h"
#include "tactics.h"
#include "why_lost.h"

// ---------------------------------------------------------------------------
// Studying a whole game for one player: every mistake they made, and why it
// was one. It's what the review does, but without a window, and only for one
// side, so that many games can be studied one after the other. habits.h then
// looks for what keeps coming back.
//
// The steps:
//   1. a quick look at every position, from the end of the game to its start
//      (as the reviewer does, and for the same reason: see gui/reviewer.h)
//   2. a longer look around every move of the player that seems to lose
//      something. A mistake is what loses 0.1 points or more, as in the review
//   3. for each mistake the same questions as on the review card: is there a
//      tactic (explain.h)? If not, what does it lose, and why (why_lost.h)?
//      Or did something have to be done at once?
//
// The card takes about 15 seconds for a mistake without a tactic: it plays
// everything out several times, and tries to do without ideas. That's too long
// for hundreds of games. Here there are just two looks at each position, a
// short and a long one, and what they expect to happen must agree.
//
// Measured by tools/study_check on 529 mistakes that nothing here was chosen on.
// Stockfish calls 92% of them mistakes, too. It agrees that a tactic is allowed
// in 87%, that it was a threat before in 97% (that it wasn't: 80%), that the
// move loses something in 84%, and with the reason in 87%.
//
// All looks have a number of nodes, not a time. So the same game always gives
// the same result, and how busy the computer is makes no difference.
// ---------------------------------------------------------------------------

struct StudiedMistake {
    int ply = 0;          // how many moves were played before it, by both sides
    double lost = 0;      // in points: what a win is worth is 1
    // How much of that the opponent had only just given away: they made a
    // mistake, and this move didn't use it.
    double gift = 0;

    // A tactic that the opponent has after it, and one that the player had
    // instead. (Then there may be no names for it: just "wins a rook".)
    bool allowed = false, missed = false;
    int allowedMate = 0, missedMate = 0;  // in so many moves, or 0
    std::vector<Motif> allowedBy, missedBy;
    // The opponent's tactic was there before the move already: if the player
    // had passed, it would have started the same way, or won the same piece.
    bool wasThreat = false;

    // Without a tactic: it loses something (PlainLoss), or doesn't win something.
    bool loses = false, leaves = false;
    std::optional<LossCause::Kind> cause;  // of the loss
    // It loses nothing, but passing would have been no worse: something had to
    // be done at once (as PassTest::URGENT).
    bool urgent = false;

    std::string best;        // the better move: "12. Nf3"
    std::string text;        // what there is to say about it
    std::vector<Move> line;  // ... and to show: the opponent's answer, up to where it's won
};

struct StudiedGame {
    std::string white, black, date, result;  // as the PGN has them
    bool playerWhite = true;                 // whose mistakes these are
    int rating = 0, opponentRating = 0;      // 0: not known
    Board start;
    std::vector<Move> moves;
    // What the player can expect in every position, 0 to 1: one more than there are moves.
    std::vector<double> points;
    std::vector<double> lost;                // by each move; 0 for the opponent's
    std::vector<StudiedMistake> mistakes;

    const std::string& player() const { return playerWhite ? white : black; }
    const std::string& opponent() const { return playerWhite ? black : white; }
    bool by_player(int ply) const { return (start.side_to_move() == WHITE) == (ply % 2 == 0) ? playerWhite : !playerWhite; }
    Board board_at(int ply) const;           // after so many moves
    // Which game it is: the same for the same game, however it was loaded.
    std::string key() const;
};
// The key of a game that isn't studied yet.
std::string study_key(const Game& game, bool playerWhite);

// Several lines of text, for a file; and back. Nothing if it can't be read.
std::string write_study(const StudiedGame& game);
std::vector<StudiedGame> read_studies(const std::string& text);

// Used like PlanBuilder: search position() with line_count() lines and
// nodes() nodes, and give the lines to answer(), until done(). If fresh(),
// the engine should forget what it knows first.
class GameStudy {
public:
    // Of the main line.
    GameStudy(const Game& game, bool playerWhite);

    bool done() const { return stage == DONE; }
    const Board& position() const;
    int line_count() const;
    int nodes() const;
    bool fresh() const { return forget; }
    void answer(const std::vector<PlanLine>& lines);
    double progress() const;  // 0 to 1, roughly

    const StudiedGame& result() const { return game; }

    static constexpr int FIRST_LOOK = 50000, SHORT_LOOK = 200000, LONG_LOOK = 600000;
    static constexpr double DOUBTFUL = 0.06;  // after the first look
    static constexpr double AS_BAD = 0.1;     // passing is no worse, up to this part of what was lost

private:
    enum Stage { SCAN, CLOSER, GIFT, ALLOWED, MISSED, PASSED, DONE };
    // What is expected after the short look, and after the long one.
    struct Looks { std::vector<Move> line[2]; };
    void next_position();   // SCAN
    void find_mistakes();   // ... after CLOSER
    void next_mistake();
    void go_on();           // the stage is finished with this mistake
    void start_line(Stage which);
    void end_line();
    void passed();          // PASSED: all looks are there
    bool was_threat() const;
    void explain_loss();

    StudiedGame game;
    std::vector<Board> boards;     // after so many moves
    std::vector<Move> bestMoves;   // in each position, as far as it's known
    std::vector<Looks> looks;      // ... of the positions that got a closer look
    Stage stage = SCAN;
    bool forget = true;
    int at = 0;                    // SCAN, GIFT: the position
    bool longLook = false;         // CLOSER, PASSED: the second of the two
    std::vector<int> closer;       // positions that need them, the last one first
    std::vector<int> doubtful;     // the moves they are for
    std::size_t mistake = 0;       // in game.mistakes
    std::optional<WinningLine> line;
    Board pass;                    // PASSED: the position if the player had passed,
    Looks passLooks;               // ... how it would go on,
    double passPoints = 0;         // ... and what the player could expect
};
