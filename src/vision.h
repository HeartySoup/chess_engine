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
#include "whole_plan.h"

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
//   whole   What is the game about from here on (whole_plan.h)?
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
    std::optional<double> queens;  // what it is worth to White that the queens are on (swaps.h)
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
    std::optional<WholePlan> whole;  // what the game is about from here on (whole_plan.h)
    std::optional<Sleepers> theirsAsleep, oursAsleep;  // at the start: who isn't playing yet, and it matters
};

// The questions come in lanes that don't need each other's answers. So several engines
// can work at once, each on its own lane and with one thread: that gives the same answer
// every time, however busy the computer is. (Before, all cores shared each question. With
// other programs running, or the engine next to the board, the looks became much shorter
// than they should be, and rows were missing now and then.)
//
// Or without lanes, one question after the other: position(), nodes(), answer(...).
class VisionMaker {
public:
    enum Lane { REASONS, ANSWERS_, TRADES, TARGETS, CHOICE, SLEEPERS, STORY, WISHES, LANES };
    explicit VisionMaker(const Recap& recap);

    bool done(int lane) const { return at[lane] == DONE; }
    const Board& position(int lane) const;
    int line_count(int lane) const;
    int nodes(int lane) const;
    void answer(int lane, const std::vector<PlanLine>& lines);
    // The engine should forget everything before this question (WholePlanner::fresh).
    bool fresh(int lane) const { return lane < LANES && at[lane] == PLAY && player->fresh(); }

    bool done() const { return first_lane() == LANES; }
    const Board& position() const { return position(first_lane()); }
    int line_count() const { return line_count(first_lane()); }
    int nodes() const { return nodes(first_lane()); }
    bool fresh() const { return fresh(first_lane()); }
    void answer(const std::vector<PlanLine>& lines) { if (!done()) answer(first_lane(), lines); }

    double progress() const { return reached; }  // 0 to 1, roughly
    const Vision& result() const { return found; }

private:
    enum Stage { WAY, LINES, CLUES, ANSWER, THEN, SWAPS, KEYS, AIM, ROAD, FIND, TEAM, PLAY, MINE, THEIRS, LATER, DONE };
    static constexpr int OTHERS = 5, WIDE = 4000000;  // lines and nodes: the moves to compare with
    int first_lane() const;
    void make_later();
    void next(int lane);  // goes on to the next stage while the present one is over
    double part(int lane) const;  // of the lane that is done, 0 to 1
    void reach();

    Stage at[LANES];
    double reached = 0;
    Board start, next_one;  // next_one: after the best move, or two moves later (THEN)
    std::vector<Move> line;
    std::optional<WayFinder> ways;
    std::optional<ClueFinder> seeker;
    std::optional<SwapStudent> swapper;
    std::optional<KeyFinder> weigher;
    std::optional<TargetFinder> aimer;
    std::optional<FileFinder> opener;
    std::optional<Finder> finder;
    std::optional<Waker> waker;
    std::optional<WholePlanner> player;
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
