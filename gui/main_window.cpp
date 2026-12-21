#include "main_window.h"

#include <QAction>
#include <QActionGroup>
#include <QClipboard>
#include <QCloseEvent>
#include <QDate>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QSaveFile>
#include <QThread>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStatusBar>
#include <QStringDecoder>
#include <QStyleHints>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <optional>

#include "board_widget.h"
#include "engine.h"
#include "eval_bar.h"
#include "levels.h"
#include "moves_widget.h"
#include "notation.h"
#include "openings.h"
#include "opponent.h"
#include "pgn.h"
#include "play_dialog.h"
#include "review_graph.h"
#include "reviewer.h"
#include "themes.h"

namespace {

constexpr char FILE_TYPES[] = "Chess games (*.pgn);;All files (*)";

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

// "Anderssen, Adolf - Kieseritzky, Lionel, 1-0 (1851)", or as much of it as
// the game knows. Empty if it doesn't know who played.
QString game_title(const Game& game) {
    const auto tag = [&](const char* name) {
        const QString value = QString::fromStdString(game.tag(name));
        return value.startsWith('?') || value == "*" ? QString() : value;  // how PGN writes "unknown"
    };
    const QString white = tag("White"), black = tag("Black"), year = tag("Date").section('.', 0, 0);
    if (white.isEmpty() && black.isEmpty()) return tag("Event");
    QString title = (white.isEmpty() ? "?" : white) + u" \u2013 " + (black.isEmpty() ? "?" : black);
    if (!tag("Result").isEmpty()) title += ", " + tag("Result");
    if (!year.isEmpty()) title += " (" + year + ")";
    return title;
}

QString result_text(double whitePoints) {
    return whitePoints == 1 ? "1-0" : whitePoints == 0 ? "0-1" : QString(u"\u00BD-\u00BD");
}

// What the review says about this move: "12... Qh4: -0.20", or
// "12... Qh4 is a blunder: from -0.20 to +5.10. Better was 12... Nf6."
QString verdict(const Review& review, int i) {
    const ReviewedPosition& position = review.at(i);
    const QString move = i == 0 ? "The start" : QString::fromStdString(position.move);
    if (!position.score) return move;
    const QString score = QString::fromStdString(position.score->text);
    const Judgment judgment = review.judgment(i);
    if (judgment == Judgment::FINE) return move + ": " + score;

    const PositionScore& before = *review.at(i - 1).score;  // without it there would be no judgment
    const char* what = judgment == Judgment::BLUNDER ? "a blunder" : judgment == Judgment::MISTAKE ? "a mistake" : "an inaccuracy";
    return QString("%1 is %2: from %3 to %4. Better was %5.")
        .arg(move, what, QString::fromStdString(before.text), score, QString::fromStdString(before.bestText));
}

// A score from White's view: "+0.35", or "#3" / "#-3" for a checkmate in 3
// moves by White / Black. (The engine's own `analyze` command writes it the
// same way.)
QString score_text(const AnalysisLine& line) {
    return line.mate ? QString("#%1").arg(line.score) : QString::asprintf("%+.2f", line.score / 100.0);
}

}  // namespace

