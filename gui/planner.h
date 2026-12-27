#pragma once

#include <QObject>

#include <map>
#include <optional>
#include <string>

#include "balance_story.h"
#include "board.h"
#include "board_study.h"
#include "plan.h"
#include "recap.h"

class Engine;
struct Analysis;

// ---------------------------------------------------------------------------
// Works out what the Plan tab tells, with two engines of its own, so the
// engine on the board can go on.
//
// The first one thinks with all cores, about one question after the other: it
// makes the recap (recap.h) in some seconds, and then finds out why the score
// is what it is (balance_story.h).
//
// The second one makes the longer plan meanwhile (plan.h): it plays the
// position out many times, and then tries out what stands on the board
// (board_study.h). That takes half a minute, and the recap doesn't wait for
// it. It has one thread and little memory, because it was measured like that.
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
    const GamePlan* find(const Board& position) const;         // ... the longer plan ...
    const BoardStudy* study(const Board& position) const;      // ... and what is on the board
    // Starts making whatever isn't there yet, instead of any other position it
    // was working on.
    void make(const Board& position);
    void stop();
    bool running() const { return recapper || weigher || builder || student; }

Q_SIGNALS:
    void progress(double done);  // 0 to 1, of the recap
    void planning(double done);  // the same, of the longer plan
    void ready();                // one of the four above is there
    void failed(const QString& reason);

private:
    static std::string key_of(const Board& position);
    void look_deep();   // the first engine's next question
    void look();        // the second one's
    void deep_done(const Analysis& analysis);
    void engine_done(const Analysis& analysis);

    int threads = 1;  // of the first engine
    Engine *deep, *engine;
    std::map<std::string, Recap> recaps;             // by key_of
    std::map<std::string, BalanceStory> balances;    // the same
    std::map<std::string, GamePlan> plans;           // the same
    std::map<std::string, BoardStudy> studies;       // the same
    std::string key;                        // of the position it works on ...
    std::optional<Recapper> recapper;       // ... and how far the first engine is:
    std::optional<BalanceStudent> weigher;  // this comes after the recap
    std::optional<PlanBuilder> builder;     // ... and the second one:
    std::optional<BoardStudent> student;    // this comes after the plan
};
