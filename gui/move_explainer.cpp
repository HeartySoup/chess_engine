#include "move_explainer.h"

#include "engine.h"

MoveExplainer::MoveExplainer(const QString& engineProgram, QObject* parent) : QObject(parent) {
    engine = new Engine(engineProgram, this, 32);  // the memory it was measured with; starts when it's first used
    connect(engine, &Engine::finished, this, &MoveExplainer::engine_done);
    connect(engine, &Engine::failed, this, [this](const QString&) {
        failed = true;
        building.reset();
        Q_EMIT found();  // nobody needs to wait any more
    });
}

const Commentary* MoveExplainer::find(const Board& before, const std::vector<Move>& line, Move played) {
    if (line.empty()) return nullptr;
    const std::string key = before.fen() + " " + line[0].to_uci() + " " + played.to_uci();
    if (const auto known = results.find(key); known != results.end()) return &known->second;
    if (failed || (building && busy == key)) return nullptr;
    if (building) engine->stop();
    busy = key;
    building.emplace(before, line, played);
    if (building->done()) {  // nothing to look at
        const auto now = results.emplace(key, building->result()).first;
        building.reset();
        return &now->second;
    }
    engine->forget();  // each one anew, so it comes out the same every time
    look();
    return nullptr;
}

void MoveExplainer::stop() {
    if (!building) return;
    building.reset();
    engine->stop();
}

void MoveExplainer::look() {
    if (building->done()) {
        results[busy] = building->result();
        building.reset();
        Q_EMIT found();
        return;
    }
    engine->set_line_count(building->line_count());
    engine->analyze(building->position(), QString("nodes %1").arg(building->nodes()));
}

void MoveExplainer::engine_done(const Analysis& analysis) {
    if (!building) return;  // stopped meanwhile
    // The engine scores from White's view; this wants the side to move's.
    const bool white = building->position().side_to_move() == WHITE;
    std::vector<PlanLine> lines;
    for (const AnalysisLine& l : analysis.lines) {
        const int s = white ? l.score : -l.score;
        lines.push_back({l.mate ? LineScore{0, s} : LineScore{s, 0}, l.moves});
    }
    building->answer(lines);
    look();
}
