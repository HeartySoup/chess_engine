#pragma once

#include <optional>
#include <string>
#include <vector>

#include "bitboard.h"
#include "board.h"
#include "imbalance.h"
#include "key_target.h"
#include "move.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// The whole plan: not one idea, but what the game is about from here on. What will
// happen, why the board allows it, how the pieces work together for it, and what you
// have in the end.
//
// How to find that without guessing? The best move is played out six times, twelve
// moves deep, each time with another amount of thinking. What happens in EVERY one of
// these games isn't chance: it follows from the position. Measured on 355 positions
// from games between people, against Stockfish playing the same positions out (4 games
// each, tools/whole_check):
//
//   it happens in 6 of our 6 games: also in 81% of Stockfish's games
//                 5 of 6            61%
//                 3 of 6            42%
//
// Some things are surer than others. In 6 of 6: which pieces take part 90%, their king
// loses pawns in front of it 84%, the queens stay on 89%, a pawn falls 71%, one of
// THREE weak pawns falls 93%. But on which square a piece ends up only 57%: so pieces
// are named, and squares only if the line that is told goes there.
//
// An attack on the king is only called that if 35% of the moves go at it, or 23% if the
// board gives a reason (15% if the pawn that it's all about stands in front of an unsafe
// king): Stockfish went for the king as well in 14 of 16. Never against a king that simply
// castles, or without queens.
//
// The second question: who has what, and does it last? Of what one side had more of, this
// much was still there after twelve moves of Stockfish against itself (429 positions):
//
//   material 70%, a passed pawn 64%, two bishops 42%, better pawns 35%, better rooks 31%,
//   an unsafe king 31%, better knights and bishops 22%, space 17%, development 13%
//
// So some advantages stay, and others fade. That's what a plan is about: use what fades
// while it's there, to get something that stays. And if yours stays and theirs fades, the
// time is on your side. For one position the games say which it is: gone in 6 of 6 is
// right in 88-90%, still there in 6 of 6 in 95% (material), and material that is won in
// 6 of 6 in 83%. (Not a law, though: on average what fades only gets less, and brings
// material in 27% against 22%. So it's only told where the games show it.)
//
// Still there in so many of our six games -> in Stockfish's (470 positions):
//
//                       0/6    1/6    5/6    6/6
//   material            12%    15%    73%    93%
//   development         12%    16%
//   space               15%    14%
//   better rooks        19%    23%    54%
//   an unsafe king      14%    29%    54%
//   knights and bishops 14%    27%    25%
//
// Twelve games instead of six, with one exception allowed: hardly better (what fades is
// gone in 93% instead of 90%), and twice the time.
//
// The third is time. The other side gets a free move: is the lead gone? Then it's a head
// start. Ours says so in 31 positions, and Stockfish agreed in 26 (and in none of them
// did the lead stay). If it's still there, there is no hurry: 15 of 17.
//
// A rook more against knights and bishops (136 fresh positions): each open file is worth
// about a third of a pawn to the side with the rook. So there the planner tries each pawn
// push that could open one.
//
// All sentences together, 424 positions, each right if it comes true in half of
// Stockfish's games: what fades is gone 262 of 278, pieces come out 55 of 56, castling 19
// of 19, material stays 22 of 26, and comes back 21 of 21, who attacks the king 35 of 39,
// one of the weak pawns falls 11 of 14, material is won in the end 17 of 22. (The last two
// are the weakest: so it says "can hardly hold" and "if it works".)
//
// Tried and dropped:
//   - "their pieces are stuck, so you're better". Stuck pieces put on ordinary squares
//     are worth nothing more on average (62 without a safe move: +6 centipawns), and in
//     the position this began with it even made things worse: the knight without a move
//     protected a pawn. What's true is that such pieces can't come to help in time, and
//     only that is told.
//   - to count who can get to the king: hardly says whether strong players attack it
//     (correlation 0.19; how weak the king's cover is says more, 0.28).
// ---------------------------------------------------------------------------

