#include "reviewer.h"

#include <QThread>

#include <algorithm>
#include <utility>

#include "engine.h"
#include "game.h"

// Memory for each engine, in MB. They only think for a moment at a time.
static constexpr int HASH_MB = 32;

Reviewer::Reviewer(const QString& engineProgram, QObject* parent) : QObject(parent) {
    // Most processors tell the system they have two "threads" per core, but
    // the two share the core, and one engine already keeps it busy.
    const int engines = std::clamp(QThread::idealThreadCount() / 2, 1, MAX_ENGINES);
    for (int i = 0; i < engines; ++i) {
        auto* engine = new Engine(engineProgram, this, HASH_MB);  // starts its program when it's first used
        workers.push_back({ engine, std::nullopt });
        connect(engine, &Engine::finished, this, [this, i](const Analysis& analysis) {
            if (!active) return;
            const Job job = *std::exchange(workers[i].job, std::nullopt);
            ++count[job.closer].done;
            Q_EMIT position_done(job.position, analysis);
            // Whoever heard that may have stopped the review, or asked for a closer look.
            if (active) give_work();
        });
        connect(engine, &Engine::failed, this, [this](const QString& reason) {
            if (!active) return;
            stop();
            Q_EMIT failed(reason);
        });
    }
}

void Reviewer::start(const Board& newEnd) {
    stop();
    end = newEnd;
    const int positions = end.moves_made() + 1;
    knownTo.resize(positions);
    for (int i = positions - 1; i >= 0; --i) {  // from the end to the start
        if (i < positions - 1 || !final_result(end)) waiting.push_back({ i, false });
        knownTo[i] = (positions - 1 - i) * int(workers.size()) / positions;  // equal stretches
    }
    count[0] = { 0, int(waiting.size()) };
    count[1] = {};
    active = true;
    give_work();
}

void Reviewer::look_closer(const std::vector<int>& positions, int lines) {
    for (int position : positions) waiting.push_back({ position, true, lines });
    count[1].all += int(positions.size());
}

void Reviewer::stop() {
    active = false;
    waiting.clear();
    for (Worker& worker : workers) {
        worker.engine->stop();
        worker.job.reset();
    }
}

void Reviewer::give_work() {
    for (int i = 0; i < int(workers.size()) && !waiting.empty(); ++i) {
        if (workers[i].job) continue;
        // A position it knows something about, if there is one. But a closer
        // look only when no first look is left.
        const bool closer = waiting.front().closer;
        auto next = std::find_if(waiting.begin(), waiting.end(),
                                 [&](const Job& job) { return job.closer == closer && knownTo[job.position] == i; });
        if (next == waiting.end()) next = waiting.begin();
        const Job job = *next;
        waiting.erase(next);
        workers[i].job = job;
        knownTo[job.position] = i;

        Board board = end;
        while (board.moves_made() > job.position) board.undo_move();
        workers[i].engine->set_line_count(job.lines);
        workers[i].engine->analyze(board, QString("movetime %1").arg(!job.closer ? firstTime : job.lines > 1 ? twoLinesTime : closerTime));
    }
    if (std::none_of(workers.begin(), workers.end(), [](const Worker& worker) { return worker.job.has_value(); })) {
        active = false;
        Q_EMIT finished();
    }
}