MainWindow::MainWindow(const QString& engineProgram) {
    // The live analysis thinks with one thread per processor core. (Most
    // processors report two "threads" per core, but those share the core.)
    engine = new Engine(engineProgram, this, 128, std::clamp(QThread::idealThreadCount() / 2, 1, 8));
    evalBar = new EvalBar;
    boardWidget = new BoardWidget;
    engineButton = new QPushButton("Engine");
    engineButton->setCheckable(true);
    engineButton->setChecked(true);
    lineCountBox = new QSpinBox;
    lineCountBox->setRange(1, MAX_LINES);
    lineCountBox->setValue(QSettings().value("lines", 3).toInt());
    lineCountBox->setFocusPolicy(Qt::ClickFocus);
    depthLabel = new QLabel;
    auto* flipButton = new QPushButton("Flip board");
    fenBox = new QLineEdit;
    auto* showButton = new QPushButton("Show");
    auto* startButton = new QPushButton("Starting position");
    titleLabel = new QLabel;
    titleLabel->setWordWrap(true);
    gameList = new QListWidget;
    gameList->setUniformItemSizes(true);  // quicker with thousands of games
    openingLabel = new CutLabel;
    movesWidget = new MovesWidget;
    opponent = new Opponent(engineProgram, this);
    playButton = new QPushButton;
    reviewer = new Reviewer(engineProgram, this);
    reviewGraph = new ReviewGraph;
    verdictLabel = new QLabel;
    verdictLabel->setWordWrap(true);
    verdictLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    // Always room for two lines, so that nothing jumps while you step through.
    verdictLabel->setMinimumHeight(2 * verdictLabel->fontMetrics().lineSpacing());
    countsLabel = new QLabel;
    reviewButton = new QPushButton;

    make_actions();

    // Layouts place widgets for you and move them when the window changes
    // size: a few rows, under the board in a column.
    auto* engineRow = new QHBoxLayout;
    engineRow->addWidget(engineButton);
    engineRow->addWidget(new QLabel("Lines"));
    engineRow->addWidget(lineCountBox);
    engineRow->addStretch();  // empty space takes the spare width
    engineRow->addWidget(depthLabel);

    // A grid, so that the moves start at the same place in every row.
    auto* lines = new QGridLayout;
    lines->setColumnStretch(1, 1);  // the moves take the spare width
    for (int i = 0; i < MAX_LINES; ++i) {
        scoreLabels[i] = new QLabel;
        scoreLabels[i]->setMinimumWidth(scoreLabels[i]->fontMetrics().horizontalAdvance("+00.00"));
        moveLabels[i] = new CutLabel;
        lines->addWidget(scoreLabels[i], i, 0);
        lines->addWidget(moveLabels[i], i, 1);
    }

    auto* buttons = new QHBoxLayout;
    for (QAction* action : { startAction, backAction, forwardAction, endAction }) {
        auto* button = new QToolButton;
        button->setDefaultAction(action);  // the button does it, and is grey when it isn't possible
        button->setFocusPolicy(Qt::NoFocus);
        button->setMinimumWidth(40);
        buttons->addWidget(button);
    }
    buttons->addWidget(flipButton);
    buttons->addStretch();
    buttons->addWidget(startButton);

    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel("FEN"));
    row->addWidget(fenBox, 1);  // 1: this one takes the spare width
    row->addWidget(showButton);

    auto* column = new QVBoxLayout;
    column->addWidget(new BoardArea(evalBar, boardWidget), 1);  // the board takes the spare height
    column->addLayout(engineRow);
    column->addLayout(lines);
    column->addLayout(buttons);
    column->addLayout(row);

    auto* left = new QWidget;
    left->setLayout(column);

    auto* rightColumn = new QVBoxLayout;
    rightColumn->addWidget(titleLabel);
    rightColumn->addWidget(openingLabel);
    rightColumn->addWidget(gameList, 1);
    rightColumn->addWidget(movesWidget, 2);  // twice as high as the list of games
    rightColumn->addWidget(reviewGraph);
    rightColumn->addWidget(verdictLabel);
    rightColumn->addWidget(countsLabel);
    rightColumn->addWidget(reviewButton);
    rightColumn->addWidget(playButton);
    auto* right = new QWidget;
    right->setLayout(rightColumn);

    // Side by side, with an edge between them that can be dragged. A
    // QMainWindow has one widget in its middle, which holds the rest.
    auto* sides = new QSplitter;
    sides->addWidget(left);
    sides->addWidget(right);
    sides->setStretchFactor(0, 1);  // a wider window gives its width to the board
    sides->setChildrenCollapsible(false);
    setCentralWidget(sides);

    // Signals and slots, Qt's way to react to things: "when this object sends
    // this signal, call that function on that object".
    connect(showButton, &QPushButton::clicked, this, &MainWindow::load_fen);
    connect(fenBox, &QLineEdit::returnPressed, this, &MainWindow::load_fen);
    connect(startButton, &QPushButton::clicked, this, &MainWindow::load_start_position);

    connect(boardWidget, &BoardWidget::move_made, this, &MainWindow::play);
    connect(movesWidget, &MovesWidget::move_clicked, this, &MainWindow::go_to);
    connect(movesWidget, &MovesWidget::move_clicked, boardWidget, [this] { boardWidget->setFocus(); });
    connect(movesWidget, &MovesWidget::menu_wanted, this, [this](const QPoint& at) { movesMenu->popup(at); });
    connect(gameList, &QListWidget::currentRowChanged, this, &MainWindow::choose_game);
    connect(flipButton, &QPushButton::clicked, this, &MainWindow::flip_board);

    connect(engineButton, &QPushButton::toggled, this, &MainWindow::update_engine);
    connect(lineCountBox, &QSpinBox::valueChanged, this, &MainWindow::change_line_count);
    connect(lineCountBox, &QSpinBox::valueChanged, this, &MainWindow::update_engine);  // after the one above
    connect(engine, &Engine::analysis_ready, this, &MainWindow::show_analysis);
    connect(engine, &Engine::failed, this, &MainWindow::engine_failed);

    connect(playButton, &QPushButton::clicked, this, &MainWindow::play_or_resign);
    connect(opponent, &Opponent::move_chosen, this, &MainWindow::play);
    connect(opponent, &Opponent::failed, this, [this](const QString& reason) { finish_playing(std::nullopt, "The game can't go on. " + reason); });

    connect(reviewButton, &QPushButton::clicked, this, &MainWindow::review_game);
    connect(reviewGraph, &ReviewGraph::point_clicked, this, [this](int index) {
        go_to(review.at(index).node);
        boardWidget->setFocus();
    });
    connect(reviewer, &Reviewer::position_done, this, &MainWindow::position_reviewed);
    connect(reviewer, &Reviewer::finished, this, &MainWindow::finish_review);
    connect(reviewer, &Reviewer::failed, this, [this](const QString& reason) {
        clear_review();
        statusBar()->showMessage("No review. " + reason);
    });

    // Keys for the buttons. While you type in the FEN box they go to the box
    // instead (the arrow keys move the cursor there), so the board starts with
    // the keyboard focus, and clicking it takes the focus back.
    flipButton->setShortcut(QKeySequence("F"));
    engineButton->setShortcut(QKeySequence("E"));
    boardWidget->setFocusPolicy(Qt::ClickFocus);
    boardWidget->setFocus();

    change_line_count();
    restoreGeometry(QSettings().value("window").toByteArray());  // where the window was last time
    new_game(Board());
}

