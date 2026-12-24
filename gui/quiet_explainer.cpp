#include "quiet_explainer.h"

#include <algorithm>

#include "engine.h"

QuietExplainer::QuietExplainer(const QString& engineProgram, QObject* parent) : QObject(parent) {
    engine = new Engine(engineProgram, this, 32);  // the memory it was measured with; starts when it's first used
    connect(engine, &Engine::finished, this, &QuietExplainer::engine_done);
    connect(engine, &Engine::failed, this, [this](const QString&) {
        failed = true;
        waiting.clear();
        building.reset();
        Q_EMIT found();  // nobody needs to wait any more
    });
}

const QuietExplainer::Result* QuietExplainer::find(const Board& before, Move played, double lost, bool urgent) {
    const std::string key = before.fen() + " " + played.to_uci();
    if (const auto known = results.find(key); known != results.end()) return &known->second;
    if (failed || (building && busy == key)) return nullptr;
    const auto queued = std::find_if(waiting.begin(), waiting.end(), [&](const Request& r) { return r.key == key; });
    if (queued != waiting.end()) {
        if (!urgent) return nullptr;
        waiting.erase(queued);
    }
    if (urgent) waiting.push_front({key, before, played, lost});
    else waiting.push_back({key, before, played, lost});
    if (!building) start_next();
    // It may be known already, if there was nothing to look at.
    const auto now = results.find(key);
    return now == results.end() ? nullptr : &now->second;
}

void QuietExplainer::start_next() {
    building.reset();
    if (waiting.empty()) return;
    const Request next = std::move(waiting.front());
    waiting.pop_front();
    busy = next.key;
    building.emplace(next.before, next.played, next.lost);
    look();
}

void QuietExplainer::look() {
    if (building->done()) {
        Result result;
        if (const auto reason = building->reason()) {
            result.text = building->text();
            result.missed = reason->missed;
            result.line = reason->missed ? building->best_line() : building->answer_line();
        }
        results[busy] = std::move(result);
        start_next();
        Q_EMIT found();
        return;
    }
    engine->set_line_count(building->line_count());
    engine->analyze(building->position(), QString("nodes %1").arg(building->nodes()));
}

void QuietExplainer::engine_done(const Analysis& analysis) {
    if (!building) return;
    // The engine scores from White's view; the plans want the side to move's.
    const bool white = building->position().side_to_move() == WHITE;
    std::vector<PlanLine> lines;
    for (const AnalysisLine& l : analysis.lines) {
        const int s = white ? l.score : -l.score;
        lines.push_back({l.mate ? LineScore{0, s} : LineScore{s, 0}, l.moves});
    }
    building->answer(lines);
    look();
}
