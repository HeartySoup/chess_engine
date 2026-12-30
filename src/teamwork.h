#pragma once

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "board.h"
#include "move.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// A plan isn't about one piece. Who takes part, who doesn't yet, and how long
// does that last? That is what makes a plan urgent: "Black's rook on a8 and
// knight on b8 aren't playing yet" is a reason to do something now, and not
// ten moves later.
//
// That a piece is still at home is easy to see. Whether it matters is found out
// by waking it: it's put where it would like to be (the engine tries the squares
// that it can get to), and the board is looked at again. What changes is what the
// sleeping pieces cost, and the moves they need are how long it lasts.
//
// Used like PlanBuilder: search position() with one line and nodes() nodes,
// and give the lines to answer(), until done(). tools/team_check measures it.
// ---------------------------------------------------------------------------
struct Sleepers {
    Color side = WHITE;
    std::vector<std::pair<Square, Square>> woken;  // from where, and to where they'd like to go
    int moves = 0;       // that takes, if nobody is in the way
    int gain = 0;        // for that side, in centipawns: the smaller one of two looks
    double points = 0;   // the same in points (0 to 1)
};
// Is it worth telling?
bool matters(const Sleepers& s);
// The board with them awake.
Board awake(const Board& calm, const Sleepers& s);
// Knights and bishops on their first squares, and rooks shut in in the corner.
Bitboard asleep(const Board& b, Color c);

class Waker {
public:
    // The side to move is the one that makes the plan.
    explicit Waker(const Board& calm);

    bool done() const { return finished; }
    const Board& position() const { return wanted.at; }
    int line_count() const { return 1; }
    int nodes() const { return wanted.nodes; }
    void answer(const std::vector<PlanLine>& lines);
    double progress() const { return finished ? 1 : reached; }
    const std::optional<Sleepers>& theirs() const { return other; }
    const std::optional<Sleepers>& ours() const { return own; }

    static constexpr int GLANCE = 8000, LOOK = 300000, CONFIRM = 1000000;  // nodes
    static constexpr int PIECES = 3;     // woken at once
    // Centipawns, in both looks. How much exactly isn't said: Stockfish sees at
    // least half of it in only 3 of 4 cases. That it costs something is sure:
    // 65 of 65 from 100 on, 27 of 30 between 70 and 100.
    static constexpr int WORTH = 80;
    static constexpr int DECIDED = 600;  // then it makes no difference any more

private:
    struct Question { Board at; int nodes = 0; };
    struct Missing {};  // as in Commentator (commentary.h)
    int worth(const Board& b, int nodes);
    std::optional<Sleepers> wake(Color side);
    void find();

    Board start;
    std::map<std::string, int> answers;
    Question wanted;
    double reached = 0;
    bool finished = false;
    std::optional<Sleepers> other, own;
};

// What a plan achieves. The engine plays the position out a few times (PlanBuilder),
// each time a little differently. Which square a piece goes to changes from game to
// game, and Stockfish does the same in only half of the cases. But some results
// come every time, and those are what the side is after. Of the results that came
// in all of the engine's games, Stockfish's games brought as well (2 of 3 games,
// 114 positions):
//
//   a piece is won          19 of 20        a pawn is won        20 of 24
//   a piece is driven off   20 of 25
//
// Not told, as it was mostly chance: a rook gets a file (4 of 11), a piece gets
// forward (7 of 13) or gets more room (12 of 26), queens or pieces are traded
// (16 of 28), a pawn gets to the center or a passed pawn runs (too few to know).
struct Aim {
    enum Kind { WINS_PIECE, DRIVES_OFF, WINS_PAWN, COUNT } kind = COUNT;
    Square at = NO_SQUARE;    // the piece it's about, where it stands now
    int soonest = 0;          // after how many own moves at the earliest
    double share = 0;         // of the games: all of them, or for DRIVES_OFF at least 3 of 4
    // Which own pieces attack it in most of the games, where they stand now.
    Bitboard team = 0;
};
// How soon counts most: what came within two own moves in one of the games came
// true for Stockfish in 43 of 47, and what took three or more in only 7 of 15.
// So nothing that is further away is told (SOON; one more for a piece that is
// driven away: it leaves only after the move that attacks it).
constexpr int SOON = 2;
// The surest and most important first. The side to move at `start` has the plan.
std::vector<Aim> find_aims(const Board& start, const std::vector<std::vector<Move>>& games);
// But the engine's own games mostly go one way, and the other side may have another
// good answer. So the position after the best move gets a look of its own, with
// ANSWERS lines: an aim that came true against each good answer came true for
// Stockfish in 39 of 41 cases, any other one in only 10 of 17.
constexpr int ANSWERS = 4, ANSWER_NODES = 4000000;
constexpr double GOOD_ANSWER = 0.08;  // points (0 to 1) worse than the best one
// (Against the best answer only, a plan can still be told, but it has to say so:
// then the same is asked one move later, after that answer.)
// The moves up to there (the best move, or that, the best answer and the next
// move) with each good answer, from those lines.
std::vector<std::vector<Move>> good_answers(const std::vector<Move>& before, const std::vector<PlanLine>& after);
// Only those aims that come true in each of them. None without answers.
std::vector<Aim> holding(const Board& start, std::vector<Aim> aims, const std::vector<std::vector<Move>>& answers);
// Does this line bring it as well?
bool brings(const Board& start, const std::vector<Move>& line, const Aim& aim);

// How much of what the side does in the engine's own games goes at their king
// (0 to 1): moves that give check, take next to it, or bring one more piece to
// aim at the squares around it. Answers to a check and taking back don't count.
double king_share(const Board& start, const std::vector<std::vector<Move>>& games);
// From here on the attack is what the position is about.
constexpr double KING_SHARE = 0.6;

// "Black's knight on b8 and rook on a8 aren't playing yet. If they were ..."
// `you` is the side that the text speaks to; `cp` is how it stands for that side.
std::string sleepers_text(const Board& calm, const Sleepers& s, Color you, int cp);

// An aim as a plan: what to do, why it matters, and what each move of the line
// adds to it. `line` is the best line from `start`, the one that is told; the aim
// has to come true in it, and not with the very first move (what that one does is
// told anyway). All of it can be checked on the board: a move attacks the target,
// opens a line to it, takes what protects it, makes room, or is on the way.
struct TeamPlan {
    std::string goal;      // "Drive the knight on g4 away."
    std::string why;       // "It's the only piece Black has near your king."
    std::string together;  // "**14. Nf4** makes room for the pawn on h2: on h3 it attacks the knight."
    Bitboard squares = 0;
    std::vector<Move> moves;
    std::vector<Aim> aims;
};
std::optional<TeamPlan> team_plan(const Board& start, const std::vector<Move>& line, const std::vector<Aim>& aims);

// Which moves of the line bring those pieces out: "**16. Be3** brings the bishop out."
std::string joining_text(const Board& start, const std::vector<Move>& line, Bitboard who);
