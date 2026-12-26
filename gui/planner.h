#pragma once

#include <QObject>

#include <map>
#include <optional>
#include <string>

#include "board.h"
#include "board_study.h"
#include "commentary.h"
#include "plan.h"

class Engine;
struct Analysis;

// ---------------------------------------------------------------------------
// Makes game plans (plan.h) with an engine of its own, so the engine on the
// board can go on. A plan takes some seconds: the engine plays the position
// out a few times. Plans that are ready are kept, so going back to a
// position shows its plan at once.
//
// Then it goes on in the background, while the plan is shown already: it tries
// out what stands on the board (board_study.h), a few seconds, and works out
// why the best move is the best (commentary.h), about ten seconds more.
// ---------------------------------------------------------------------------
class Planner : public QObject {
    Q_OBJECT

public:
    explicit Planner(const QString& engineProgram, QObject* parent = nullptr);

    // The plan for this side in this position, if it is ready.
    const GamePlan* find(const Board& position, Color side) const;
    // The explanation that belongs to it, of the position where the plan
    // starts, if that is ready too.
    const Commentary* explanation(const Board& position, Color side) const;
    // ... and what is on the board there.
    const BoardStudy* study(const Board& position, Color side) const;
    // Starts making it, instead of any plan it was working on.
    void make(const Board& position, Color side);
    // Goes on with a plan that is ready: its labels and its explanation. Does nothing if
    // that's done already, or while it's working on something.
    void go_on(const Board& position, Color side);
    void stop();
    bool running() const { return builder || student || commentator; }

Q_SIGNALS:
    void progress(double done);  // 0 to 1
    void explained(double done); // the same, for the explanation
    void ready();                // find has the plan that make was asked for, or explanation has what belongs to it
    void failed(const QString& reason);

private:
    static std::string key_of(const Board& position, Color side);
    void look();
    void try_out();
    void explain();
    void engine_done(const Analysis& analysis);

    Engine* engine;
    std::map<std::string, GamePlan> plans;  // by key_of
    std::map<std::string, Commentary> explanations;  // the same
    std::map<std::string, BoardStudy> studies;       // the same
    std::string key;                        // of the plan being made ...
    std::optional<PlanBuilder> builder;     // ... and how far it is
    std::optional<BoardStudent> student;    // then what's on the board
    std::optional<Commentator> commentator; // then its explanation
};
