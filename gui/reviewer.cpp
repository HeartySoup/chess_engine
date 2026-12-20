#include "reviewer.h"

#include "engine.h"
#include "game.h"

Reviewer::Reviewer(const QString& engineProgram, QObject* parent) : QObject(parent) {
    engine = new Engine(engineProgram, this);
    connect(engine, &Engine::finished, this, [this](const Analysis& analysis) {
        if (!active) return;
        Q_EMIT position_done(board.moves_made(), analysis);
        // Whoever heard that may have stopped the review.
        if (active) next_position();
    });
    connect(engine, &Engine::failed, this, [this](const QString& reason) {
        if (!active) return;
        active = false;
        Q_EMIT failed(reason);
    });
}

void Reviewer::start(const Board& end) {
    board = end;
    active = true;
    // If the game is over there, the engine has nothing to say about it.
    if (final_result(board)) next_position();
    else look();
}

void Reviewer::stop() {
    active = false;
    engine->stop();
}

void Reviewer::next_position() {
    if (board.moves_made() == 0) {
        active = false;
        Q_EMIT finished();
        return;
    }
    board.undo_move();
    look();
}

void Reviewer::look() { engine->analyze(board, QString("movetime %1").arg(timePerPosition)); }
