#include "planner.h"

#include <QThread>
#include <QTimer>

#include <algorithm>

#include "engine.h"

namespace {

// The engine scores from White's view; the questions want the side to move's.
std::vector<PlanLine> lines_of(const Analysis& analysis, const Board& position) {
    std::vector<PlanLine> lines;
    for (const AnalysisLine& l : analysis.lines) {
        const int s = position.side_to_move() == WHITE ? l.score : -l.score;
        lines.push_back({l.mate ? LineScore{0, s} : LineScore{s, 0}, l.moves});
    }
    return lines;
}

// With several threads the engine counts only the positions of the first one.
// Together they look at half as many again as were asked for: threads do some
// of each other's work twice, and this makes up for it.
template <class Question>
void ask(Engine* engine, const Question& q, int threads = 1) {
    const bool shared = threads > 1 && q.nodes() >= 100000;
    engine->set_line_count(q.line_count());
    engine->analyze(q.position(), QString("nodes %1").arg(shared ? q.nodes() / 2 * 3 / threads : q.nodes()));
}

template <class T>
const T* known(const std::map<std::string, T>& all, const std::string& key) {
    const auto at = all.find(key);
    return at == all.end() ? nullptr : &at->second;
}

}  // namespace

Planner::Planner(const QString& engineProgram, QObject* parent) : QObject(parent) {
    // One thread for each processor core. (Two "threads" share a core.)
    threads = std::clamp(QThread::idealThreadCount() / 2, 1, 8);
    deep = new Engine(engineProgram, this, 256, threads);
    engine = new Engine(engineProgram, this, 32);  // the memory the plans were measured with
    steady = new QTimer(this);
    steady->setSingleShot(true);
    connect(steady, &QTimer::timeout, this, &Planner::follow);
    connect(deep, &Engine::finished, this, &Planner::deep_done);
    connect(engine, &Engine::finished, this, &Planner::engine_done);
    connect(deep, &Engine::failed, this, [this](const QString& reason) {
        // Without the reasons the recap is still good: no need to say anything.
        const bool making = recapper.has_value();
        recapper.reset();
        weigher.reset();
        seer.reset();
        if (making) { stop(); Q_EMIT failed(reason); }
        else Q_EMIT ready();  // nothing more will come
    });
    connect(engine, &Engine::failed, this, [this] {
        builder.reset();
        student.reset();
        Q_EMIT ready();  // nothing more will come
    });
}

std::string Planner::key_of(const Board& position) {
    std::string key = position.fen();
    // The last move counts too: some tactics are there because of it.
    if (position.moves_made() > 0) key += position.last_move().to_uci();
    return key;
}

std::string Planner::told_key(const std::string& of) const {
    const auto move = told.find(of);
    return move == told.end() ? "" : of + "|" + move->second;
}
const Recap* Planner::recap(const Board& position) const { return known(recaps, told_key(key_of(position))); }
const BalanceStory* Planner::balance(const Board& position) const { return known(balances, told_key(key_of(position))); }
const Vision* Planner::vision(const Board& position) const { return known(visions, told_key(key_of(position))); }
const GamePlan* Planner::find(const Board& position) const { return known(plans, key_of(position)); }
const BoardStudy* Planner::study(const Board& position) const { return known(studies, key_of(position)); }

void Planner::make(const Board& position) {
    stop();
    key = key_of(position);
    const bool better = heardKey == key && !heard.empty();
    following = better ? heard[0].moves[0] : Move();
    // Made already for that move?
    if (better && recaps.count(key + "|" + following.to_uci())) told[key] = following.to_uci();
    const Recap* made = known(recaps, told_key(key));
    if (!made || (better && !made->over && made->line[0] != following)) {
        if (!made) deep->forget();
        recapper.emplace(position, better ? heard : std::vector<PlanLine>());
    } else go_on(*made);
    if (const GamePlan* plan = known(plans, key)) {
        if (!plan->over && !studies.count(key)) {
            engine->forget();
            student.emplace(plan->start, BoardStudent::planned_moves(*plan));
        }
    } else {
        engine->forget();  // each plan anew: it's how they were measured
        if (position.moves_made() > 0) {
            Board before = position;
            const Move last = position.last_move();
            before.undo_move();
            builder.emplace(position, position.side_to_move(), before, last);
        } else {
            builder.emplace(position, position.side_to_move());
        }
    }
    if (recapper || weigher || seer) look_deep();
    if (builder || student) look();
}

