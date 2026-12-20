#pragma once

#include <QMainWindow>

#include <vector>

#include "board.h"
#include "move.h"

class BoardWidget;
class QLineEdit;
class QPushButton;

// ---------------------------------------------------------------------------
// The program's window: the board, and under it buttons to step through the
// moves and a box with the position as FEN, which you can edit to show
// another position.
//
// The window owns the position (`board`). The widgets only show it. Every
// change goes through show_position, so they can't get out of step.
// ---------------------------------------------------------------------------
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    MainWindow();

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

    Board board;  // starts in the standard starting position, and remembers the moves played
    std::vector<Move> undone;  // moves taken back, newest last: redo plays them again

    // Qt deletes these together with the window: they are its children.
    BoardWidget* boardWidget;
    QPushButton* undoButton;
    QPushButton* redoButton;
    QLineEdit* fenBox;
};