// Everything in the menus.
void MainWindow::make_actions() {
    const auto add = [this](QMenu* menu, const char* name, const QList<QKeySequence>& keys, auto what) {
        QAction* action = menu->addAction(name);
        action->setShortcuts(keys);
        connect(action, &QAction::triggered, this, what);
        return action;
    };
    QMenu* file = menuBar()->addMenu("&File");  // &: Alt+F opens it
    add(file, "&New game", { QKeySequence("Ctrl+N") }, &MainWindow::load_start_position);
    add(file, "&Open...", { QKeySequence("Ctrl+O") }, &MainWindow::open);
    add(file, "&Save", { QKeySequence("Ctrl+S") }, &MainWindow::save);
    add(file, "Save &as...", { QKeySequence("Ctrl+Shift+S") }, &MainWindow::save_as);
    file->addSeparator();
    add(file, "&Copy game", { QKeySequence("Ctrl+C") },
        [this] { QGuiApplication::clipboard()->setText(QString::fromStdString(write_pgn(game))); });
    add(file, "&Paste game or position", { QKeySequence("Ctrl+V") }, &MainWindow::paste_game);

    movesMenu = menuBar()->addMenu("&Moves");
    startAction = add(movesMenu, "To the &start", { QKeySequence("Home") }, [this] { go_to(line.front()); });
    backAction = add(movesMenu, "&Back", { QKeySequence("Left"), QKeySequence("Ctrl+Z") }, &MainWindow::back);
    forwardAction = add(movesMenu, "&Forward", { QKeySequence("Right"), QKeySequence("Ctrl+Y") }, &MainWindow::forward);
    endAction = add(movesMenu, "To the &end", { QKeySequence("End") }, [this] { go_to(line.back()); });
    startAction->setIconText("|<");  // what the buttons say
    backAction->setIconText("<");
    forwardAction->setIconText(">");
    endAction->setIconText(">|");
    movesMenu->addSeparator();
    mainLineAction = add(movesMenu, "&Make this the main line", {}, &MainWindow::make_main_line);
    deleteAction = add(movesMenu, "&Delete from here on", { QKeySequence("Delete") }, &MainWindow::delete_move);

    // How it looks. In a group only one action can be checked, like the
    // buttons of an old radio. What you choose is remembered by QSettings.
    QMenu* view = menuBar()->addMenu("&View");
    const auto choice = [this](QMenu* menu, QActionGroup* group, const QString& name, bool checked, auto what) {
        QAction* action = menu->addAction(name);
        action->setCheckable(true);
        group->addAction(action);
        connect(action, &QAction::triggered, this, what);
        if (checked) {
            action->setChecked(true);
            what();
        }
    };
    QMenu* colors = view->addMenu("&Board colors");
    auto* colorGroup = new QActionGroup(this);
    const QString usedColors = QSettings().value("boardColors", board_themes()[0].name).toString();
    for (const BoardTheme& theme : board_themes())
        choice(colors, colorGroup, theme.name, usedColors == theme.name, [this, &theme] { use_theme(theme); });

    QMenu* window = view->addMenu("&Window colors");
    auto* windowGroup = new QActionGroup(this);
    const QString usedWindow = QSettings().value("windowColors", "Like Windows").toString();
    for (const auto& [name, scheme] : { std::pair{ "Like Windows", Qt::ColorScheme::Unknown }, { "Light", Qt::ColorScheme::Light },
                                        { "Dark", Qt::ColorScheme::Dark } }) {
        choice(window, windowGroup, name, usedWindow == name, [this, name, scheme] {
            QGuiApplication::styleHints()->setColorScheme(scheme);
            QSettings().setValue("windowColors", name);
            movesWidget->set_current(current);  // the mark on the move has colors of its own
        });
    }
}

