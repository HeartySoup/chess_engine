#pragma once

#include <QObject>

#include <optional>
#include <vector>

#include "board.h"

class Engine;
struct Analysis;

// ---------------------------------------------------------------------------
// Lets the engine look at the positions of a game, for a short time each.
//
// The positions don't depend on each other, so several engines share the
// work, one for each processor core (but at most MAX_ENGINES). The one that
// thinks about the position on the board is not among them, so you can walk
// through the game meanwhile.
//
// Each engine gets a stretch of the game, and goes through it from its end to
// its start. An engine remembers what it has searched, so when it gets to a
// position, it already knows well what happened after the move that was
// played. The other way around it would often find out one move too late that
// something was bad, and blame the wrong move. An engine that is done helps
// the others.
// ---------------------------------------------------------------------------
class Reviewer : public QObject {
    Q_OBJECT

public:
    explicit Reviewer(const QString& engineProgram, QObject* parent = nullptr);

    // Looks at every position of the game that led to this one, the last one
    // included (unless the game is over there: then there's nothing to say).
    // The board knows its moves.
    void start(const Board& end);
    // Looks at these positions again, for longer, after the first look at the
    // others is done. They are numbered by the moves played before them. This
    // is for while it's running, when position_done brings a surprise.
    // With two lines, the engine also finds the second-best move (that takes
    // it longer, so these get a little less time each).
    void look_closer(const std::vector<int>& positions, int lines = 1);
    void stop();
    bool running() const { return active; }
    // The first look at every position is done.
    bool looking_closer() const { return count[0].done == count[0].all; }

    // How far it is with the first look, and after that with the closer ones:
    // this many positions are done, out of this many.
    int done() const { return count[looking_closer()].done; }
    int of() const { return count[looking_closer()].all; }

    void set_times(int first, int second) { firstTime = first; closerTime = second; }  // milliseconds

Q_SIGNALS:
    // What the engine thinks of the position after this many moves.
    void position_done(int movesPlayed, const Analysis& analysis);
    // All positions are done, and nobody asked for a closer look.
    void finished();
    // An engine couldn't be started, or ended by itself. The review is over.
    void failed(const QString& reason);

private:
    struct Job {
        int position;
        bool closer;
        int lines = 1;
    };
    struct Worker {
        Engine* engine;
        std::optional<Job> job;  // what it's doing
    };

    // Gives every worker without a job something to do, as long as there is
    // anything left.
    void give_work();

    static constexpr int MAX_ENGINES = 8;
    std::vector<Worker> workers;

    Board end;
    std::vector<Job> waiting;  // what nobody has started on, the first looks first
    std::vector<int> knownTo;  // for each position, the worker that has its neighborhood in memory
    struct { int done = 0, all = 0; } count[2];  // of the first looks, and of the closer ones
    bool active = false;
    int firstTime = 100, closerTime = 500, twoLinesTime = 300;
};
