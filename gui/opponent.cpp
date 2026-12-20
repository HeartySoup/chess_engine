#include "opponent.h"

#include <algorithm>
#include <cstdlib>
#include <vector>

#include "engine.h"
#include "openings.h"

Opponent::Opponent(const QString& engineProgram, QObject* parent) : QObject(parent), random(std::random_device{}()) {
    engine = new Engine(engineProgram, this);
    connect(engine, &Engine::finished, this, &Opponent::choose_from);
    connect(engine, &Engine::failed, this, [this](const QString& reason) {
        if (!active) return;
        stop();
        Q_EMIT failed(reason);
    });
    waiting.setSingleShot(true);
    connect(&waiting, &QTimer::timeout, this, [this] {
        active = false;
        Q_EMIT move_chosen(chosen);
    });
}

void Opponent::think(const Board& position, const Level& newLevel) {
    stop();
    level = newLevel;
    whiteToMove = position.side_to_move() == WHITE;
    active = true;
    asked.start();

    if (position.moves_made() < level.bookMoves) {
        if (const Move move = opening_move(position, random); !move.is_null()) {
            answer(move);
            return;
        }
    }
    engine->set_line_count(level.lines);
    engine->analyze(position, level.depth > 0 ? QString("depth %1").arg(level.depth) : QString("movetime %1").arg(level.milliseconds));
}

void Opponent::stop() {
    active = false;
    waiting.stop();
    engine->stop();
}

void Opponent::choose_from(const Analysis& analysis) {
    if (!active) return;
    if (analysis.lines.empty()) {  // it should always find something
        stop();
        Q_EMIT failed("The engine didn't find a move");
        return;
    }
    std::vector<int> scores;
    for (const AnalysisLine& line : analysis.lines) {
        // The player's view, not White's. A checkmate is worth more than
        // anything else, and a quick one more than a slow one.
        int score = line.score;
        if (line.mate) score = line.score > 0 ? 30000 - line.score : -30000 - line.score;
        scores.push_back(whiteToMove ? score : -score);
    }
    answer(analysis.lines[choose(scores, level.mistake, random)].moves[0]);
}

void Opponent::answer(Move move) {
    chosen = move;
    waiting.start(std::max(0, pause - int(asked.elapsed())));
}
