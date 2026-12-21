#include "explainer.h"

#include <algorithm>

#include "engine.h"

Explainer::Explainer(const QString& engineProgram, QObject* parent) : QObject(parent) {
    engine = new Engine(engineProgram, this, 32);  // starts its program when it's first used
    connect(engine, &Engine::finished, this, &Explainer::engine_done);
    connect(engine, &Engine::failed, this, [this](const QString&) {
        failed = true;
        waiting.clear();
        busy.reset();
        building.reset();
    });
}

std::string Explainer::key_of(const Board& start, const std::vector<Move>& before) {
    std::string key = start.fen();
    for (Move m : before) key += " " + m.to_uci();
    return key;
}

const Explainer::Result* Explainer::find(const Board& start, const std::vector<Move>& before, bool urgent) {
    const std::string key = key_of(start, before);
    if (const auto known = results.find(key); known != results.end()) return &known->second;
    if (failed || (busy && busy->key == key)) return nullptr;
    const auto queued = std::find_if(waiting.begin(), waiting.end(), [&](const Request& r) { return r.key == key; });
    if (queued != waiting.end()) {
        if (!urgent) return nullptr;
        waiting.erase(queued);
    }
    if (urgent) waiting.push_front({key, start, before});
    else waiting.push_back({key, start, before});
    if (!busy) start_next();
    return nullptr;
}

void Explainer::start_next() {
    busy.reset();
    building.reset();
    if (waiting.empty()) return;
    busy = std::move(waiting.front());
    waiting.pop_front();
    building.emplace(busy->start, busy->before);
    look();
}

void Explainer::look() {
    if (building->done()) {
        Result result;
        result.line = building->line();
        result.story = tell(busy->start, result.line, int(busy->before.size()));
            results[busy->key] = std::move(result);
        start_next();
        Q_EMIT found();
        return;
    }
    // The two best moves: is the best one the only one that wins?
    engine->set_line_count(2);
    engine->analyze(building->position(), QString("nodes %1").arg(NODES));
}

void Explainer::engine_done(const Analysis& analysis) {
    if (!busy || !building || analysis.lines.empty()) return;
    // The engine scores from White's view; the line wants the side to move's.
    const bool white = building->position().side_to_move() == WHITE;
    auto score = [&](const AnalysisLine& l) {
        const int s = white ? l.score : -l.score;
        return l.mate ? LineScore{0, s} : LineScore{s, 0};
    };
    std::optional<LineScore> second;
    if (analysis.lines.size() > 1) second = score(analysis.lines[1]);
    building->answer(analysis.lines[0].moves, score(analysis.lines[0]), second);
    look();
}
