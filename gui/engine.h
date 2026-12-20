#pragma once

#include <QObject>
#include <QProcess>
#include <QString>

#include <cstdint>
#include <optional>
#include <vector>

#include "board.h"
#include "move.h"

// What the engine thinks of a position, after searching it to some depth.
struct Analysis {
    int depth = 0;
    // From White's view: plus is good for White. If `mate` is set, the score
    // is the number of moves to checkmate (minus: Black gives it), otherwise
    // it is in centipawns.
    int score = 0;
    bool mate = false;
    std::uint64_t nodesPerSecond = 0;
    std::vector<Move> line;  // the best moves for both sides, starting with the one to play now
};

// ---------------------------------------------------------------------------
// The chess engine, running as a separate program next to the app. We send it
// UCI commands and read its answers, like any chess GUI does, so another UCI
// engine would work too.
//
// Nothing here ever waits for the engine: the window would freeze meanwhile.
// We ask for something and return. When the engine has written an answer, Qt
// calls read_output, and what it says comes out as a signal.
//
// A conversation, with > for what we send:
//   > uci                             who are you?
//   uciok                             (after a list of its options)
//   > isready
//   readyok
//   > position fen ... moves e2e4
//   > go infinite                     think until I say stop
//   info depth 1 score cp -30 pv e7e5
//   info depth 2 ...                  and so on, deeper and deeper
//   > stop
//   bestmove e7e5                     the search is over
// ---------------------------------------------------------------------------
class Engine : public QObject {
    Q_OBJECT

public:
    explicit Engine(const QString& programPath, QObject* parent = nullptr);
    ~Engine() override;  // ends the program too

    // Think about this position from now on, instead of any earlier one.
    // Starts the program if it isn't running.
    void analyze(const Board& position);
    // Stop thinking. The program keeps running, ready for the next position.
    void stop();

Q_SIGNALS:
    // The engine finished another depth of the position it was last given.
    void analysis_ready(const Analysis& analysis);
    // The program couldn't be started, or ended by itself.
    void failed(const QString& reason);

private:
    void send(const QString& command);
    void read_output();
    void handle_line(const QString& line);
    void start_search();
    void program_ended(const QString& reason);

    QString path;
    QProcess process;

    bool ready = false;      // it has answered "readyok"
    bool searching = false;  // we sent "go", and its "bestmove" hasn't come yet
    bool stopping = false;   // ... and we sent "stop" since
    Board current;               // the position being searched
    std::optional<Board> next;   // the position to search as soon as it can
};