void MainWindow::use_theme(const BoardTheme& theme) {
    boardWidget->set_theme(theme);
    QSettings().setValue("boardColors", theme.name);
}

void MainWindow::flip_board() {
    boardWidget->flip();
    evalBar->flip();
}

// ---------------------------------------------------------------------------
// The game on the board
// ---------------------------------------------------------------------------

void MainWindow::load_fen() {
    Board start;
    if (!start.set_fen(fenBox->text().trimmed().toStdString())) {
        statusBar()->showMessage("That isn't a valid position, so the board hasn't changed");
    } else if (start.fen() == board.fen()) {
        go_to(current);  // already here: a new game would only lose the moves
    } else if (may_leave()) {
        new_game(start);
    }
}

void MainWindow::load_start_position() {
    if (may_leave()) new_game(Board());
}

void MainWindow::new_game(const Board& start) {
    game = Game(start);
    filePath.clear();
    games = { "" };
    gameIndex = 0;
    gameEdited = gameDamaged = losesText = false;
    setWindowModified(false);
    show_games();
    show_game();
}

void MainWindow::show_game() {
    titleLabel->setText(game_title(game));
    titleLabel->setVisible(!titleLabel->text().isEmpty());
    stop_playing();
    clear_review();
    reviewMarks.clear();
    movesWidget->set_game(game);
    line = game.line_through(Game::ROOT);
    go_to(Game::ROOT);
}

void MainWindow::play(Move move) {
    const std::size_t known = game.node(current).children.size();
    const int node = game.add_move(current, move);
    const bool isNew = game.node(current).children.size() > known;
    // If you take back a move against the engine and play another one, that's
    // how the game really went. The old moves stay as a variation.
    const bool promote = playing && !game.in_main_line(node);
    if (promote) game.make_main_line(node);
    if (isNew || promote) game_changed();
    go_to(node);
    // The same move again: then the engine has already answered it too.
    if (playing && !game.node(node).children.empty() && board.side_to_move() != *playing) go_to(game.node(node).children[0]);
}

void MainWindow::back() {
    if (current != Game::ROOT) go_to(game.node(current).parent);
}

void MainWindow::forward() {
    // Not simply the first child: after going back out of a variation,
    // forward goes into it again.
    const auto here = std::find(line.begin(), line.end(), current);
    if (here + 1 != line.end()) go_to(*(here + 1));
}

void MainWindow::delete_move() {
    if (current == Game::ROOT) return;
    const int parent = game.node(current).parent;
    game.remove(current);
    game_changed();
    go_to(parent);
}

void MainWindow::make_main_line() {
    game.make_main_line(current);
    game_changed();
    go_to(current);
}

