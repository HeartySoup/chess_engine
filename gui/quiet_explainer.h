#pragma once

#include <QObject>

#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "board.h"
#include "quiet.h"

class Engine;
struct Analysis;

// ---------------------------------------------------------------------------
// Finds out why a quiet move was a mistake (quiet.h), for the review card:
// what Explainer can't tell, because nothing is won by force. It needs two
// plans, some tries without their ideas and a second opinion, which takes 10
// to 40 seconds. So
// it has an engine of its own, and works through its list while you look at
// the game; the move on the board goes first.
// ---------------------------------------------------------------------------
class QuietExplainer : public QObject {
    Q_OBJECT

public:
    explicit QuietExplainer(const QString& engineProgram, QObject* parent = nullptr);

    struct Result {
        std::string text;        // empty: no reason was sure enough
        bool missed = false;     // it's about the better move, or else about the answer
        std::vector<Move> line;  // from the position before the mistake, or after it
    };
    // Why `played` was a mistake that cost `lost` points, if it is known. If
    // not, it's asked for: at the front of the list if `urgent`.
    const Result* find(const Board& before, Move played, double lost, bool urgent);
    // Forget the requests that haven't started (another game is on the board).
    void forget_waiting() { waiting.clear(); }
    bool running() const { return building.has_value(); }
    bool gave_up() const { return failed; }

Q_SIGNALS:
    void found();  // find has something new

private:
    struct Request {
        std::string key;
        Board before;
        Move played;
        double lost;
    };
    void start_next();
    void look();
    void engine_done(const Analysis& analysis);

    Engine* engine;
    std::map<std::string, Result> results;  // by position and move
    std::deque<Request> waiting;
    std::string busy;                       // the key of the one being worked on ...
    std::optional<QuietMistake> building;   // ... and how far it is
    bool failed = false;                    // the engine couldn't be started: give up quietly
};
