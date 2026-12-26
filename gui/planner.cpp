#include "planner.h"

#include "engine.h"

Planner::Planner(const QString& engineProgram, QObject* parent) : QObject(parent) {
    engine = new Engine(engineProgram, this, 32);  // the memory the plans were measured with
    connect(engine, &Engine::finished, this, &Planner::engine_done);
    connect(engine, &Engine::failed, this, [this](const QString& reason) {
        // Without the rest the plan is still good: no need to say anything.
        const bool making = builder.has_value();
        builder.reset();
        weigher.reset();
        student.reset();
        commentator.reset();
        if (making) Q_EMIT failed(reason);
    });
}

std::string Planner::key_of(const Board& position) {
    std::string key = position.fen();
    // The last move counts too: some tactics are there because of it.
    if (position.moves_made() > 0) key += position.last_move().to_uci();
    return key;
}

const GamePlan* Planner::find(const Board& position) const {
    const auto known = plans.find(key_of(position));
    return known == plans.end() ? nullptr : &known->second;
}

const Commentary* Planner::explanation(const Board& position) const {
    const auto known = explanations.find(key_of(position));
    return known == explanations.end() ? nullptr : &known->second;
}

const BoardStudy* Planner::study(const Board& position) const {
    const auto known = studies.find(key_of(position));
    return known == studies.end() ? nullptr : &known->second;
}

const BalanceStory* Planner::balance(const Board& position) const {
    const auto known = balances.find(key_of(position));
    return known == balances.end() ? nullptr : &known->second;
}

void Planner::make(const Board& position) {
    const Color side = position.side_to_move();
    builder.reset();
    weigher.reset();
    student.reset();
    commentator.reset();
    key = key_of(position);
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
    weigher.reset();
    student.reset();
    commentator.reset();
    engine->stop();
}

void Planner::go_on(const Board& position) {
    if (running()) return;
    key = key_of(position);
    const auto known = plans.find(key);
    if (known == plans.end() || known->second.over) return;
    if (!balances.count(key)) {
        engine->forget();
        weigher.emplace(known->second.start, known->second.line, known->second.score);
        weigh();
        return;
    }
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

void Planner::weigh() {
    if (weigher->done()) {
        balances[key] = weigher->result();
        weigher.reset();
        Q_EMIT ready();
        return;
    }
    Q_EMIT explained(0.1 * weigher->progress());
    engine->set_line_count(weigher->line_count());
    engine->analyze(weigher->position(), QString("nodes %1").arg(weigher->nodes()));
}

void Planner::try_out() {
    if (student->done()) {
        studies[key] = student->result();
        student.reset();
        Q_EMIT ready();
        return;
    }
    Q_EMIT explained(0.1 + 0.25 * student->progress());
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
    Q_EMIT explained(0.35 + 0.65 * commentator->progress());
    engine->set_line_count(commentator->line_count());
    engine->analyze(commentator->position(), QString("nodes %1").arg(commentator->nodes()));
}

void Planner::engine_done(const Analysis& analysis) {
    if (!running()) return;  // stopped meanwhile
    // The engine scores from White's view; the plan wants the side to move's.
    const bool white = (builder ? builder->position() : weigher ? weigher->position() : student ? student->position() : commentator->position()).side_to_move() == WHITE;
    std::vector<PlanLine> lines;
    for (const AnalysisLine& l : analysis.lines) {
        const int s = white ? l.score : -l.score;
        lines.push_back({l.mate ? LineScore{0, s} : LineScore{s, 0}, l.moves});
    }
    if (builder) {
        builder->answer(lines);
        look();
    } else if (weigher) {
        weigher->answer(lines);
        weigh();
    } else if (student) {
        student->answer(lines);
        try_out();
    } else {
        commentator->answer(lines);
        explain();
    }
}
