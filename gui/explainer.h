#pragma once

#include <QObject>

#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "explain.h"

class Engine;
struct Analysis;

// ---------------------------------------------------------------------------
// Finds the winning lines that the review card explains: after a mistake,
// what the opponent can do; before a move, what the best move does. See
// explain.h for how a line is built, and why it's built that way.
//
// It has an engine of its own, so neither the engine on the board nor a
// review has to wait. A line takes a few looks, one per move of the winning
// side, each about as long as the line was measured with (NODES), so a
// fraction of a second each. It works on one request at a time: the urgent
// ones (the move on the board) first.
// ---------------------------------------------------------------------------
class Explainer : public QObject {
    Q_OBJECT

public:
    explicit Explainer(const QString& engineProgram, QObject* parent = nullptr);

    struct Result {
        std::vector<Move> line;  // the moves before the winning side's first, then the winning line
        LineStory story;         // what it does, in words
    };
    // The winning line after `before` (played from `start`), if it is known.
    // If not, it's asked for: at the front of the queue if `urgent`.
    const Result* find(const Board& start, const std::vector<Move>& before, bool urgent);
    // Forget the requests that haven't started (another game is on the board).
    void forget_waiting() { waiting.clear(); }

    // How long the engine looks at each position, in positions visited.
    static constexpr int NODES = 200000;

Q_SIGNALS:
    // A line has been worked out: find has something new.
    void found();

private:
    struct Request {
        std::string key;
        Board start;
        std::vector<Move> before;
    };
    static std::string key_of(const Board& start, const std::vector<Move>& before);
    void start_next();
    void look();  // asks the engine about the position the line has got to
    void engine_done(const Analysis& analysis);

    Engine* engine;
    std::map<std::string, Result> results;  // by key_of: a map, so what find returns stays put
    std::deque<Request> waiting;
    std::optional<Request> busy;            // being worked on ...
    std::optional<WinningLine> building;    // ... and how far it has got
    bool failed = false;                    // the engine couldn't be started: give up quietly
};
