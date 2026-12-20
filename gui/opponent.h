#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

#include <random>

#include "board.h"
#include "levels.h"
#include "move.h"

class Engine;
struct Analysis;

// ---------------------------------------------------------------------------
// The engine as somebody to play against: give it a position, and a moment
// later it says which move it plays. It begins with moves from the opening
// list, so that not every game is the same, and then uses an engine of its
// own, held back as its level says.
// ---------------------------------------------------------------------------
class Opponent : public QObject {
    Q_OBJECT

public:
    explicit Opponent(const QString& engineProgram, QObject* parent = nullptr);

    // Choose a move for the side to move, instead of any earlier question.
    void think(const Board& position, const Level& level);
    void stop();
    bool thinking() const { return active; }

    // It never answers faster than this. An instant reply is hard to follow.
    void set_pause(int milliseconds) { pause = milliseconds; }

Q_SIGNALS:
    void move_chosen(Move move);
    // The engine couldn't be started, or ended by itself.
    void failed(const QString& reason);

private:
    void choose_from(const Analysis& analysis);
    void answer(Move move);

    Engine* engine;
    std::mt19937 random;
    Level level = {};
    bool whiteToMove = true;
    bool active = false;

    int pause = 600;
    QElapsedTimer asked;  // how long ago it was asked
    QTimer waiting;       // it has chosen, and lets the pause go by
    Move chosen;
};
