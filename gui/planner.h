#pragma once

#include <QObject>

#include <map>
#include <optional>
#include <string>

#include "board.h"
#include "commentary.h"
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
// Then it goes on in the background, while the plan is shown already: it works
// out the explanation of the position (commentary.h), about ten seconds more,
// and what each of the plan's ideas is worth (purpose.h).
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
    // Starts making it, instead of any plan it was working on.
    void make(const Board& position, Color side);
    // Goes on with a plan that is ready: its explanation, and then what its
    // ideas are worth. Does nothing if that's done already, or while it's
    // working on something.
    void go_on(const Board& position, Color side);
    void stop();
    bool running() const { return builder.has_value() || commentator.has_value(); }
    bool explaining() const { return commentator.has_value(); }
    bool valuing() const { return worth.has_value(); }

Q_SIGNALS:
    void progress(double done);  // 0 to 1
    void explained(double done); // the same, for the explanation
    void ready();                // find has the plan that make was asked for, or explanation has what belongs to it
    void valued();               // the plan that find has knows the worth of one idea more
    void failed(const QString& reason);

private:
    static std::string key_of(const Board& position, Color side);
    void look();
    void explain();
    void engine_done(const Analysis& analysis);
    void next_worth();
    void look_for_worth();

    Engine* engine;
    std::map<std::string, GamePlan> plans;  // by key_of
    std::map<std::string, Commentary> explanations;  // the same
    std::string key;                        // of the plan being made ...
    std::optional<PlanBuilder> builder;     // ... and how far it is
    std::optional<Commentator> commentator; // then its explanation
    std::optional<IdeaWorth> worth;         // or else, of the ready plan `key`,
    int idea = -1;                          // the worth of this idea
};
