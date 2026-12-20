#include "main_window.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QStatusBar>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>

#include "board_widget.h"
#include "engine.h"
#include "eval_bar.h"
#include "movegen.h"
#include "notation.h"

namespace {

// The evaluation bar and the board, always side by side and equally high.
// Qt's layouts can't keep something square, so this one places them itself.
class BoardArea : public QWidget {
public:
    BoardArea(EvalBar* evalBar, BoardWidget* boardWidget) : bar(evalBar), board(boardWidget) {
        bar->setParent(this);
        board->setParent(this);
    }
    QSize sizeHint() const override { return board->sizeHint() + QSize(BAR_WIDTH + GAP, 0); }
    QSize minimumSizeHint() const override { return board->minimumSizeHint() + QSize(BAR_WIDTH + GAP, 0); }

protected:
    void resizeEvent(QResizeEvent*) override {
        const int size = std::min(width() - BAR_WIDTH - GAP, height()) / 8 * 8;  // whole pixels per square
        const int left = (width() - BAR_WIDTH - GAP - size) / 2, top = (height() - size) / 2;
        bar->setGeometry(left, top, BAR_WIDTH, size);
        board->setGeometry(left + BAR_WIDTH + GAP, top, size, size);
    }

private:
    static constexpr int BAR_WIDTH = 30, GAP = 6;
    EvalBar* bar;
    BoardWidget* board;
};

// One line of text that ends in "..." when it doesn't fit. A normal label
// would make the window wider instead.
class CutLabel : public QLabel {
public:
    CutLabel() { setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter(this).drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter,
                                fontMetrics().elidedText(text(), Qt::ElideRight, width()));
    }
};

// If the game is over: White's points, 1, 0.5 or 0.
std::optional<double> final_result(const Board& board) {
    MoveList moves;
    generate_legal_moves(board, moves);
    if (moves.size() == 0 && board.in_check()) return board.side_to_move() == WHITE ? 0 : 1;  // checkmate
    if (moves.size() == 0 || board.is_insufficient_material()) return 0.5;
    return std::nullopt;
}

// Whose turn it is, or how the game ended.
QString describe(const Board& board) {
    if (const std::optional<double> result = final_result(board)) {
        if (*result == 1) return "Checkmate, White wins";
        if (*result == 0) return "Checkmate, Black wins";
        return board.is_insufficient_material() ? "Draw: neither side has enough pieces to checkmate"
                                                : "Draw by stalemate";
    }

    QString text = board.side_to_move() == WHITE ? "White to move" : "Black to move";
    if (board.in_check()) text += ", in check";
    // With these two a player can claim a draw, but may also play on.
    if (board.repetitions() >= 2) text += " (draw by threefold repetition)";
    else if (board.halfmove_clock() >= 100) text += " (draw by the 50-move rule)";
    return text;
}

// A score from White's view: "+0.35", or "#3" / "#-3" for a checkmate in 3
// moves by White / Black. (The engine's own `analyze` command writes it the
// same way.)
QString score_text(const Analysis& a) {
    return a.mate ? QString("#%1").arg(a.score) : QString::asprintf("%+.2f", a.score / 100.0);
}

}  // namespace

MainWindow::MainWindow(const QString& engineProgram) {
    setWindowTitle("Chess analysis");

    engine = new Engine(engineProgram, this);
    evalBar = new EvalBar;
    boardWidget = new BoardWidget;
    engineButton = new QPushButton("Engine");
    engineButton->setCheckable(true);
    engineButton->setChecked(true);
    lineLabel = new CutLabel;
    depthLabel = new QLabel;
    undoButton = new QPushButton("Undo");
    redoButton = new QPushButton("Redo");
    auto* flipButton = new QPushButton("Flip board");
    fenBox = new QLineEdit;
    auto* showButton = new QPushButton("Show");
    auto* startButton = new QPushButton("Starting position");

    // Layouts place widgets for you and move them when the window changes
    // size: three rows, under the board in a column.
    auto* thoughts = new QHBoxLayout;
    thoughts->addWidget(engineButton);
    thoughts->addWidget(lineLabel, 1);  // 1: this one takes the spare width
    thoughts->addWidget(depthLabel);

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(undoButton);
    buttons->addWidget(redoButton);
    buttons->addWidget(flipButton);
    buttons->addStretch();  // empty space takes the spare width
    buttons->addWidget(startButton);

    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel("FEN"));
    row->addWidget(fenBox, 1);
    row->addWidget(showButton);

    auto* column = new QVBoxLayout;
    column->addWidget(new BoardArea(evalBar, boardWidget), 1);  // the board takes the spare height
    column->addLayout(thoughts);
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
    connect(flipButton, &QPushButton::clicked, evalBar, &EvalBar::flip);

    connect(engineButton, &QPushButton::toggled, this, &MainWindow::update_engine);
    connect(engine, &Engine::analysis_ready, this, &MainWindow::show_analysis);
    connect(engine, &Engine::failed, this, &MainWindow::engine_failed);

    // Keys for the buttons. While you type in the FEN box they go to the box
    // instead (Ctrl+Z undoes your typing), so the board starts with the
    // keyboard focus, and clicking it takes the focus back.
    undoButton->setShortcut(QKeySequence("Ctrl+Z"));
    redoButton->setShortcut(QKeySequence("Ctrl+Y"));
    flipButton->setShortcut(QKeySequence("F"));
    engineButton->setShortcut(QKeySequence("E"));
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
    update_engine();
}

// ---------------------------------------------------------------------------
// The engine
// ---------------------------------------------------------------------------

void MainWindow::update_engine() {
    const std::optional<double> result = final_result(board);
    if (engineButton->isChecked() && !result) {
        // The bar and the text keep showing the last position's until the
        // first answer comes, a moment later. Clearing them would flicker.
        engine->analyze(board);
        return;
    }
    engine->stop();
    boardWidget->set_arrow(Move());
    lineLabel->clear();
    depthLabel->clear();
    if (result) evalBar->show_result(*result);
    else evalBar->clear();
}

void MainWindow::show_analysis(const Analysis& a) {
    evalBar->show_analysis(a);
    boardWidget->set_arrow(a.line[0]);
    lineLabel->setText(score_text(a) + "   " + QString::fromStdString(line_to_san(board, a.line)));
    depthLabel->setText(QString("Depth %1, %2M positions/s")
                            .arg(a.depth).arg(double(a.nodesPerSecond) / 1e6, 0, 'f', 1));
}

void MainWindow::engine_failed(const QString& reason) {
    engineButton->setChecked(false);  // pressing it again starts a new one
    lineLabel->setText(reason);
}
