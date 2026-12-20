#pragma once

#include <QMainWindow>

#include <vector>

#include "board.h"
#include "move.h"

class BoardWidget;
class Engine;
class EvalBar;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
struct Analysis;

// ---------------------------------------------------------------------------
// The program's window: the board with the evaluation bar next to it, and
// under it what the engine thinks, buttons to step through the moves, and a
// box with the position as FEN, which you can edit to show another position.
//
// The window owns the position (`board`). The widgets only show it. Every
// change goes through show_position, so they can't get out of step.
// ---------------------------------------------------------------------------
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    // engineProgram: the engine to run, any program that speaks UCI.
    explicit MainWindow(const QString& engineProgram);

private:
    // Switches to the position typed in the FEN box, if it is a valid one.
    void load_fen();
    void load_start_position();
    // Plays a move the user made on the board.
    void play(Move move);
    // Takes back the last move, and plays it again.
    void undo();
    void redo();
    // Makes everything in the window match `board`.
    void show_position();

    // Tells the engine what to do now: think about `board`, or rest because
    // it's switched off or the game is over.
    void update_engine();
    // The engine found out more: show what it thinks now.
    void show_analysis(const Analysis& analysis);
    // Shows as many rows as there are lines to look for, and tells the engine.
    void change_line_count();
    // Empties the rows from this one on.
    void clear_lines(int first = 0);
    // The engine isn't there. Everything else keeps working.
    void engine_failed(const QString& reason);

    Board board;  // starts in the standard starting position, and remembers the moves played
    std::vector<Move> undone;  // moves taken back, newest last: redo plays them again

    // Qt deletes these together with the window: they are its children.
    Engine* engine;
    EvalBar* evalBar;
    BoardWidget* boardWidget;
    QPushButton* engineButton;  // stays down while the engine is on
    QSpinBox* lineCountBox;     // how many lines to look for
    QLabel* depthLabel;         // how deep and how fast it searches
    // One row for each line: its score, and the moves the engine expects.
    static constexpr int MAX_LINES = 5;
    QLabel* scoreLabels[MAX_LINES];
    QLabel* moveLabels[MAX_LINES];
    QPushButton* undoButton;
    QPushButton* redoButton;
    QLineEdit* fenBox;
};
