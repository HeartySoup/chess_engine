#include "studier.h"

#include <QThread>

#include <algorithm>
#include <utility>

#include "engine.h"

Studier::Studier(const QString& engineProgram, QObject* parent) : QObject(parent) {
    // One for each processor core but one. (Two "threads" share a core.)
    const int engines = std::clamp(QThread::idealThreadCount() / 2 - 1, 1, MAX_ENGINES);
    for (int i = 0; i < engines; ++i) {
        auto* engine = new Engine(engineProgram, this, 32);  // the memory it was measured with; starts when it's first used
        engine->set_low_priority();
        workers.push_back({engine, std::nullopt});
        connect(engine, &Engine::finished, this, [this, i](const Analysis& analysis) {
            Worker& w = workers[i];
            if (!active || !w.study) return;
            // The engine scores from White's view; the study wants the side to move's.
            const bool white = w.study->position().side_to_move() == WHITE;
            std::vector<PlanLine> lines;
            for (const AnalysisLine& l : analysis.lines) {
                const int s = white ? l.score : -l.score;
                lines.push_back({l.mate ? LineScore{0, s} : LineScore{s, 0}, l.moves});
            }
            w.study->answer(lines);
            look(i);
        });
        connect(engine, &Engine::failed, this, [this](const QString& reason) {
            if (!active) return;
            stop();
            Q_EMIT failed(reason);
        });
    }
}

void Studier::start(std::vector<std::pair<Game, bool>> games) {
    stop();
    waiting.assign(std::make_move_iterator(games.begin()), std::make_move_iterator(games.end()));
    finishedGames = 0;
    allGames = int(waiting.size());
    active = true;
    since.start();
    for (int i = 0; i < int(workers.size()) && active; ++i) next_game(i);
}

void Studier::stop() {
    active = false;
    waiting.clear();
    for (Worker& w : workers) {
        w.engine->stop();
        w.study.reset();
    }
}

int Studier::minutes_left() const {
    double games = finishedGames;  // ... and parts of games
    for (const Worker& w : workers) if (w.study) games += w.study->progress();
    if (!active || games < 1) return 0;
    return int(double(since.elapsed()) / games * (allGames - games) / 60000) + 1;
}

void Studier::next_game(int worker) {
    Worker& w = workers[worker];
    w.study.reset();
    if (waiting.empty()) {
        if (std::any_of(workers.begin(), workers.end(), [](const Worker& other) { return other.study.has_value(); })) return;
        active = false;
        Q_EMIT finished();
        return;
    }
    const auto [game, white] = std::move(waiting.front());
    waiting.pop_front();
    w.study.emplace(game, white);
    look(worker);
}

void Studier::look(int worker) {
    Worker& w = workers[worker];
    if (w.study->done()) {
        const StudiedGame game = w.study->result();
        w.study.reset();
        ++finishedGames;
        Q_EMIT game_done(game);
        if (active) next_game(worker);  // whoever heard that may have stopped it
        return;
    }
    if (w.study->fresh()) w.engine->forget();
    w.engine->set_line_count(w.study->line_count());
    w.engine->analyze(w.study->position(), QString("nodes %1").arg(w.study->nodes() / part));
}
