#pragma once

#include <QMainWindow>

#include "board.h"

class BoardWidget;
class QLineEdit;

// ---------------------------------------------------------------------------
// The program's window: the board, and under it a box with the position as
// FEN, which you can edit to show another position.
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
    // Makes everything in the window match `board`.
    void show_position();

    Board board;  // starts in the standard starting position

    // Qt deletes these together with the window: they are its children.
    BoardWidget* boardWidget;
    QLineEdit* fenBox;
};
