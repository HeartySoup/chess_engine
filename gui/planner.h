#pragma once

#include <QObject>

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "balance_story.h"
#include "board.h"
#include "board_study.h"
#include "plan.h"
#include "recap.h"
#include "vision.h"

class Engine;
class QTimer;
struct Analysis;

// ---------------------------------------------------------------------------
// Works out what the Plan tab tells, with engines of its own, so the
// engine on the board can go on.
//
// The first one thinks with all cores, about one question after the other: it
// makes the recap (recap.h) in some seconds, and then finds out why the score
// is what it is (balance_story.h).
//
// After that it looks further ahead: why this way and no other, what both sides
// dream of, and the longer plan for after the forced moves (vision.h). Those are
// many small questions that don't need each other's answers. So some more engines
// work on them at once, with one thread each: then the same comes out every time,
// also when the computer is busy with something else.
//
// The second one makes the longer plan meanwhile (plan.h): it plays the
// position out many times, and then tries out what stands on the board
// (board_study.h). That takes half a minute, and the recap doesn't wait for
// it. It has one thread and little memory, because it was measured like that.
//
// The recap has to be about the move that the engine next to the board shows. That
// engine may be on for minutes, so sooner or later it knows better than any
// short look: hear() is told what it says. A new recap starts with its lines,
// and if it changes its mind (and stays with that for a moment), the recap is
// made again for the new move.
//
// What is ready is kept, so going back to a position shows it at once.
// ---------------------------------------------------------------------------
class Planner : public QObject {
    Q_OBJECT

public:
    explicit Planner(const QString& engineProgram, QObject* parent = nullptr);

    // Of this position, for the side to move, if it is ready: the recap ...
    const Recap* recap(const Board& position) const;
    const BalanceStory* balance(const Board& position) const;  // ... why the score is what it is ...
    const Vision* vision(const Board& position) const;         // ... what lies further ahead ...
    const GamePlan* find(const Board& position) const;         // ... the longer plan ...
    const BoardStudy* study(const Board& position) const;      // ... and what is on the board
    // Starts making whatever isn't there yet, instead of any other position it
    // was working on.
    void make(const Board& position);
    void stop();
    // What the engine on the board says about this position, as often as it does.
    void hear(const Board& position, const Analysis& analysis);
    // The best move of the recap that is being made again: the old one is still
    // there meanwhile. Else a null move.
    Move better() const { return recapper && told.count(key) ? following : Move(); }
    bool works_on(const Board& position) const { return running() && key == key_of(position); }
    bool running() const { return recapper || weigher || seer || builder || student; }

Q_SIGNALS:
    void progress(double done);  // 0 to 1, of the recap
    void planning(double done);  // the same, of the longer plan
    void ready();                // one of the five above is there
    void failed(const QString& reason);

private:
    static std::string key_of(const Board& position);
    std::string told_key(const std::string& key) const;  // of the recap that is shown for it
    void follow();      // the engine on the board likes another move now
    void go_on(const Recap& made);  // with what is still missing after this recap
    void look_deep();   // the first engine's next question
    void look();        // the second one's
    void look_ahead(std::size_t helper);  // the next question of one of the others
    void deep_done(const Analysis& analysis);
    void helper_done(std::size_t helper, const Analysis& analysis);
    void engine_done(const Analysis& analysis);

    int threads = 1;  // of the first engine
    Engine *deep, *engine;
    struct Helper { Engine* engine; int lane = -1; };
    std::vector<Helper> helpers;  // for the lanes of VisionMaker, as many as there are cores
    std::map<std::string, Recap> recaps;             // by key_of and the best move ...
    std::map<std::string, BalanceStory> balances;    // ... the same ...
    std::map<std::string, Vision> visions;           // ... the same ...
    std::map<std::string, std::string> told;         // ... and which move that is, by key_of
    std::map<std::string, GamePlan> plans;           // by key_of
    std::map<std::string, BoardStudy> studies;       // the same
    static constexpr std::uint64_t ENOUGH = 40000000;  // positions: from then on it knows better than the recap's own look
    static constexpr int STEADY = 2000;                // milliseconds that it has to stay with a move
    // Between moves that are about equally good it goes to and fro, and each time all of
    // the work would start again (5 of 12 quiet positions, up to 147 seconds instead of 30).
    // So each further change has to last three times as long as the one before. But not if
    // the new move is clearly better: that has to be told soon.
    static constexpr int ABOUT_EQUAL = 30;             // centipawns
    static constexpr int MOST_PATIENT = 3;             // times three
    int patience() const;                   // milliseconds, for the next change
    int changes = 0;                        // so often it was made again for this position
    std::string heardKey;                   // of the position the engine on the board talks about,
    std::optional<Board> heardAt;           // that position,
    std::vector<PlanLine> heard;            // and its lines, for the side to move
    QTimer* steady;
    Move following;                         // the move that the recap is being made for, if it's one of those

    std::string key;                        // of the position it works on ...
    std::optional<Recapper> recapper;       // ... and how far the first engine is:
    std::optional<BalanceStudent> weigher;  // this comes after the recap
    std::optional<VisionMaker> seer;        // and this after that
    std::optional<PlanBuilder> builder;     // ... and the second one:
    std::optional<BoardStudent> student;    // this comes after the plan
    // Half of `seer`'s work, from before the engine on the board changed its mind: it often
    // comes back to the same move. By key_of and the move, like the results.
    std::map<std::string, VisionMaker> parked;
};
