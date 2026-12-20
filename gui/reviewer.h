#pragma once

#include <QObject>

#include "board.h"

class Engine;
struct Analysis;

// ---------------------------------------------------------------------------
// Lets the engine look at every position of a game, for a short time each.
//
// It has an engine of its own, so the one that thinks about the position on
// the board just goes on, and you can walk through the game meanwhile.
//
// It starts at the end of the game and works its way back to the start. The
// engine remembers what it has searched, so when it gets to a position, it
// already knows well what happened after the move that was played. The other
// way around it would often find out one move too late that something was
// bad, and blame the wrong move.
// ---------------------------------------------------------------------------
class Reviewer : public QObject {
    Q_OBJECT

public:
    explicit Reviewer(const QString& engineProgram, QObject* parent = nullptr);

    // Goes through the game that led to this position. The board knows its moves.
    void start(const Board& end);
    void stop();
    bool running() const { return active; }

    void set_time(int milliseconds) { timePerPosition = milliseconds; }

Q_SIGNALS:
    // What the engine thinks of the position after this many moves.
    void position_done(int movesPlayed, const Analysis& analysis);
    // All positions are done.
    void finished();
    // The engine couldn't be started, or ended by itself. The review is over.
    void failed(const QString& reason);

private:
    void next_position();
    void look();  // at the position it has got to

    Engine* engine;
    Board board;  // the position it is at
    bool active = false;
    int timePerPosition = 500;
};
