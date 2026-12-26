#pragma once

#include <QObject>

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "commentary.h"

class Engine;
struct Analysis;

// ---------------------------------------------------------------------------
// What the best move in a position is for, and what is wrong with the one that
// was played (commentary.h), for the review card. That takes about ten
// seconds, so only the move on the board is looked at, with an engine of its
// own; what is ready is kept.
// ---------------------------------------------------------------------------
class MoveExplainer : public QObject {
    Q_OBJECT

public:
    explicit MoveExplainer(const QString& engineProgram, QObject* parent = nullptr);

    // `line`: the best move at `before` and how the game would go on. If it's
    // not known yet, it is worked on from now on, instead of anything else.
    const Commentary* find(const Board& before, const std::vector<Move>& line, Move played);
    void stop();
    bool running() const { return building.has_value(); }
    bool gave_up() const { return failed; }

Q_SIGNALS:
    void found();

private:
    void look();
    void engine_done(const Analysis& analysis);

    Engine* engine;
    std::map<std::string, Commentary> results;  // by position, best move and the one played
    std::string busy;                      // the key of the one being worked on ...
    std::optional<Commentator> building;   // ... and how far it is
    bool failed = false;                   // the engine couldn't be started: give up quietly
};