void MainWindow::game_changed() {
    gameEdited = true;
    setWindowModified(!filePath.isEmpty());  // shows a * in the title
    movesWidget->set_game(game);
    line.clear();  // it may have changed too: go_to works it out again

    // Is the review still about this game? What was added after its last move
    // doesn't matter. If moves it knows are gone, only the part before stays.
    const int before = review.size();
    review.keep_common(game);
    if (review.size() < before && (reviewer->running() || review.size() < 2)) clear_review();
    else show_review();
}

void MainWindow::go_to(int node) {
    current = node;
    if (std::find(line.begin(), line.end(), node) == line.end()) line = game.line_through(node);
    board = game.board_at(node);

    boardWidget->set_position(board);
    movesWidget->set_current(node);
    fenBox->setText(QString::fromStdString(board.fen()));
    fenBox->setCursorPosition(0);  // show the beginning if it's too long to fit
    statusBar()->showMessage(describe(board));
    const QString opening = QString::fromStdString(opening_of_game(board));
    openingLabel->setText(opening);
    openingLabel->setToolTip(opening);  // it may be cut off
    update_actions();
    show_verdict();
    update_engine();
    next_turn();
}

void MainWindow::update_actions() {
    const bool atStart = current == Game::ROOT, atEnd = current == line.back();
    backAction->setEnabled(!atStart);
    startAction->setEnabled(!atStart);
    forwardAction->setEnabled(!atEnd);
    endAction->setEnabled(!atEnd);
    deleteAction->setEnabled(!atStart);
    mainLineAction->setEnabled(!game.in_main_line(current));
    reviewButton->setEnabled(!playing && !game.node(Game::ROOT).children.empty());
}

// ---------------------------------------------------------------------------
// Files
//
// A PGN file can hold thousands of games. Its text is cut into games, but only
// the one you look at is read move by move. The others stay as text, and are
// saved again exactly as they were.
// ---------------------------------------------------------------------------

bool MainWindow::open_file(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        statusBar()->showMessage("Couldn't open " + path + ": " + file.errorString());
        return false;
    }
    const QByteArray bytes = file.readAll();
    // Text files don't say how they store letters like e with an accent.
    // Newer ones use UTF-8. If it isn't that, it's most likely Latin-1.
    QStringDecoder utf8(QStringDecoder::Utf8);
    QString text = utf8(bytes);
    if (utf8.hasError()) text = QString::fromLatin1(bytes);
    return open_text(text, path);
}

bool MainWindow::open_text(const QString& text, const QString& path) {
    QString lines = text;
    lines.remove('\r');  // Windows ends lines with two characters, \r\n
    std::vector<std::string> found = split_pgn(lines.toStdString());
    if (found.size() == 1) {  // any text at all counts as one game: is it really one?
        const PgnGame only = read_pgn(found[0]);
        if (only.game.tags().empty() && only.game.node(Game::ROOT).children.empty()) found.clear();
    }
    if (found.empty()) {
        statusBar()->showMessage("There are no games in this " + QString(path.isEmpty() ? "text" : "file"));
        return false;
    }

    games = std::move(found);
    filePath = path;
    gameEdited = losesText = false;
    setWindowModified(false);
    show_games();
    load_game(0);
    return true;
}

void MainWindow::show_games() {
    // Filling the list would look like choosing games, so no signals meanwhile.
    const QSignalBlocker quiet(gameList);
    gameList->clear();
    if (games.size() > 1) {
        for (std::size_t i = 0; i < games.size(); ++i) {
            const QString title = game_title(read_pgn_tags(games[i]));
            gameList->addItem(QString("%1. %2").arg(i + 1).arg(title.isEmpty() ? "(no names)" : title));
        }
    }
    gameList->setVisible(games.size() > 1);
    show_file_name();
}

void MainWindow::load_game(int index) {
    PgnGame read = read_pgn(games[index]);
    game = std::move(read.game);
    gameIndex = index;
    gameEdited = false;
    gameDamaged = !read.error.empty();
    {
        const QSignalBlocker quiet(gameList);
        gameList->setCurrentRow(index);
    }
    show_game();
    if (gameDamaged) statusBar()->showMessage("Not everything could be read: " + QString::fromStdString(read.error));
}

