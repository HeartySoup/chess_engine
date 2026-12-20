#include "main_window.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStatusBar>
#include <QVBoxLayout>

#include "board_widget.h"

MainWindow::MainWindow() {
    setWindowTitle("Chess analysis");

    boardWidget = new BoardWidget;
    fenBox = new QLineEdit;
    auto* showButton = new QPushButton("Show");
    auto* startButton = new QPushButton("Starting position");

    // Layouts place widgets for you and move them when the window changes
    // size: a row for the FEN box and buttons, under the board in a column.
    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel("FEN"));
    row->addWidget(fenBox, 1);  // 1: this one takes the spare width
    row->addWidget(showButton);
    row->addWidget(startButton);

    auto* column = new QVBoxLayout;
    column->addWidget(boardWidget, 1);  // the board takes the spare height
    column->addLayout(row);

    // A QMainWindow has one widget in its middle, which holds the rest.
    auto* center = new QWidget;
    center->setLayout(column);
    setCentralWidget(center);

    // Signals and slots, Qt's way to react to things: "when this object sends
    // this signal, call that function on that object".
    connect(showButton, &QPushButton::clicked, this, &MainWindow::load_fen);
    connect(fenBox, &QLineEdit::returnPressed, this, &MainWindow::load_fen);
    connect(startButton, &QPushButton::clicked, this, &MainWindow::load_start_position);

    show_position();
}

void MainWindow::load_fen() {
    // set_fen checks the FEN, and leaves the board alone if it's not valid.
    if (board.set_fen(fenBox->text().trimmed().toStdString()))
        show_position();
    else
        statusBar()->showMessage("That isn't a valid position, so the board hasn't changed");
}

void MainWindow::load_start_position() {
    board.set_fen(START_FEN);
    show_position();
}

void MainWindow::show_position() {
    boardWidget->set_position(board);
    fenBox->setText(QString::fromStdString(board.fen()));
    fenBox->setCursorPosition(0);  // show the beginning if it's too long to fit

    QString status = board.side_to_move() == WHITE ? "White to move" : "Black to move";
    if (board.in_check()) status += ", in check";
    statusBar()->showMessage(status);
}
