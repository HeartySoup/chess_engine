#pragma once

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "board.h"
#include "evaluate.h"
#include "explain.h"
#include "move.h"
#include "theme.h"

// ---------------------------------------------------------------------------
// The game plan: what a side should be trying to do in a position, in words
// a player can use.
//
// The engine knows good moves but not why they're good. So the plan is read
// off the board: the engine plays the position out for a few moves, and this
// file looks at what the side's moves achieve ("ideas": a rook on the open
// file, a knight on a square no pawn can chase it from, a passed pawn on its
// way). An idea is only named if it really happens in the line, and lasts:
// to the end of the line, or at least a few moves.
//
// Tactics come first: if there's a winning line, or the opponent threatens
// one, explain.h tells it.
//
// How far to trust it is measured with tools/plan_check, in two ways. How
// often the engine, with ten times the time, really goes for what the plan
// says: see choose_ideas. And whether it's what chess teachers would call the
// idea: the Strategic Test Suite sorts positions by the idea behind their best
// move. On the half of it that wasn't used to improve the rules, when the
// engine found the best move, the plan named the suite's idea this often (and
// in brackets, how often it says the same in positions about something else):
//
//   undermining pawns 96% (14%), open files and diagonals 82% (38%),
//   pawn play in the center 81% (23%), knight outposts 75% (22%),
//   seventh rank 73% (2%), advancing the a-, b- and c-pawns 64% (31%),
//   the f-, g- and h-pawns 62% (25%), simplification 57% (12%),
//   square vacancy (weak squares) 50% (23%)
//   weak: center control 32% (38%), king activity 22% (0%: only the
//   endgame's king walks are known), offers to trade 13% (15%: only told when
//   ahead), bishop against knight 12% (2%)
// ---------------------------------------------------------------------------

enum class IdeaKind : int {
    CASTLE,          // brings the king to safety
    DEVELOP,         // knights and bishops off their first squares, in the opening
    OPEN_FILE,       // a rook or queen on a file without pawns of its own side
    DIAGONAL,        // a bishop on a diagonal where it does much more
    SEVENTH_RANK,    // a rook or queen on the opponent's second rank
    OUTPOST,         // a knight or bishop where a pawn protects it and no enemy pawn can ever chase it
    WEAK_SQUARE,     // a piece settles on a square of theirs that no pawn can guard any more
    INVADE,          // a rook or queen gets into the opponent's camp and stays there
    KNIGHT_CENTER,   // a knight in the middle of the board
    PUSH_PASSED,     // a passed pawn moves on
    MAKE_PASSED,     // a new passed pawn
    STOP_PASSED,     // a piece right in front of the opponent's passed pawn
    TARGET_PAWN,     // pressure on a weak pawn, or taking it
    WEAKEN_PAWNS,    // the opponent is left with a new weak pawn
    MAKE_HOLE,       // ... or with a new square no pawn can guard
    GUARD_PAWN,      // looks after a weak pawn of its own
    FIX_PAWN,        // ... or gets rid of it, by pushing or trading it
    TRADE_GUARD,     // trades the bishop that guards the weak squares of its color
    ATTACK_KING,     // more pieces aimed at the king
    PAWN_STORM,      // pawns run at the king
    TRADE_QUEENS,
    TRADE_PIECES,    // trades pieces when at least a pawn ahead
    PAWN_BREAK,      // a pawn attacks an enemy pawn, to open the position
    CENTER,          // pawns take space in the center
    WING_PAWNS,      // ... or on one side of the board
    BISHOP_PAIR,     // two bishops against fewer, by taking one of theirs
    ACTIVE_KING,     // in the endgame, the king joins in
    IMPROVE_PIECE,   // a piece gets to a square where it does much more
    WIN_MATERIAL,    // the line comes out ahead, without one clear blow
    COUNT
};
constexpr int IDEA_NB = int(IdeaKind::COUNT);
const char* idea_name(IdeaKind k);  // "Open file"

// Why an idea fits the position: see reasons.h.
struct Reason {
    std::string text;      // "Your knight on f3 can reach an outpost in one move"
    Bitboard squares = 0;  // to show on the board
    bool together = false;  // it and the one before it count for more than the two by themselves
};