// Something that happens in the games, for one side.
struct Happening {
    enum Kind {
        PAWN,    // takes the pawn on `about` for nothing
        COVER,   // the other king loses a pawn in front of it
        JOINS,   // the piece from `about` gets at the other king
        MOVES,   // the piece from `about` moves
        PUSH,    // the pawn on `about` moves
        BREAK,   // a pawn attacks a pawn: `about` is the square it goes to
        CASTLES,
        OPENS,   // the file of `about` has no pawns any more
        QUEENS_GO, QUEENS_STAY,
    };
    Kind kind;
    Square about = NO_SQUARE;
    int times = 0;    // in so many of the games
    double when = 0;  // the ply when it happens first, on average
};

// What one side has more of (imbalance.h), now or in the end.
struct Asset {
    Imbalance what;
    bool now = false;  // it's there already
    int times = 0;     // in so many games it's there after twelve moves
};

struct WholePlan {
    Board start;  // the first moment when nothing is being taken: `first` moves into the line
    int first = 0;
    std::vector<std::vector<Move>> games;  // from `start`, each with the move of the line first
    std::vector<Happening> yours, theirs;  // what happens in all of them but one at least, the soonest first
    // The other side's weak pawns: in every game at least one of them falls, though it's
    // not always the same one. Or a single one that falls each time. (Not what the first
    // two moves take: that's no plan.)
    Bitboard falls = 0;
    // The same for your own.
    Bitboard lost = 0;
    int net = 0;  // points of material (a pawn is 1) that you win at least, in all games but one
    double atKing = 0;  // the part of your moves that is about their king
    std::vector<Asset> assets;  // of both sides, what is worth most first
    // With a free move for the other side: the score from your side, and what it would play.
    int now = 0, passed = 0;
    std::vector<Move> reply;
    // One rook more, against knights and bishops: rooks need open files. The pawn pushes
    // that are about as good as the best move, and the file that is open soon after them
    // in each of three games.
    // (In 29 of 31 fresh positions such a push was sound for Stockfish, too. But the file was
    // open after it in only 22 of them, since the other side can go past or leave it. So
    // the text says "try" and "if", unless it happens in the long games as well.)
    struct Push { Move move; int file; double points; };  // for the side that plays it, the best one first
    std::vector<Push> pushes;

    bool stays(const Asset& a) const;
    bool fades(const Asset& a) const;
    const Asset* asset(Imbalance::Kind kind, Color good) const;
    const Happening* find(Happening::Kind kind, Square about = NO_SQUARE, bool mine = true) const;
    static constexpr int GAMES = 6;
};
// What happens in these games.
WholePlan read_games(const Board& start, std::vector<std::vector<Move>> games);

// The lead is only a matter of time: with one free move for the other side most of it is
// gone. (Not if that's because something is hanging: see plan_rows.)
bool is_head_start(const WholePlan& w);
// It stays even then.
bool is_lasting(const WholePlan& w);

// In words, to "you", the side to move: one row each. Empty if the games have nothing in
// common that makes a plan. `line` is the one that is told: only its moves are named.
struct PlanRow {
    std::string name, text;  // the first one, the goal, has no name
    Bitboard squares = 0;    // to show on the board
    std::vector<Move> moves;
};
// How more pawns win: one of them becomes a queen, or costs a piece. In 70 positions with
// more pawns and the same pieces Stockfish played on for 80 plies: a passed pawn that was
// there on the wing with more pawns ran (two squares, or to the seventh rank) in at least
// half of the games in 21 of 24, and if there was none, a new one came there in 29 of 35. (On the other wing: 2 of 2.)
// (Not "trade pieces": in the first 24 plies a pair goes in 67% of the games of the side
// that is ahead, and in 77% if it's equal. But a new passed pawn comes in 41% against 15%.)
struct CashIn {
    std::string text;  // empty if it's not about pawns
    Bitboard squares = 0;
    std::vector<Move> moves;  // of the line, up to the first step
};
// What it says, checked in 60 of them: the pawn that it names runs in 22 of 24, and where it
// only names the wing, a new passed pawn comes there in 26 of 28.
// `games` show which pawns last: one that is taken in all of them but one doesn't count.
// Only moves of the `line` are named.
CashIn cash_in(const Board& start, const std::vector<Move>& line, const std::vector<std::vector<Move>>& games);