void MainWindow::choose_game(int index) {
    if (index < 0 || index == gameIndex) return;
    store_game();  // keep the changes to the one we are leaving
    load_game(index);
}

void MainWindow::store_game() {
    if (!gameEdited) return;
    games[gameIndex] = write_pgn(game);
    gameEdited = false;
    if (gameDamaged) losesText = true;
    gameDamaged = false;
}

bool MainWindow::save_file(const QString& path) {
    store_game();
    if (games[gameIndex].empty()) games[gameIndex] = write_pgn(game);  // a game without any moves

    std::string all;
    for (const std::string& one : games) {
        if (!all.empty()) all += '\n';  // an empty line between games
        all += one.substr(0, one.find_last_not_of(" \n") + 1) + '\n';
    }
    // QSaveFile writes to a new file first and then puts that in place of the
    // old one. If something goes wrong halfway, the old one is still there.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(all.data(), qint64(all.size())) != qint64(all.size()) || !file.commit()) {
        statusBar()->showMessage("Couldn't save " + path + ": " + file.errorString());
        return false;
    }
    filePath = path;
    losesText = false;
    setWindowModified(false);
    show_file_name();
    statusBar()->showMessage("Saved " + path);
    return true;
}

void MainWindow::open() {
    if (!may_leave()) return;
    const QString path = QFileDialog::getOpenFileName(this, "Open games", filePath, FILE_TYPES);
    if (!path.isEmpty()) open_file(path);  // empty: the user pressed Cancel
}

bool MainWindow::save() {
    store_game();
    return filePath.isEmpty() || losesText ? save_as() : save_file(filePath);
}

bool MainWindow::save_as() {
    const QString path = QFileDialog::getSaveFileName(this, "Save games", filePath.isEmpty() ? "game.pgn" : filePath, FILE_TYPES);
    return !path.isEmpty() && save_file(path);
}

void MainWindow::paste_game() {
    const QString text = QGuiApplication::clipboard()->text();
    Board start;
    if (start.set_fen(text.trimmed().toStdString())) {  // a position is fine too
        if (may_leave()) new_game(start);
    } else if (may_leave()) {
        open_text(text);
    }
}

bool MainWindow::may_leave() {
    if (playing && current != Game::ROOT
        && QMessageBox::question(this, "Chess analysis", "You are in the middle of a game. Stop playing?") != QMessageBox::Yes) return false;
    if (!isWindowModified()) return true;
    const auto answer = QMessageBox::question(this, "Chess analysis", "Save the changes to " + QFileInfo(filePath).fileName() + "?",
                                              QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (answer == QMessageBox::Save) return save();
    return answer == QMessageBox::Discard;
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!may_leave()) {
        event->ignore();
        return;
    }
    QSettings().setValue("window", saveGeometry());
    event->accept();
}

void MainWindow::show_file_name() {
    // Qt shows the [*] as a * while setWindowModified is true.
    setWindowTitle(filePath.isEmpty() ? "Chess analysis" : QFileInfo(filePath).fileName() + "[*] - Chess analysis");
}

// ---------------------------------------------------------------------------
// Playing against the engine
//
// It's an ordinary game, with one rule added: at the end of the line, when
// it's the engine's turn, the opponent is asked for a move. That is played the
// same way as yours. So you can still step back and look around. And to take
// back a move, go back to before it and play another one.
// ---------------------------------------------------------------------------

void MainWindow::play_or_resign() {
    if (!playing) {
        Board start;
        const bool canStartHere = start.set_fen(board.fen()) && !final_result(start);
        if (const std::optional<GameChoice> choice = ask_for_game(this, canStartHere)) start_playing(*choice);
    } else if (QMessageBox::question(this, "Chess analysis", "Resign this game?") == QMessageBox::Yes && playing) {
        finish_playing(*playing == WHITE ? 0 : 1, "You resigned");
    }
}