struct Idea {
    IdeaKind kind;
    // What it's about: the file, the outpost, the weak pawn. Two lines that
    // share the kind and some of these squares have the same idea. Empty for
    // ideas that are about nothing in particular (castling, trading queens).
    Bitboard about = 0;
    Bitboard squares = 0;       // to show on the board
    std::vector<Move> moves;    // the side's moves that carry it out
    std::string text;           // "Put a rook on the open d-file: 15. Rd1."
    double weight = 0;          // how sure: see choose_ideas
    // Where it was seen: in what part of the best move's play-outs, of the other
    // good moves', in the line expected at first sight, and how many plies in.
    double inPlayed = 0, inOthers = 0;
    bool inExpected = false;
    int ply = 12;
    std::string goal, how;      // the two parts of the text: "Put a rook on the open d-file", "15. Rd1"
    Bitboard actors = 0;        // the pieces that make the moves, where they stand at the start
    std::vector<Reason> because;  // only in a finished plan; may be empty
    // What the side would lose without it, in points (0 to 1): see purpose.h.
    // Once it is `valued`; then nothing means that it comes by itself.
    bool valued = false;
    std::optional<double> worth;
};
bool same_idea(const Idea& a, const Idea& b);

// The ideas of the side to move at `start` that its moves in `line` carry
// out. Each move must be legal.
std::vector<Idea> find_ideas(const Board& start, const std::vector<Move>& line);

// The line up to its last quiet position: one where nobody is in check or
// can win material by a capture. What a position is worth, or what stands
// where, means little in the middle of a trade. The whole line if there is
// no such position.
std::vector<Move> to_quiet_end(const Board& start, std::vector<Move> line);
// Nothing can be won by taking, and nobody is in check.
bool is_quiet(const Board& b);

// One of the engine's lines, scored from the side to move's view.
struct PlanLine {
    LineScore score;
    std::vector<Move> moves;
};

// What the engine said about a position, for picking the ideas.
struct PlanLines {
    // The line it expects at first sight, for each of its best moves (best first).
    std::vector<PlanLine> expected;
    // Its best move played out move by move, a few times over with different
    // thinking times: what happens every time doesn't hang on one move.
    std::vector<std::vector<Move>> played;
    // Other moves that are about as good, each played out once.
    std::vector<std::vector<Move>> others;
};

// The ideas in these lines, the surest first. `weight` is how likely the idea
// is to be right: how often one found in as many lines, and as early, also
// showed in much stronger play from the same position.
std::vector<Idea> choose_ideas(const Board& start, const PlanLines& lines);
// From IDEA_LIKELY on, an idea is told as the plan; from IDEA_POSSIBLE on, as
// something that may come up. Below that it isn't told. On 400 game positions
// that weren't used for anything else, the likely ones were right 82% of the
// time (555 ideas, at least one in 74% of the positions), the possible ones
// 47% (261 ideas).
extern const double IDEA_LIKELY, IDEA_POSSIBLE;

// A weak pawn, or a weak square: a hole (see squares.h).
struct Weakness {
    Color owner = WHITE;
    bool pawn = false;
    Square square = NO_SQUARE;
    PieceType piece = KNIGHT;  // a hole: what the other side puts there ...
    bool there = false;        // ... or has there already
    double weight = 0;         // how likely the other side is to go for it
    std::string text;
};
// The weaknesses of both sides, those that matter most first: all weak pawns,
// and the holes that the other side is likely to use (WEAKNESS_LIKELY).
// `side` is the one the text calls "you".
std::vector<Weakness> find_weaknesses(const Board& start, const PlanLines& lines, Color side);
// On the same 400 positions as above, the other side did go for 82% of the
// likely holes (179) and 68% of the likely pawns (57).
extern const double WEAKNESS_LIKELY;
// Does the other side go for this weakness of `owner`? `at` is the position
// and the ones after each move of a line. It puts a piece on the hole that
// stays there for a move at least; it takes the pawn, or attacks it with more
// pieces in the end.
bool goes_for(const std::vector<Board>& at, Color owner, Square s, bool pawn);

