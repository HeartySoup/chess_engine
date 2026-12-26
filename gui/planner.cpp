#include "planner.h"

#include "engine.h"

Planner::Planner(const QString& engineProgram, QObject* parent) : QObject(parent) {
    engine = new Engine(engineProgram, this, 32);  // the memory the plans were measured with
    connect(engine, &Engine::finished, this, &Planner::engine_done);
    connect(engine, &Engine::failed, this, [this](const QString& reason) {
        // Without the rest the plan is still good: no need to say anything.
        const bool making = builder.has_value();
        builder.reset();
        student.reset();
        commentator.reset();
        if (making) Q_EMIT failed(reason);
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

const Commentary* Planner::explanation(const Board& position, Color side) const {
    const auto known = explanations.find(key_of(position, side));
    return known == explanations.end() ? nullptr : &known->second;
}

const BoardStudy* Planner::study(const Board& position, Color side) const {
    const auto known = studies.find(key_of(position, side));
    return known == studies.end() ? nullptr : &known->second;
}

void Planner::make(const Board& position, Color side) {
    builder.reset();
    student.reset();
    commentator.reset();
    key = key_of(position, side);
    engine->forget();  // each plan anew: it's how they were measured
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
    if (!running()) return;
    builder.reset();
    student.reset();
    commentator.reset();
    engine->stop();
}

void Planner::go_on(const Board& position, Color side) {
    if (running()) return;
    key = key_of(position, side);
    const auto known = plans.find(key);
    if (known == plans.end() || known->second.over) return;
    if (!studies.count(key)) {
        engine->forget();
        student.emplace(known->second.start, BoardStudent::planned_moves(known->second));
        try_out();
        return;
    }
    if (explanations.count(key)) return;
    commentator.emplace(known->second.start, known->second.line);
    explain();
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

void Planner::try_out() {
    if (student->done()) {
        studies[key] = student->result();
        student.reset();
        Q_EMIT ready();
        return;
    }
    Q_EMIT explained(0.3 * student->progress());
    engine->set_line_count(student->line_count());
    engine->analyze(student->position(), QString("nodes %1").arg(student->nodes()));
}

void Planner::explain() {
    if (commentator->done()) {
        explanations[key] = commentator->result();
        commentator.reset();
        Q_EMIT ready();
        return;
    }
    Q_EMIT explained(0.3 + 0.7 * commentator->progress());
    engine->set_line_count(commentator->line_count());
    engine->analyze(commentator->position(), QString("nodes %1").arg(commentator->nodes()));
}

void Planner::engine_done(const Analysis& analysis) {
    if (!running()) return;  // stopped meanwhile
    // The engine scores from White's view; the plan wants the side to move's.
    const bool white = (builder ? builder->position() : student ? student->position() : commentator->position()).side_to_move() == WHITE;
    std::vector<PlanLine> lines;
    for (const AnalysisLine& l : analysis.lines) {
        const int s = white ? l.score : -l.score;
        lines.push_back({l.mate ? LineScore{0, s} : LineScore{s, 0}, l.moves});
    }
    if (builder) {
        builder->answer(lines);
        look();
    } else if (student) {
        student->answer(lines);
        try_out();
    } else {
        commentator->answer(lines);
        explain();
    }
}
