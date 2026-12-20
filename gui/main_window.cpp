#include "main_window.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStatusBar>
#include <QVBoxLayout>

#include "board_widget.h"
#include "movegen.h"

// Whose turn it is, or how the game ended.
static QString describe(const Board& board) {
    const bool white = board.side_to_move() == WHITE;
    MoveList moves;
    generate_legal_moves(board, moves);
    if (moves.size() == 0) {
        if (!board.in_check()) return "Draw by stalemate";
        return white ? "Checkmate, Black wins" : "Checkmate, White wins";
    }
    if (board.is_insufficient_material()) return "Draw: neither side has enough pieces to checkmate";

    QString text = white ? "White to move" : "Black to move";
    if (board.in_check()) text += ", in check";
    // With these two a player can claim a draw, but may also play on.
    if (board.repetitions() >= 2) text += " (draw by threefold repetition)";
    else if (board.halfmove_clock() >= 100) text += " (draw by the 50-move rule)";
    return text;
}

MainWindow::MainWindow() {
    setWindowTitle("Chess analysis");

    boardWidget = new BoardWidget;
    undoButton = new QPushButton("Undo");
    redoButton = new QPushButton("Redo");
    auto* flipButton = new QPushButton("Flip board");
    fenBox = new QLineEdit;
    auto* showButton = new QPushButton("Show");
    auto* startButton = new QPushButton("Starting position");

    // Layouts place widgets for you and move them when the window changes
    // size: two rows, under the board in a column.
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(undoButton);
    buttons->addWidget(redoButton);
    buttons->addWidget(flipButton);
    buttons->addStretch();  // empty space takes the spare width
    buttons->addWidget(startButton);

    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel("FEN"));
    row->addWidget(fenBox, 1);  // 1: this one takes the spare width
    row->addWidget(showButton);

    auto* column = new QVBoxLayout;
    column->addWidget(boardWidget, 1);  // the board takes the spare height
    column->addLayout(buttons);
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

    connect(boardWidget, &BoardWidget::move_made, this, &MainWindow::play);
    connect(undoButton, &QPushButton::clicked, this, &MainWindow::undo);
    connect(redoButton, &QPushButton::clicked, this, &MainWindow::redo);
    connect(flipButton, &QPushButton::clicked, boardWidget, &BoardWidget::flip);

    // Keys for the buttons. While you type in the FEN box they go to the box
    // instead (Ctrl+Z undoes your typing), so the board starts with the
    // keyboard focus, and clicking it takes the focus back.
    undoButton->setShortcut(QKeySequence("Ctrl+Z"));
    redoButton->setShortcut(QKeySequence("Ctrl+Y"));
    flipButton->setShortcut(QKeySequence("F"));
    boardWidget->setFocusPolicy(Qt::ClickFocus);
    boardWidget->setFocus();

    show_position();
}

void MainWindow::load_fen() {
    // set_fen checks the FEN, and leaves the board alone if it's not valid.
    if (board.set_fen(fenBox->text().trimmed().toStdString())) {
        undone.clear();  // those moves belonged to the old position
        show_position();
    } else {
        statusBar()->showMessage("That isn't a valid position, so the board hasn't changed");
    }
}

void MainWindow::load_start_position() {
    board.set_fen(START_FEN);
    undone.clear();
    show_position();
}

void MainWindow::play(Move move) {
    board.make_move(move);
    undone.clear();  // the moves taken back no longer follow from here
    show_position();
}

void MainWindow::undo() {
    if (board.moves_made() == 0) return;
    undone.push_back(board.last_move());
    board.undo_move();
    show_position();
}

void MainWindow::redo() {
    if (undone.empty()) return;
    board.make_move(undone.back());
    undone.pop_back();
    show_position();
}

void MainWindow::show_position() {
    boardWidget->set_position(board);
    fenBox->setText(QString::fromStdString(board.fen()));
    fenBox->setCursorPosition(0);  // show the beginning if it's too long to fit
    undoButton->setEnabled(board.moves_made() > 0);
    redoButton->setEnabled(!undone.empty());
    statusBar()->showMessage(describe(board));
}