// Where extra material comes from that isn't on the board yet: "**20. gxf7** and
// **21. Rxh5** win two pawns". `first`: so many moves of the line are over by then.
// `mate`: they only happen because mate is threatened. Empty if it's there already.
std::string origin_text(const Board& start, const std::vector<Move>& line, int first, bool mate);

struct PlanText {
    // KING       at their king, with the weak pawn in front of it first
    // TARGETS    at weak pawns
    // WIN_BACK   their extra material comes back
    // LET_GO     the own extra material can't be kept
    // OPEN_UP    a pawn push opens a file for your rooks
    // SIT_TIGHT  yours stays, theirs fades
    // ACT        theirs stays, yours fades
    // USE        yours fades, and there's nothing on the other side
    // CATCH_UP   theirs fades as soon as your pieces are out
    // HOLD       yours stays, and they have nothing for it
    // OUTLAST    theirs fades, and you have nothing special
    // BREAK_FREE you're short of space, and there is a pawn push
    enum Kind { NONE, KING, TARGETS, WIN_BACK, LET_GO, OPEN_UP, SIT_TIGHT, ACT, USE, CATCH_UP, BREAK_FREE, HOLD, OUTLAST } kind = NONE;
    // The goal (no name), "What it's built on", "How", "If Black defends", "Why now",
    // "Where it leads".
    std::vector<PlanRow> rows;
    // It says itself how it's done. If not, it's only the strategy: another plan, a pawn
    // push or an open file, is the means for it. Without any means it isn't worth telling:
    // "use your lead while it lasts" helps nobody.
    bool complete = false;
    // It's about something that lasts, so there is time for it. Then anything that has to be
    // done sooner is the plan, and this is the picture behind it: in 42 of 73 such positions
    // there is a target that is sure enough, and it's right in 93%.
    bool waits = false;
    // ... and it says what to do with that (see CashIn). If not, it's no use as a picture.
    bool cashes_in = false;
    // What you have doesn't last: a reason to hurry with any other plan. By itself ("use it
    // while it lasts") it says nothing.
    std::string hurry;
    // What it builds on, as it's called on the board: "Black's exposed king on g8".
    std::vector<std::string> uses;
};
// `key`: the pawn that was found to be what the position is about (key_target.h).
// `answers`: the best move with each good answer to it, and how it goes on (Vision).
// `as_good`: other moves that are about as good as the best one.
PlanText plan_text(const WholePlan& w, const std::vector<Move>& line, const KeyTarget* key = nullptr, const std::vector<std::vector<Move>>& answers = {}, const std::vector<Move>& as_good = {});

// Used like PlanBuilder: search position() with one line and nodes() nodes, and give the
// lines to answer(), until done(). When fresh() says so, the engine should forget what it
// knows first: or else it only plays the same game again.
class WholePlanner {
public:
    // `line` is the one that is told, `score` what it's worth (centipawns).
    WholePlanner(const Board& start, const std::vector<Move>& line, int score);

    bool done() const { return finished; }
    bool fresh() const { return !finished && (passing || (found && games.empty()) || games.back().size() == 1); }
    const Board& position() const { return now; }
    int line_count() const { return 1; }
    int nodes() const;
    void answer(const std::vector<PlanLine>& lines);
    double progress() const;
    const std::optional<WholePlan>& result() const { return found; }

    static constexpr int PLIES = 24;       // how far
    static constexpr int PLAY = 75000;     // nodes per move, on average ...
    static constexpr double PART[WholePlan::GAMES] = {1, 0.8, 1.3, 0.65, 1.6, 0.9};  // ... times this
    static constexpr int PASS = 1000000;   // nodes for the free move, and for each push that is tried
    static constexpr double AS_GOOD = 0.03;  // points (0 to 1) that such a push may cost
    static constexpr int TRIES = 4, SHORT_GAMES = 3, SHORT = 12;  // so many pushes; games after each, and how far

private:
    void next_game();
    void finish();
    void next_push();
    Board start, now;
    Move best;
    int first = 0, score = 0;
    bool passing = true, finished = false;
    int passed = 0;
    std::vector<Move> reply;
    std::vector<std::vector<Move>> games;
    std::vector<Move> tries;  // after the games: the pushes that are left to look at
    double tried = 0;         // points after the one that is looked at
    std::optional<WholePlan> found;
};