// The whole plan for one side.
//
// There are two kinds of positions, and they need different explanations. In
// some, one move stands out: like in a puzzle, there's something to find, and
// everything else is clearly worse. In the others several moves are fine, and
// what counts is where the pieces should go: the plan is a target (theme.h).
struct GamePlan {
    // One move stands out: the next best is worse by at least STANDS_OUT, at
    // first sight and at a second look, move by move. Or it mates soon, or there
    // is no other legal move.
    bool puzzle = false;
    double ahead = 0;             // by how much it stands out, in points (0 to 1)
    bool onlyLegal = false;
    // What the best move wins, if `tactic` has nothing: at least a rook for a
    // piece, each time the position was played out, or a mate soon. Other moves
    // may be about as good.
    LineStory prize;
    std::vector<Move> prizeLine;
    std::vector<Theme> themes;    // the possible targets, the surest first
    Color side = WHITE;
    // The position the plan starts from, with the side to move. If it was the
    // other side's turn, that's after its best move.
    Board start;
    Move reply;                   // ... which was this one (null: it was the side's own turn)
    std::string replyText;        // "12... Nf6"
    bool over = false;            // the game is over there: nothing to plan
    LineScore score;              // from the side's view
    std::vector<Move> line;       // the best move, and how the game would go on
    std::vector<std::vector<Move>> played;  // ... each time it was played out; `line` is the first
    LineStory tactic;             // a clear win, if there is one ...
    std::vector<Move> tacticLine; // ... from `start`
    LineStory threat;             // what the other side would do if the side passed ...
    Board passed;                 // ... in this position
    std::vector<Move> threatLine;
    std::vector<Idea> ideas;      // the surest first, only those worth telling
    // What the best move is for: which of the ideas, or -1. It's the likely
    // one that the line starts with. In the Strategic Test Suite teachers named
    // the theme of each position: this one matched it in 80% of 245 positions
    // (86% of those where the best move itself starts it), the surest idea in
    // 61%, and the one worth most in only 42% of about as many.
    int purpose = -1;
    // Without a clear target (src/theme.h) it's the surest one, after five more
    // play-outs, and only if it's sure enough.
    bool purposeNow = false;      // the best move itself carries it out (or else it prepares it)
    std::vector<Weakness> weaknesses;  // of both sides, without the ones that the ideas are about already
    // What the evaluation gains by the end of the line, per part ("Mobility",
    // 35 centipawns), biggest first. Losses are negative.
    std::vector<std::pair<std::string, int>> gains;
};

// Makes a plan, one look of the engine at a time (as WinningLine does):
//
//   PlanBuilder p(position, side);
//   while (!p.done()) {
//       ...search p.position() with p.line_count() lines and p.nodes() nodes...
//       p.answer(lines);
//   }
//   p.plan()
class PlanBuilder {
public:
    // `before` and `last`: the position before the last move, and that move,
    // if there was one. Some tactics are only one because of it (a piece it
    // left undefended).
    PlanBuilder(const Board& position, Color side, const std::optional<Board>& before = std::nullopt, Move last = Move());

    bool done() const { return stage == DONE; }
    const Board& position() const { return now; }
    int line_count() const;
    int nodes() const;
    void answer(const std::vector<PlanLine>& lines);  // best first
    double progress() const;  // 0 to 1, roughly
    const GamePlan& plan() const { return result; }

    // How long the engine looks. The measurements were made with these.
    static constexpr int LOOK = 1000000, CLOSER = 200000, SECOND_LOOK = 800000;
    // About a pawn in an even game. Of the moves that stood out by this much in
    // 780 games between people, Stockfish agreed on 91%; with the first look
    // alone it was 79%.
    static constexpr double STANDS_OUT = 0.12;
    static constexpr int SOON_MATE = 5;  // moves
    static constexpr int PRIZE = 180;    // centipawns
    static constexpr int PLAY[] = {100000, 50000, 200000};  // per move, each time the best move is played out
    static constexpr int PLAY_OTHER = 100000;
    // No clear target after that: the best move is played out this often again.
    // Of the ideas in all of the first three, stronger play had 73%; of those
    // in all eight, 88%.
    static constexpr double PURPOSE_SURE = 0.7;
    static constexpr int PLAY_MORE[] = {120000, 150000, 250000, 300000, 400000};
    static constexpr int PLIES = 12;                        // how far

private:
    enum Stage { REPLY, FIRST_LOOK, SECOND, TACTIC, THREAT, PLAY_OUT, DONE };
    void start_plan();     // the side is to move in result.start
    void start_second();   // does the best move really stand out?
    void next_second();
    void start_tactic();
    void answer_tactic();  // the winning line is complete
    void start_threat();
    void answer_threat();
    void start_play();
    void find_prize();
    void next_play();      // sets up the next line to play out, or finishes
    void collect();        // sorts what has been played, and looks for targets
    bool show_line_with(const std::function<bool(const std::vector<Move>&)>& shows);  // the play-out that shows the plan goes first
    void rank_ideas();
    void choose_purpose();
    void finish();

    Stage stage = REPLY;
    Board now;
    GamePlan result;
    std::optional<Board> beforeStart;  // the position before result.start, and the move to it
    Move lastMove;
    std::optional<WinningLine> winning;
    PlanLines lines;
    struct Play { std::vector<Move> moves; int nodes; bool best; };
    std::vector<Play> plays;
    std::size_t playing = 0;
    bool more = false;          // playing PLAY_MORE
    std::vector<double> again;  // what each of the best moves is worth at the second look
};

// "Your knight can go to d5" as someone else would tell it: "White's knight
// can go to d5". `you` is the side that the text speaks to.
std::string in_names(const std::string& text, Color you);

// The plan in short, for the first line: "White is winning (+3.10)."
std::string plan_headline(const GamePlan& plan);
