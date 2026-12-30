#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "move.h"
#include "plan.h"

// ---------------------------------------------------------------------------
// Finding a move, and not only proving it. Told the best move, anybody can say
// something for it. In a game nobody tells, and that's the hard part. So this
// starts at the board, without any engine, with questions that a player can ask:
//
//   Can a pawn chase one of their active pieces? If not, what is in its way?
//   Which of my knights and bishops has the least room, and where would it have more?
//   Who is still asleep, and what keeps it in?
//
// Each quiet move gets the answers that speak for it (hints_of), and those are
// weighed. How much each counts was learned from Stockfish's best moves in
// quiet positions (tools/finder_check, `fit`): not whether it's true, but how much
// more often the best move has it than the other sensible moves of the same
// position. "Develops a piece" is true of many, so it counts little.
//
// That gives two or three candidates. Which of them it is, the board alone
// doesn't say: that takes a short calculation (Finder).
// ---------------------------------------------------------------------------
struct Hint {
    enum Kind {
        CHASES,       // a pawn attacks one of their active pieces
        FREES_SLEEPER,// ... that keeps a sleeping piece of ours in
        CLEARS_CHASE, // makes room for such a pawn
        CLEARS_CENTER,// makes room for a pawn to the center
        OPENS_WAY,    // a sleeping piece can get out now
        CLEARS_CASTLE,
        CASTLES,
        WAKES,        // a sleeping piece comes out
        CRAMPED,      // the knight or bishop with the least room gets more
        ROOM,         // another one gets more
        FROM_RIM,     // a knight comes in from the edge
        FLEES,        // it was attacked, and isn't any more
        COVERS,       // a square that an active piece of theirs could jump to
        ATTACKS,      // a piece or pawn attacks a piece of theirs
        WEAK_PAWN,    // a piece attacks a weak pawn
        AT_KING,      // a piece looks at the squares around their king
        OPEN_FILE, HALF_FILE,
        LEVER,        // a pawn challenges a pawn
        PASSED,       // a passed pawn goes on
        OUTPOST,
        GUARDS,       // protects something that nobody protected
        CENTER,       // a pawn takes its place in the center
        GIVES_CHECK,
        // These are only weighed, and not told:
        BACK, LESS_ROOM, OFFERS_MINOR, OFFERS_ROOK, OFFERS_QUEEN, KING, QUEEN, ROOK, KING_PAWN, EDGE_PAWN, COUNT
    } kind;
    std::string text;      // goes on after the move: "chases the knight on g4". Empty: not told
    Bitboard squares = 0;
};
const char* hint_name(Hint::Kind k);
double weight_of(Hint::Kind k);

struct Candidate {
    Move move;
    double score = 0;
    std::vector<Hint> hints;  // the ones that count most first, only those to tell
    std::vector<Hint::Kind> kinds;  // all of them
};
// Every quiet move that doesn't lose a piece at once, the most promising first.
std::vector<Candidate> candidates(const Board& b);

// A pawn move that would be good to have, if an own piece weren't in its way.
struct BlockedPush { Square pawn, to, blocker, target; };  // target: whom it would chase
std::vector<BlockedPush> blocked_pushes(const Board& b);

// The other side at one glance: who does something, and who doesn't yet?
//   "Of Black's pieces only the bishop on f5 and knight on g4 have come forward:
//    the knight on b8 and rook on a8 are still at home."
// Empty if there's nothing special about it.
std::string picture_text(const Board& b, Color you, Bitboard* squares = nullptr);

// The candidates next to the best move: is each about as good, or what goes wrong?
struct Rival {
    Candidate idea;
    double cost = 0;              // points (0 to 1) less than after the best move
    std::vector<Move> line;       // the best answer to it, and how it goes on
    LineScore score;              // after it, for the side that plays it
    enum Verdict { AS_GOOD, LESS, LOSES, WORSE } verdict = WORSE;  // LESS: a bit; LOSES: a pawn or more
    int lost = 0;                 // centipawns of material
    bool comesLater = false;      // it's one of the next own moves of the best line
};
struct Found {
    Move best;
    int rank = 0;                 // of the best move among the candidates: 0 is the first
    std::vector<Hint> hints;      // what points to the best move
    std::vector<Rival> rivals;    // the other candidates of the first three
};

// Used like PlanBuilder: search position() with one line and nodes() nodes, and
// give the lines to answer(), until done().
class Finder {
public:
    Finder(const Board& start, const std::vector<Move>& line);

    bool done() const { return finished; }
    const Board& position() const { return wanted; }
    int line_count() const { return 1; }
    int nodes() const { return NODES; }
    void answer(const std::vector<PlanLine>& lines);
    double progress() const { return finished ? 1 : double(at) / double(list.size() + 1); }
    const std::optional<Found>& result() const { return found; }

    static constexpr int LOOKED_AT = 3, NODES = 2000000;
    // Points: 0.03 is about a third of a pawn in an even game. In between, it's
    // only called a bit less good: there Stockfish often sees no difference.
    static constexpr double SAME = 0.03, CLEARLY = 0.07;

private:
    void ask();

    Board start, wanted;
    std::vector<Move> line;
    std::vector<Candidate> list;  // the rivals
    std::size_t at = 0;           // 0: the best move, i: rival i - 1
    double best = 0;
    int bestWon = 0;
    bool finished = false;
    std::optional<Found> found;
};