void MainWindow::start_playing(const GameChoice& choice) {
    Board start;
    if (choice.fromHere) start.set_fen(board.fen());  // the position without the moves before it
    if (!may_leave()) return;
    new_game(start);

    const char* name = levels()[choice.level].name;
    game.set_tag("Event", "Game against the engine");
    game.set_tag("Date", QDate::currentDate().toString("yyyy.MM.dd").toStdString());
    game.set_tag("White", choice.you == WHITE ? "You" : std::string("Engine (") + name + ")");
    game.set_tag("Black", choice.you == BLACK ? "You" : std::string("Engine (") + name + ")");
    titleLabel->setText(game_title(game));
    titleLabel->show();

    playing = choice.you;
    playLevel = choice.level;
    if (boardWidget->is_flipped() != (choice.you == BLACK)) flip_board();  // your pieces at the bottom
    // No help during the game.
    engineWasOn = engineButton->isChecked();
    engineButton->setChecked(false);
    engineButton->setEnabled(false);
    playButton->setText("Resign");
    boardWidget->setFocus();
    go_to(Game::ROOT);
}

void MainWindow::next_turn() {
    opponent->stop();  // whatever it was thinking about, you may be somewhere else now
    const bool yourTurn = !playing || board.side_to_move() == *playing;
    boardWidget->set_locked(!yourTurn);
    if (!playing || !game.node(current).children.empty()) return;

    if (const std::optional<double> result = final_result(board)) {
        const bool won = *result == (*playing == WHITE ? 1 : 0);
        finish_playing(result, *result == 0.5 ? describe(board) : won ? "Checkmate, you win!" : "Checkmate, you lose");
    } else if (board.repetitions() >= 2) {
        finish_playing(0.5, "Draw: the same position for the third time");
    } else if (board.halfmove_clock() >= 100) {
        finish_playing(0.5, "Draw: 50 moves without a capture or a pawn move");
    } else if (!yourTurn) {
        statusBar()->showMessage("The engine is thinking...");
        opponent->think(board, levels()[playLevel]);
    }
}

void MainWindow::finish_playing(std::optional<double> whitePoints, const QString& reason) {
    if (whitePoints) {
        game.set_tag("Result", *whitePoints == 1 ? "1-0" : *whitePoints == 0 ? "0-1" : "1/2-1/2");
        titleLabel->setText(game_title(game));
        gameEdited = true;
        setWindowModified(!filePath.isEmpty());
    }
    stop_playing();
    update_actions();
    statusBar()->showMessage(reason);
}

void MainWindow::stop_playing() {
    playButton->setText("Play against the engine...");
    if (!playing) return;
    playing.reset();
    opponent->stop();
    boardWidget->set_locked(false);
    engineButton->setEnabled(true);
    engineButton->setChecked(engineWasOn);  // which also makes it look at the board again
}

// ---------------------------------------------------------------------------
// The review
//
// review.h has the rules, the reviewer brings the scores, and here they come
// together. The numbers of the moves are the same everywhere: position 12 is
// the one after 12 moves, counting both sides', also in the graph.
// ---------------------------------------------------------------------------

void MainWindow::review_game() {
    if (reviewer->running()) {
        reviewer->stop();  // what it found so far stays on the graph
        show_review();
        return;
    }
    review = Review(game);
    const Board end = game.board_at(game.line_through(Game::ROOT).back());
    // Where the game is over, the result says it all.
    if (const std::optional<double> result = final_result(end))
        review.set_score(review.size() - 1, { *result, result_text(*result).toStdString(), {}, "" });
    reviewer->start(end);
    show_review();
}

void MainWindow::position_reviewed(int index, const Analysis& analysis) {
    if (!analysis.lines.empty()) {
        const AnalysisLine& best = analysis.lines[0];
        const Board position = game.board_at(review.at(index).node);
        review.set_score(index, { expected_points(best), score_text(best).toStdString(), best.moves,
                                  line_to_san(position, { best.moves[0] }) });
    }
    reviewer->look_closer(review.take_doubtful());
    show_review();
}

void MainWindow::finish_review() {
    const std::string before = write_pgn(game);
    for (const auto& [node, nag] : reviewMarks) game.remove_nag(node, nag);  // from the review before this one
    reviewMarks = annotate(game, review);

    // The game has new variations, but you may be looking at a move right now:
    // keep the place, and let the engine go on thinking.
    if (write_pgn(game) != before) {
        gameEdited = true;
        setWindowModified(!filePath.isEmpty());
    }
    movesWidget->set_game(game);
    movesWidget->set_current(current);
    line = game.line_through(line.back());  // a better line can go on where it ended
    update_actions();
    show_review();
}

void MainWindow::clear_review() {
    reviewer->stop();
    review = Review();
    show_review();
}

