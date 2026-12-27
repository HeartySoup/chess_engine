#include "engine.h"

#include <QStringList>

#include <algorithm>

#include "notation.h"

#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>  // for BELOW_NORMAL_PRIORITY_CLASS
#endif

Engine::Engine(const QString& programPath, QObject* parent, int hashMb, int threadCount)
    : QObject(parent), path(programPath), hash(hashMb), threads(threadCount), process(this) {
    process.setStandardErrorFile(QProcess::nullDevice());  // we only read its normal output

    connect(&process, &QProcess::started, this, [this] { send("uci"); });
    connect(&process, &QProcess::readyReadStandardOutput, this, &Engine::read_output);
    connect(&process, &QProcess::finished, this, [this] { program_ended("The engine stopped unexpectedly"); });
    connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        // Every other error also ends the program, and then `finished` tells us.
        if (error == QProcess::FailedToStart) program_ended("The engine couldn't be started: " + path);
    });
}

Engine::~Engine() {
    process.disconnect(this);  // from here on it's supposed to end
    if (process.state() == QProcess::NotRunning) return;
    send("quit");
    if (!process.waitForFinished(2000)) {  // the one place that waits: the window is already gone
        process.kill();
        process.waitForFinished(2000);
    }
}

void Engine::set_low_priority() {
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* how) { how->flags |= BELOW_NORMAL_PRIORITY_CLASS; });
#endif
}

// ---------------------------------------------------------------------------
// Asking
//
// UCI allows one search at a time, and a new position only after the old
// search has answered "bestmove". So a new position goes into `next`, and the
// search starts when the engine is free: now, or when its bestmove arrives.
// If several positions come in the meantime (someone holding down Undo), only
// the last one is ever searched.
// ---------------------------------------------------------------------------

void Engine::analyze(const Board& position, const QString& limit) {
    stop();
    next = position;
    nextLimit = limit;
    if (process.state() == QProcess::NotRunning) process.start(path, QStringList());
    else if (ready && !searching) start_search();
}

void Engine::stop() {
    next.reset();
    if (!searching || stopping) return;
    stopping = true;
    send("stop");
}

void Engine::start_search() {
    current = *next;
    next.reset();
    analysis = {};  // what we knew was about another position
    unread.clear();
    changed = false;

    // Send the moves of the game too, not just the position: the engine needs
    // them to see a repetition coming. Stepping back through a copy of the
    // board gives the moves, and leaves it at the position before the first.
    Board start = current;
    QString moves;
    while (start.moves_made() > 0) {
        moves.prepend(' ' + QString::fromStdString(start.last_move().to_uci()));
        start.undo_move();
    }
    if (forgetFirst) send("ucinewgame");
    forgetFirst = false;
    send(QString("setoption name MultiPV value %1").arg(lineCount));
    send("position fen " + QString::fromStdString(start.fen()) + (moves.isEmpty() ? "" : " moves" + moves));
    send("go " + nextLimit);
    searching = true;
}

void Engine::send(const QString& command) { process.write(command.toUtf8() + '\n'); }

// ---------------------------------------------------------------------------
// Listening
// ---------------------------------------------------------------------------

void Engine::read_output() {
    // The text arrives in pieces of any size. Only take whole lines; the rest
    // of a half-finished one comes with the next call.
    while (process.canReadLine()) handle_line(QString::fromUtf8(process.readLine()).trimmed());

    // The lines of one depth arrive together, so report them together, once.
    if (changed && searching && !stopping) {
        changed = false;
        read_moves();
        if (!analysis.lines.empty()) Q_EMIT analysis_ready(analysis);
    }
}

void Engine::read_moves() {
    for (std::size_t rank = 0; rank < unread.size() && rank < analysis.lines.size(); ++rank) {
        if (unread[rank].isEmpty()) continue;
        std::vector<Move>& moves = analysis.lines[rank].moves;
        moves.clear();
        Board board = current;
        for (const QString& word : unread[rank]) {
            const Move move = parse_uci(board, word.toStdString());
            if (move.is_null()) break;  // not legal here: don't trust the rest
            moves.push_back(move);
            board.make_move(move);
        }
        unread[rank].clear();
    }
    // A line whose first move isn't legal can't be shown. (Our engine never
    // writes one.)
    std::erase_if(analysis.lines, [](const AnalysisLine& line) { return line.moves.empty(); });
    unread.resize(analysis.lines.size());
}

void Engine::handle_line(const QString& text) {
    const QStringList words = text.split(' ', Qt::SkipEmptyParts);
    if (words.isEmpty()) return;

    if (words[0] == "uciok") {
        send(QString("setoption name Hash value %1").arg(hash));
        if (threads > 1) send(QString("setoption name Threads value %1").arg(threads));
        send("isready");
    } else if (words[0] == "readyok") {
        ready = true;
        if (next && !searching) start_search();
    } else if (words[0] == "bestmove") {
        const bool byItself = searching && !stopping;  // it reached its limit
        searching = stopping = false;
        if (next) start_search();
        else if (byItself) {
            read_moves();
            Q_EMIT finished(analysis);
        }
    } else if (words[0] == "info" && searching && !stopping) {
        // (After "stop" a few more of these can come, about the old position.)
        // The line is pairs of a name and a value, in any order, except that
        // everything after "pv" is moves.
        AnalysisLine line;
        int rank = 1;  // engines may leave "multipv" out if there is only one line
        std::uint64_t speed = analysis.nodesPerSecond, seen = analysis.nodes;
        bool scored = false;
        QStringList moves;
        for (int i = 1; i < words.size(); ++i) {
            const auto number = [&](int at) { return words.value(at).toLongLong(); };  // 0 if it's missing
            if (words[i] == "string") return;  // a message for people
            if (words[i] == "lowerbound" || words[i] == "upperbound") return;  // not the real score yet
            if (words[i] == "depth") line.depth = int(number(++i));
            else if (words[i] == "multipv") rank = int(number(++i));
            else if (words[i] == "nodes") seen = std::uint64_t(number(++i));
            else if (words[i] == "nps") speed = std::uint64_t(number(++i));
            else if (words[i] == "score") {
                line.mate = words.value(++i) == "mate";
                line.score = int(number(++i));
                scored = true;
            } else if (words[i] == "pv") {
                moves = words.mid(i + 1);  // read later, see `unread`
                break;
            }
        }
        const int known = int(analysis.lines.size());
        if (!scored || moves.isEmpty() || rank < 1 || rank > known + 1) return;
        // UCI scores are from the view of the side to move.
        if (current.side_to_move() == BLACK) line.score = -line.score;

        // It replaces the line of this rank from the last depth, or is a new one.
        if (rank > known) analysis.lines.push_back(line);
        else analysis.lines[rank - 1] = line;
        unread.resize(analysis.lines.size());
        unread[rank - 1] = std::move(moves);
        analysis.nodesPerSecond = speed;
        analysis.nodes = seen;
        changed = true;
    }
}

void Engine::program_ended(const QString& reason) {
    ready = searching = stopping = false;
    next.reset();
    Q_EMIT failed(reason);
}
