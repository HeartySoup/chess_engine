#pragma once

#include <QObject>
#include <QProcess>
#include <QString>

#include <cstdint>
#include <optional>
#include <vector>

#include "board.h"
#include "move.h"

// One move worth considering, according to the engine.
struct AnalysisLine {
    int depth = 0;  // how many moves ahead it has looked, counting both sides' moves
    // From White's view: plus is good for White. If `mate` is set, the score
    // is the number of moves to checkmate (minus: Black gives it), otherwise
    // it is in centipawns.
    int score = 0;
    bool mate = false;
    std::vector<Move> moves;  // the move, and how the game would go on
};

// What the engine thinks of a position so far.
struct Analysis {
    std::vector<AnalysisLine> lines;  // best first, never empty
    std::uint64_t nodesPerSecond = 0;
    std::uint64_t nodes = 0;          // positions it has looked at so far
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
//   > setoption name MultiPV value 2  show me the 2 best moves
//   > position fen ... moves e2e4
//   > go infinite                     think until I say stop
//   info depth 1 multipv 1 score cp -30 pv e7e5
//   info depth 1 multipv 2 score cp -35 pv c7c5
//   info depth 2 multipv 1 ...        and so on, deeper and deeper
//   > stop
//   bestmove e7e5                     the search is over
// ---------------------------------------------------------------------------
class Engine : public QObject {
    Q_OBJECT

public:
    // hashMb: how much memory it gets to remember positions, in MB. The
    // engine's own default is meant for quick games; an analysis can run for
    // minutes. threads: how many threads it searches with.
    explicit Engine(const QString& programPath, QObject* parent = nullptr, int hashMb = 128, int threads = 1);
    ~Engine() override;  // ends the program too

    // Think about this position from now on, instead of any earlier one.
    // Starts the program if it isn't running. The limit is written as in UCI:
    // "infinite" (until told to stop), "movetime 500" or "depth 4".
    void analyze(const Board& position, const QString& limit = "infinite");
    // Stop thinking. The program keeps running, ready for the next position.
    void stop();
    // How many lines to look for (fewer if the position has fewer moves). It
    // counts from the next call to analyze.
    void set_line_count(int count) { lineCount = count; }
    // Forget all earlier positions before the next one: then what it says
    // doesn't depend on what it was asked before.
    void forget() { forgetFirst = true; }
    // For long work in the background: everything else on the computer goes
    // first. To be called before the program starts.
    void set_low_priority();

Q_SIGNALS:
    // The engine knows more about the position it was last given.
    void analysis_ready(const Analysis& analysis);
    // The limit given to analyze is reached, and this is what it knows at the end.
    void finished(const Analysis& analysis);
    // The program couldn't be started, or ended by itself.
    void failed(const QString& reason);

private:
    void send(const QString& command);
    void read_output();
    void handle_line(const QString& text);
    // Turns the moves of the lines, as the engine wrote them, into Moves.
    void read_moves();
    void start_search();
    void program_ended(const QString& reason);

    QString path;
    int hash;
    int threads;
    QProcess process;

    bool ready = false;      // it has answered "readyok"
    bool searching = false;  // we sent "go", and its "bestmove" hasn't come yet
    bool stopping = false;   // ... and we sent "stop" since
    int lineCount = 1;
    bool forgetFirst = false;
    Board current;               // the position being searched
    Analysis analysis;           // what it has said about it so far
    bool changed = false;        // ... and it said something new, not reported yet
    // For each of its lines: the moves as the engine wrote them ("e2e4 e7e5"),
    // if they haven't been read into the line yet. Reading them takes a
    // while, and the engine writes many more lines than are ever shown: of
    // all the lines that arrive together, only the last of each rank counts.
    std::vector<QStringList> unread;
    std::optional<Board> next;   // the position to search as soon as it can
    QString nextLimit;           // ... and how far
};
