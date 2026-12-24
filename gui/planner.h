#pragma once

#include <QObject>

#include <map>
#include <optional>
#include <string>

#include "board.h"
#include "plan.h"
#include "purpose.h"

class Engine;
struct Analysis;

// ---------------------------------------------------------------------------
// Makes game plans (plan.h) with an engine of its own, so the engine on the
// board can go on. A plan takes some seconds: the engine plays the position
// out a few times. Plans that are ready are kept, so going back to a
// position shows its plan at once.
//
// Then it finds out what each of the plan's ideas is worth (purpose.h). That
// takes some seconds more for each, so the plan is shown before.
// ---------------------------------------------------------------------------
class Planner : public QObject {
    Q_OBJECT

public:
    explicit Planner(const QString& engineProgram, QObject* parent = nullptr);

    // The plan for this side in this position, if it is ready.
    const GamePlan* find(const Board& position, Color side) const;
    // Starts making it, instead of any plan it was working on.
    void make(const Board& position, Color side);
    // Goes on finding out what the ideas of a plan that is ready are worth.
    // Does nothing if that's done already, or while it's working on something.
    void value(const Board& position, Color side);
    void stop();
    bool running() const { return builder.has_value(); }
    bool valuing() const { return worth.has_value(); }

Q_SIGNALS:
    void progress(double done);  // 0 to 1
    void ready();                // find has the plan that make was asked for
    void valued();               // the plan that find has knows the worth of one idea more
    void failed(const QString& reason);

private:
    static std::string key_of(const Board& position, Color side);
    void look();
    void engine_done(const Analysis& analysis);
    void next_worth();
    void look_for_worth();

    Engine* engine;
    std::map<std::string, GamePlan> plans;  // by key_of
    std::string key;                        // of the plan being made ...
    std::optional<PlanBuilder> builder;     // ... and how far it is
    std::optional<IdeaWorth> worth;         // or else, of the ready plan `key`,
    int idea = -1;                          // the worth of this idea
};
