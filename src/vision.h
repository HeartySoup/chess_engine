#pragma once

#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "clues.h"
#include "dream.h"
#include "finder.h"
#include "key_pieces.h"
#include "key_target.h"
#include "key_file.h"
#include "swaps.h"
#include "teamwork.h"
#include "plan.h"
#include "recap.h"
#include "ways.h"

// ---------------------------------------------------------------------------
// What lies behind the next move. "Take back" or "stop the mate" is no plan:
// anybody sees that. The questions come after it:
//
//   way     Several moves do the job. Why this one (ways.h)?
//   finding Which moves does the board point to, and what decides between them
//           (finder.h)? Only if there is nothing to answer first.
//   clues   What on the board makes it the best move? Tested by changing the
//           board in one place (clues.h).
//   later   Once everything forced is over, what is the longer plan? The same
//           plan as for a quiet position (plan.h), only made for that later one.
//   mine    What would the side love to have: a piece on another square, a
//           trade? Bold wishes, of which only the tested ones are left (dream.h).
//   theirs  And what does the other side dream of?
//   answers What are the other side's good answers to the best move? A plan has to
//           work against all of them (teamwork.h).
//   asleep  Who isn't playing yet, on both sides, and does it matter? (teamwork.h)
//
// Used like PlanBuilder: search position() with line_count() lines and nodes()
// nodes, and give the lines to answer(), until done().
// ---------------------------------------------------------------------------
struct Vision {
    std::optional<Way> way;
    std::vector<KeyTarget> targets;  // the pawn that is the reason why somebody is better (key_target.h)
    std::vector<KeyPiece> keys;  // pieces and pawns that matter more, or less, than they usually do (key_pieces.h)
    std::optional<KeyFile> file;  // the open file that makes the difference (key_file.h)
    std::vector<SwapStudent::Tried> tried;  // every pair that could be traded (swaps.h)
    std::vector<Swap> swaps;  // the trades that change something, at the start (swaps.h)
    std::vector<Clue> clues;
    std::optional<Found> finding;
    // So many moves of the recap's line are forced; the rest is about the
    // position after them. -1: it never calms down in that line.
    int first = -1;
    bool busy = false;  // it isn't quite calm even then: good enough for a plan, but nobody dreams there
    Board calm;
    std::vector<Dream> mine, theirs;  // the sure ones, the best first
    std::optional<GamePlan> later;    // only if `first` isn't 0
    std::vector<std::vector<Move>> answers;  // the best move, and each good answer to it (teamwork.h)
    std::vector<std::vector<Move>> answersThen;  // the same after the best answer and the next move
    std::optional<Sleepers> theirsAsleep, oursAsleep;  // at the start: who isn't playing yet, and it matters
};

class VisionMaker {
public:
    explicit VisionMaker(const Recap& recap);

    bool done() const { return stage == DONE; }
    const Board& position() const;
    int line_count() const;
    int nodes() const;
    void answer(const std::vector<PlanLine>& lines);
    double progress() const { return reached; }  // 0 to 1, roughly
    const Vision& result() const { return found; }

private:
    enum Stage { WAY, SWAPS, KEYS, AIM, ROAD, FIND, LINES, CLUES, ANSWER, THEN, TEAM, MINE, THEIRS, LATER, DONE };
    static constexpr int OTHERS = 5, WIDE = 4000000;  // lines and nodes: the moves to compare with
    void make_later();
    void next();  // goes on to the next stage while the present one is over

    double now() const;

    Stage stage = WAY;
    double reached = 0;
    bool urgent = false;  // there is a threat to answer
    Board start, next_one;  // next_one: after the best move, or two moves later (THEN)
    std::vector<Move> line;
    std::optional<WayFinder> ways;
    std::optional<SwapStudent> swapper;
    std::optional<KeyFinder> weigher;
    std::optional<TargetFinder> aimer;
    std::optional<FileFinder> opener;
    std::optional<Finder> finder;
    std::optional<ClueFinder> seeker;
    std::optional<Waker> waker;
    std::optional<Dreamer> dreamer;
    std::optional<PlanBuilder> builder;
    Vision found;
};

// A wish in words. `you`: whose text it is; the dreamer may be the other side.
struct DreamWords {
    std::string name;  // "The trade you want"
    std::string goal;  // "Bring your knight from d2 to d5."
    std::string why;   // what speaks for it now
    std::string gain;  // what it does there, and what the engine makes of it
    Bitboard squares = 0;
    bool strong = false;  // one of the reasons weighs something by itself
};
DreamWords dream_words(const Board& calm, const Dream& d, Color you);