void Planner::go_on(const Recap& made) {
    if (made.over || made.line.empty()) return;
    if (!balances.count(told_key(key))) weigher.emplace(made.start, made.line, made.score);
    else if (!visions.count(told_key(key))) seer.emplace(made);
}

void Planner::hear(const Board& position, const Analysis& analysis) {
    if (analysis.nodes < ENOUGH || analysis.lines.empty()) return;
    std::vector<PlanLine> lines = lines_of(analysis, position);
    std::erase_if(lines, [](const PlanLine& l) { return l.moves.empty(); });
    if (lines.empty()) return;
    const std::string now = key_of(position);
    const bool news = heardKey != now || heard.empty() || heard[0].moves[0] != lines[0].moves[0];
    heardKey = now, heardAt = position, heard = std::move(lines);
    const auto shown = told.find(now);
    const bool other = shown != told.end() && shown->second != heard[0].moves[0].to_uci();
    if (news || (other && !steady->isActive())) steady->start(STEADY);
}

void Planner::follow() {
    // Only for a position that a plan was asked for.
    const bool making = recapper && key == heardKey;
    const Recap* made = heardAt ? recap(*heardAt) : nullptr;
    if (heard.empty() || (!making && !made) || (made && made->over)) return;
    const Move now = heard[0].moves[0];
    const std::vector<Move>& line = making ? recapper->result().line : made->line;
    if (!line.empty() && line[0] == now) return;
    deep->stop();
    recapper.reset();
    weigher.reset();
    seer.reset();
    key = heardKey;
    following = now;
    const std::string known_ = key + "|" + now.to_uci();
    if (const Recap* before = known(recaps, known_)) {
        told[key] = now.to_uci();
        go_on(*before);
    } else recapper.emplace(*heardAt, heard);
    Q_EMIT ready();
    if (recapper || weigher || seer) look_deep();
}

void Planner::stop() {
    steady->stop();
    if (recapper || weigher || seer) deep->stop();
    if (builder || student) engine->stop();
    recapper.reset();
    weigher.reset();
    seer.reset();
    builder.reset();
    student.reset();
}

void Planner::look_deep() {
    if (recapper && recapper->done()) {
        const Recap done = recapper->result();
        recapper.reset();
        told[key] = done.line.empty() ? "" : done.line[0].to_uci();
        go_on(recaps[told_key(key)] = done);
        Q_EMIT ready();
    }
    if (weigher && weigher->done()) {
        balances[told_key(key)] = weigher->result();
        weigher.reset();
        go_on(recaps[told_key(key)]);
        Q_EMIT ready();
    }
    if (seer && seer->done()) {
        visions[told_key(key)] = seer->result();
        seer.reset();
        Q_EMIT ready();
    }
    if (recapper) {
        Q_EMIT progress(recapper->progress());
        ask(deep, *recapper, threads);
    } else if (weigher) {
        ask(deep, *weigher, threads);
    } else if (seer) {
        // Its longer plan is the one that is told if something has to be done first.
        if (!recaps[told_key(key)].quiet) Q_EMIT planning(seer->progress());
        ask(deep, *seer, threads);
    }
}

void Planner::look() {
    if (builder && builder->done()) {
        const GamePlan& plan = plans[key] = builder->plan();
        builder.reset();
        if (!plan.over) {
            engine->forget();
            student.emplace(plan.start, BoardStudent::planned_moves(plan));
        }
        Q_EMIT ready();
    }
    if (student && student->done()) {
        studies[key] = student->result();
        student.reset();
        Q_EMIT ready();
    }
    if (builder) {
        if (const Recap* made = known(recaps, told_key(key)); !made || made->quiet) Q_EMIT planning(builder->progress());
        ask(engine, *builder);
    } else if (student) {
        ask(engine, *student);
    }
}

void Planner::deep_done(const Analysis& analysis) {
    if (recapper) recapper->answer(lines_of(analysis, recapper->position()));
    else if (weigher) weigher->answer(lines_of(analysis, weigher->position()));
    else if (seer) seer->answer(lines_of(analysis, seer->position()));
    else return;  // stopped meanwhile
    look_deep();
}

void Planner::engine_done(const Analysis& analysis) {
    if (builder) builder->answer(lines_of(analysis, builder->position()));
    else if (student) student->answer(lines_of(analysis, student->position()));
    else return;
    look();
}