void MainWindow::show_review() {
    std::vector<ReviewGraph::Point> points(review.size());
    for (int i = 0; i < review.size(); ++i) {
        points[i].tip = verdict(review, i);
        points[i].judgment = review.judgment(i);
        if (!review.at(i).score) continue;
        points[i].points = review.at(i).score->points;
    }
    reviewGraph->set_points(std::move(points));

    // A small table, which also explains the colors of the dots.
    QString table = "<table cellspacing='4'><tr><td></td>", white = "<tr><td>White</td>", black = "<tr><td>Black</td>";
    for (const auto& [kind, name] : { std::pair{ Judgment::INACCURACY, "Inaccuracies" }, { Judgment::MISTAKE, "Mistakes" },
                                      { Judgment::BLUNDER, "Blunders" } }) {
        table += QString("<td><font color='%1'>&#9679;</font> %2</td>").arg(judgment_color(kind).name(), name);  // a dot
        white += QString("<td align='center'>%1</td>").arg(review.count(true, kind));
        black += QString("<td align='center'>%1</td>").arg(review.count(false, kind));
    }
    countsLabel->setText(table + "</tr>" + white + "</tr>" + black + "</tr></table>");

    const bool there = review.size() > 0;
    reviewGraph->setVisible(there);
    countsLabel->setVisible(there);
    verdictLabel->setVisible(there);
    reviewButton->setText(reviewer->running() ? QString("Stop the review (%1%2 of %3)")
                                .arg(reviewer->looking_closer() ? "closer look: " : "").arg(reviewer->done()).arg(reviewer->of()) : "Review game");
    reviewButton->setShortcut(QKeySequence("R"));  // a new text takes the key away
    show_verdict();
}

void MainWindow::show_verdict() {
    const int i = review.index_of(current);
    reviewGraph->set_current(i);
    verdictLabel->setText(i < 0 ? QString() : verdict(review, i));
}

// ---------------------------------------------------------------------------
// The engine
// ---------------------------------------------------------------------------

void MainWindow::update_engine() {
    const std::optional<double> result = final_result(board);
    if (engineButton->isChecked() && !result) {
        // The bar and the rows keep showing the last position's until the
        // first answer comes, a moment later. Clearing them would flicker.
        engine->analyze(board);
        return;
    }
    engine->stop();
    boardWidget->set_arrows({});
    clear_lines();
    depthLabel->clear();
    if (result) evalBar->show_result(*result);
    else evalBar->clear();
}

void MainWindow::show_analysis(const Analysis& a) {
    const AnalysisLine& best = a.lines[0];
    evalBar->show_score(best);
    depthLabel->setText(QString("Depth %1, %2M positions/s")
                            .arg(best.depth).arg(double(a.nodesPerSecond) / 1e6, 0, 'f', 1));

    std::vector<Move> arrows;
    const int count = std::min(int(a.lines.size()), MAX_LINES);
    for (int i = 0; i < count; ++i) {
        const AnalysisLine& next = a.lines[i];
        scoreLabels[i]->setText(score_text(next));
        moveLabels[i]->setText(QString::fromStdString(line_to_san(board, next.moves)));
        // An arrow says "this is a good move", so only draw it for moves that
        // are nearly as good as the best: at most 0.05 points worse, which is
        // about half a pawn in an even game.
        if (std::abs(expected_points(next) - expected_points(best)) <= 0.05) arrows.push_back(next.moves[0]);
    }
    clear_lines(count);  // the position may have fewer moves than there are rows
    boardWidget->set_arrows(arrows);
}

void MainWindow::change_line_count() {
    const int count = lineCountBox->value();
    for (int i = 0; i < MAX_LINES; ++i) {
        scoreLabels[i]->setVisible(i < count);
        moveLabels[i]->setVisible(i < count);
    }
    engine->set_line_count(count);
    QSettings().setValue("lines", count);
}

void MainWindow::clear_lines(int first) {
    for (int i = first; i < MAX_LINES; ++i) {
        scoreLabels[i]->clear();
        moveLabels[i]->clear();
    }
}

void MainWindow::engine_failed(const QString& reason) {
    engineButton->setChecked(false);  // pressing it again starts a new one
    moveLabels[0]->setText(reason);
}
