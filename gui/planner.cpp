#include "planner.h"

#include "engine.h"

Planner::Planner(const QString& engineProgram, QObject* parent) : QObject(parent) {
    engine = new Engine(engineProgram, this, 32);  // the memory the plans were measured with
    connect(engine, &Engine::finished, this, &Planner::engine_done);
    connect(engine, &Engine::failed, this, [this](const QString& reason) {
        builder.reset();
        Q_EMIT failed(reason);
    });
}

std::string Planner::key_of(const Board& position, Color side) {
    std::string key = position.fen() + (side == WHITE ? " W" : " B");
    // The last move counts too: some tactics are there because of it.
    if (position.moves_made() > 0) key += position.last_move().to_uci();
    return key;
}

const GamePlan* Planner::find(const Board& position, Color side) const {
    const auto known = plans.find(key_of(position, side));
    return known == plans.end() ? nullptr : &known->second;
}

void Planner::make(const Board& position, Color side) {
    key = key_of(position, side);
    if (position.moves_made() > 0) {
        Board before = position;
        const Move last = position.last_move();
        before.undo_move();
        builder.emplace(position, side, before, last);
    } else {
        builder.emplace(position, side);
    }
    look();
}

void Planner::stop() {
    if (!builder) return;
    builder.reset();
    engine->stop();
}

void Planner::look() {
    if (builder->done()) {
        plans[key] = builder->plan();
        builder.reset();
        Q_EMIT ready();
        return;
    }
    Q_EMIT progress(builder->progress());
    engine->set_line_count(builder->line_count());
    engine->analyze(builder->position(), QString("nodes %1").arg(builder->nodes()));
}

void Planner::engine_done(const Analysis& analysis) {
    if (!builder) return;  // stopped meanwhile
    // The engine scores from White's view; the plan wants the side to move's.
    const bool white = builder->position().side_to_move() == WHITE;
    std::vector<PlanLine> lines;
    for (const AnalysisLine& l : analysis.lines) {
        const int s = white ? l.score : -l.score;
        lines.push_back({l.mate ? LineScore{0, s} : LineScore{s, 0}, l.moves});
    }
    builder->answer(lines);
    look();
}
