#include "main_window.h"

#include <QAction>
#include <QActionGroup>
#include <QClipboard>
#include <QCloseEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QListWidget>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QThread>
#include <QTimer>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStatusBar>
#include <QStringDecoder>
#include <QStyleHints>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QApplication>
#include <QResizeEvent>

#include <algorithm>
#include <cmath>

#include <functional>
#include <map>
#include <optional>
#include <unordered_map>

#include "bitboard.h"
#include "board_widget.h"
#include "engine.h"
#include "explainer.h"
#include "habit_panel.h"
#include "move_explainer.h"
#include "quiet_explainer.h"
#include "line_label.h"
#include "looks.h"
#include "board_tags.h"
#include "plan_panel.h"
#include "plan_story.h"
#include "planner.h"
#include "eval_bar.h"
#include "glide.h"
#include "account_dialog.h"
#include "moves_widget.h"
#include "notation.h"
#include "online.h"
#include "openings.h"
#include "pgn.h"
#include "player_bar.h"
#include "review_graph.h"
#include "reviewer.h"
#include "studier.h"
#include "setup.h"
#include "setup_dialog.h"
#include "style.h"
#include "themes.h"

namespace {

constexpr char FILE_TYPES[] = "Chess games (*.pgn);;All files (*)";

// The evaluation bar and the board, always side by side and equally high, and
// a player's bar above and below the board. Qt's layouts can't keep something
// square, so this one places them itself.
class BoardArea : public QWidget {
public:
    BoardArea(EvalBar* evalBar, BoardWidget* boardWidget, PlayerBar* topBar, PlayerBar* bottomBar)
        : bar(evalBar), board(boardWidget), upper(topBar), lower(bottomBar) {
        for (QWidget* part : { (QWidget*)bar, (QWidget*)board, (QWidget*)upper, (QWidget*)lower }) part->setParent(this);
    }
    QSize sizeHint() const override { return board->sizeHint() + QSize(bar_width() + GAP, 2 * (PLAYER + GAP)); }
    // How wide it wants to be at this height: just enough for the bar and the board.
    static int width_for(int height) { return bar_width() + GAP + (height - 2 * (PLAYER + GAP)) / 8 * 8; }
    QSize minimumSizeHint() const override { return board->minimumSizeHint() + QSize(bar_width() + GAP, 2 * (PLAYER + GAP)); }

protected:
    void resizeEvent(QResizeEvent*) override {
        const int around = 2 * (PLAYER + GAP), BAR_WIDTH = bar_width();
        const int size = std::min(width() - BAR_WIDTH - GAP, height() - around) / 8 * 8;  // whole pixels per square
        const int left = (width() - BAR_WIDTH - GAP - size) / 2, top = (height() - size - around) / 2;
        const int boardLeft = left + BAR_WIDTH + GAP, boardTop = top + PLAYER + GAP;
        upper->setGeometry(boardLeft, top, size, PLAYER);
        bar->setGeometry(left, boardTop, BAR_WIDTH, size);
        board->setGeometry(boardLeft, boardTop, size, size);
        lower->setGeometry(boardLeft, boardTop + size + GAP, size, PLAYER);
    }

private:
    static constexpr int GAP = 8, PLAYER = 36;
    static int bar_width() { return look().barWidth; }
    EvalBar* bar;
    BoardWidget* board;
    PlayerBar *upper, *lower;
};

// The whole window under the menus: the board area and the panel side by
// side, like on the websites. The board is as big as the height allows, the
// panel gets the width that is left (within limits), and if there is still
// some left, the two stay together in the middle instead of drifting apart.
class Page : public QWidget {
public:
    Page(QWidget* boardArea, QWidget* sidePanel) : area(boardArea), panel(sidePanel) {
        area->setParent(this);
        panel->setParent(this);
        share.moved = light.moved = [this] { update(around()); };
    }
    // The evaluation is behind everything: a line across the page, and the
    // number on it. Both glide to a new evaluation.
    void show_evaluation(double whiteShare, bool isFlipped, const QString& text) {
        if (flipped != isFlipped) flipped = isFlipped, update();
        if (score != text) score = text, update(around());
        const double lightness = whiteShare >= 0.5 ? 1 : 0;
        if (is_look(LookId::CLASSIC) || !isVisible()) return share.jump_to(whiteShare), light.jump_to(lightness);
        share.go_to(whiteShare);
        light.go_to(lightness);
    }
    // Another look: everything goes to its new place.
    void look_changed() {
        shadows = QPixmap();
        for (QWidget* each : { (QWidget*)this, area }) {
            QResizeEvent event(each->size(), each->size());
            QApplication::sendEvent(each, &event);
        }
        updateGeometry();
        update();
    }
    QSize minimumSizeHint() const override {
        const QSize a = area->minimumSizeHint(), p = panel->minimumSizeHint();
        return { MARGINS.left() + a.width() + GAP + PANEL_MIN + MARGINS.right(),
                 MARGINS.top() + std::max(a.height(), p.height()) + MARGINS.bottom() };
    }

protected:
    // The panel needs another height than before (the review appeared, more
    // engine lines, ...): so does this, and the window should know.
    bool event(QEvent* event) override {
        if (event->type() == QEvent::LayoutRequest) updateGeometry();
        return QWidget::event(event);
    }
    void resizeEvent(QResizeEvent*) override {
        const QRect inside = rect().marginsRemoved(MARGINS);
        const int wanted = BoardArea::width_for(inside.height());
        const int panelWidth = std::clamp(inside.width() - wanted - GAP, PANEL_MIN, PANEL_MAX);
        const int areaWidth = std::min(wanted, inside.width() - GAP - panelWidth);
        const int left = inside.left() + (inside.width() - areaWidth - GAP - panelWidth) / 2;
        area->setGeometry(left, inside.top(), areaWidth, inside.height());
        panel->setGeometry(left + areaWidth + GAP, inside.top(), panelWidth, inside.height());
    }
    void paintEvent(QPaintEvent*) override {
        if (is_look(LookId::CLASSIC)) return;  // the style sheet's color is enough
        const QRectF board = board_place();
        const double whites = board.height() * share.value(), dots = devicePixelRatio();
        double line = flipped ? board.top() + whites : board.bottom() - whites;
        if (!share.is_moving()) line = std::round(line * dots) / dots;  // sharp once it stands still
        const PagePlaces places{ QRectF(rect()), board, QRectF(panel->geometry()), score_place(), line, flipped };

        // The shadows take longest to draw, and they stay the same while the line moves.
        if (shadows.isNull() || shadowed != std::pair(board, panel->geometry()) || shadows.devicePixelRatio() != dots || shadows.size() != size() * dots) {
            shadows = QPixmap(size() * dots);
            shadows.setDevicePixelRatio(dots);
            shadows.fill(Qt::transparent);
            QPainter onShadows(&shadows);
            paint_shadows(onShadows, places);
            shadowed = { board, panel->geometry() };
        }
        QPainter painter(this);
        paint_sky(painter, places);
        painter.drawPixmap(0, 0, shadows);
        paint_score(painter, places, score, light.value());
    }

private:
    static constexpr QMargins MARGINS{ 12, 8, 14, 12 };
    static constexpr int GAP = 16, PANEL_MIN = 444, PANEL_MAX = 700;
    QRectF board_place() const {
        const auto* board = area->findChild<BoardWidget*>();
        return QRectF(board->geometry()).translated(area->pos());
    }
    QRectF score_place() const { return QRectF(area->findChild<EvalBar*>()->geometry()).translated(area->pos()); }
    // What can be seen of the page. Not the board and the panel: they cover it,
    // and take longer to draw. Only their edges and round corners let it through.
    QRegion around() const {
        const auto inside = [](const QRect& r) {
            constexpr int ROUND = 24, EDGE = 2;
            return QRegion(r.adjusted(ROUND, EDGE, -ROUND, -EDGE)) + QRegion(r.adjusted(EDGE, ROUND, -EDGE, -ROUND));
        };
        return QRegion(rect()) - inside(panel->geometry()) - inside(board_place().toRect());
    }
    QWidget *area, *panel;
    Glide share{ 0.5, 11 };  // how much of the evaluation is White's, 0 to 1
    Glide light{ 1, 22 };    // the color of the number's box
    QString score;
    bool flipped = false;
    QPixmap shadows;                      // drawn once,
    std::pair<QRectF, QRect> shadowed{};  // ... for the board and the panel in these places
};

// Scrolls what's in it, but only if there isn't enough height: it asks for
// exactly what its contents need. (A QScrollArea on its own asks for some
// size that has nothing to do with them, and labels without one are squashed.)
class FitScroll : public QScrollArea {
public:
    explicit FitScroll(QWidget* contents) {
        setWidget(contents);
        setWidgetResizable(true);  // as wide as this
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setFocusPolicy(Qt::NoFocus);  // the arrow keys stay the board's
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
        contents->installEventFilter(this);
    }
    QSize sizeHint() const override {
        const int needed = widget()->heightForWidth(width());
        return { 200, needed >= 0 ? needed : widget()->sizeHint().height() };
    }
    QSize minimumSizeHint() const override { return { 0, std::min(LOWEST, sizeHint().height()) }; }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QScrollArea::resizeEvent(event);
        if (event->size().width() != event->oldSize().width()) updateGeometry();  // the text wraps differently
    }
    bool eventFilter(QObject* object, QEvent* event) override {
        if (object == widget() && event->type() == QEvent::LayoutRequest) updateGeometry();  // another text
        return QScrollArea::eventFilter(object, event);
    }

private:
    static constexpr int LOWEST = 64;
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

}  // namespace

namespace {

// A label whose look the style sheet gives by this name.
QLabel* named_label(const char* name, const QString& text = QString()) {
    auto* label = new QLabel(text);
    label->setObjectName(name);
    return label;
}

// The grades, in the order the review lists them.
constexpr Grade GRADE_ORDER[] = { Grade::BRILLIANT, Grade::GREAT, Grade::BEST, Grade::EXCELLENT, Grade::GOOD, Grade::BOOK,
                                  Grade::INACCURACY, Grade::MISTAKE, Grade::BLUNDER };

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

// A game in the list of games: who played, with their ratings, and the
// result. Under it, if the game knows them, when it was played, how fast,
// and how it went for the account's player:
//   "3. Hikaru (3440) – petrgnojek (2730), 1-0
//    2026.12.01 · Blitz 5 min · Won"
QString game_row(const Game& game, int number, const QString& account) {
    const auto tag = [&](const QString& name) {
        const QString value = QString::fromStdString(game.tag(name.toStdString()));
        return value.startsWith('?') || value == "-" || value == "*" ? QString() : value;
    };
    const auto player = [&](const QString& side) {
        const QString name = tag(side), rating = tag(side + "Elo");
        return (name.isEmpty() ? "?" : name) + (rating.isEmpty() ? "" : " (" + rating + ")");
    };
    QString row = QString("%1. ").arg(number);
    if (tag("White").isEmpty() && tag("Black").isEmpty()) row += tag("Event").isEmpty() ? "(no names)" : tag("Event");
    else row += player("White") + u" \u2013 " + player("Black");
    const QString result = tag("Result");
    if (!result.isEmpty()) row += ", " + result;

    QStringList details;
    if (QString date = tag("Date"); !date.isEmpty()) details << date.remove(".??");  // "1999.??.??" is 1999
    if (const QString clock = time_control_text(tag("TimeControl")); !clock.isEmpty()) details << clock;
    const bool white = tag("White").compare(account, Qt::CaseInsensitive) == 0;
    if (!account.isEmpty() && !result.isEmpty() && (white || tag("Black").compare(account, Qt::CaseInsensitive) == 0))
        details << (result == "1-0" ? (white ? "Won" : "Lost") : result == "0-1" ? (white ? "Lost" : "Won") : "Draw");
    return details.isEmpty() ? row : row + "\n" + details.join(u" \u00B7 ");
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

// The review card's two lines, like the websites': a headline with the
// grade, "10. Nxb5 is brilliant", and under it the details, "+1.85", or for a
// bad move "From -0.20 to +5.10. Better was 12... Nf6."
QString headline(const ReviewedPosition& move, Grade grade) {
    const QString text = QString::fromStdString(move.move);
    const char* what = nullptr;
    switch (grade) {
    case Grade::BRILLIANT: what = "brilliant"; break;
    case Grade::GREAT: what = "a great move"; break;
    case Grade::BEST: what = "the best move"; break;
    case Grade::EXCELLENT: what = "excellent"; break;
    case Grade::GOOD: what = "good"; break;
    case Grade::BOOK: what = "a book move"; break;
    case Grade::INACCURACY: what = "an inaccuracy"; break;
    case Grade::MISTAKE: what = "a mistake"; break;
    case Grade::BLUNDER: what = "a blunder"; break;
    case Grade::NONE: return text;
    }
    return text + " is " + what;
}

// `before` is the position before the move, or nothing for the start.
QString details(const ReviewedPosition* before, const ReviewedPosition& move, Grade grade) {
    if (!move.score) return QString();
    const QString score = QString::fromStdString(move.score->text);
    if (!before || !before->score) return score;
    const QString best = QString::fromStdString(before->score->bestText);
    if (judge(lost_points(*before, move)) != Judgment::FINE)
        return QString("From %1 to %2. Better was %3.").arg(QString::fromStdString(before->score->text), score, best);
    const bool wasBest = grade == Grade::BRILLIANT || grade == Grade::GREAT || grade == Grade::BEST || grade == Grade::BOOK;
    return wasBest || best.isEmpty() ? score : score + u" \u00B7 Best was " + best;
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
    topBar = new PlayerBar(BLACK);
    bottomBar = new PlayerBar(WHITE);
    engineButton = new QPushButton("Engine");
    engineButton->setCheckable(true);
    engineButton->setChecked(true);
    engineButton->setToolTip("The engine thinks along (E)");
    arrowsButton = new QPushButton("Arrows");
    arrowsButton->setCheckable(true);
    arrowsButton->setToolTip("Arrows for the engine's best moves (Shift+A)");
    lineCountBox = new QSpinBox;
    lineCountBox->setRange(1, MAX_LINES);
    lineCountBox->setValue(QSettings().value("lines", 3).toInt());
    lineCountBox->setFocusPolicy(Qt::ClickFocus);
    depthLabel = named_label("depth");
    flipButton = new QPushButton;
    flipButton->setObjectName("icon");
    flipButton->setToolTip("Flip board");
    fenBox = new QLineEdit;
    fenBox->setObjectName("fen");
    auto* showButton = new QPushButton("Show");
    startButton = new QPushButton("Starting position");
    setupButton = new QPushButton("Set up position");
    setupButton->setToolTip("Set up a position: put pieces wherever you like, and analyze from there (Ctrl+E)");
    titleLabel = named_label("title");
    titleLabel->setWordWrap(true);
    gameList = new QListWidget;
    gameList->setUniformItemSizes(true);  // quicker with thousands of games
    gameList->setToolTip("Click a game to see it, double-click to review it");
    gamesHint = named_label("hint", "Open a file with several games (Ctrl+O), or load the games of a Chess.com or Lichess account.");
    gamesHint->setWordWrap(true);
    gamesHint->setAlignment(Qt::AlignCenter);
    accountButton = new QPushButton("Games from Chess.com or Lichess...");
    pasteBox = new QPlainTextEdit;
    pasteBox->setObjectName("paste");
    pasteBox->setPlaceholderText("Paste a game here: its moves (PGN), as the websites give them under Share or Download. "
                                 "Or a position (FEN).");
    pasteBox->setFixedHeight(96);
    pasteBox->setTabChangesFocus(true);  // Tab goes on to the buttons instead of into the text
    pasteHint = named_label("muted");
    pasteHint->setWordWrap(true);
    auto* analyzeButton = new QPushButton("Analyze");
    analyzeButton->setToolTip("Show the game on the board");
    auto* reviewPastedButton = new QPushButton("Review");
    reviewPastedButton->setObjectName("reviewPasted");
    reviewPastedButton->setToolTip("Show the game and review it right away");
    // For an empty move list: one click to paste whatever was copied.
    auto* pasteNowButton = new QPushButton("Paste a game");
    pasteNowButton->setToolTip("Analyze the game (PGN) or position (FEN) you copied (Ctrl+V)");
    emptyMoves = new QWidget;
    {
        auto* column = new QVBoxLayout(emptyMoves);
        column->setContentsMargins(0, 24, 0, 0);
        column->setSpacing(10);
        auto* hint = named_label("hint", "No moves yet. Play them on the board, or paste a game someone played.");
        hint->setWordWrap(true);
        hint->setAlignment(Qt::AlignCenter);
        hint->setContentsMargins(0, 0, 0, 0);
        column->addWidget(hint);
        column->addWidget(pasteNowButton, 0, Qt::AlignHCenter);
    }
    online = new OnlineGames(this);
    openingLabel = new CutLabel;
    openingLabel->setObjectName("opening");
    movesWidget = new MovesWidget;
    reviewer = new Reviewer(engineProgram, this);
    reviewGraph = new ReviewGraph;
    reviewGraph->setFixedHeight(84);
    reviewHint = named_label("hint", "Review the game to see the best moves, the mistakes, and how accurately each side played.");
    reviewHint->setWordWrap(true);
    reviewHint->setAlignment(Qt::AlignCenter);
    gradeIcon = new QLabel;
    gradeIcon->setFixedSize(30, 30);
    gradeLabel = new QLabel;
    verdictLabel = new QLabel;
    verdictLabel->setWordWrap(true);
    verdictLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    verdictLabel->setObjectName("verdict");
    // Why, in words, with the line under it (see show_explanation).
    explainer = new Explainer(engineProgram, this);
    connect(explainer, &Explainer::found, this, [this] { show_verdict(); ask_quiet(); });
    quietExplainer = new QuietExplainer(engineProgram, this);
    connect(quietExplainer, &QuietExplainer::found, this, &MainWindow::show_verdict);
    moveExplainer = new MoveExplainer(engineProgram, this);
    connect(moveExplainer, &MoveExplainer::found, this, &MainWindow::show_verdict);
    for (QLabel** label : {&punishLabel, &bestLabel, &whyLabel}) {
        *label = new QLabel;
        (*label)->setWordWrap(true);
        (*label)->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        (*label)->setTextFormat(Qt::PlainText);
    }
    punishLabel->setObjectName("explanation");      // (names for the tests)
    bestLabel->setObjectName("bestExplanation");
    whyLabel->setObjectName("moveReasons");
    punishLine = new LineLabel(2);
    bestLine = new LineLabel(2);
    punishLine->setObjectName("line");
    bestLine->setObjectName("line");
    punishLine->clicked = [this](int count) { play_moves(punishMoves.from, punishMoves.moves, count); };
    bestLine->clicked = [this](int count) { play_moves(bestMoves.from, bestMoves.moves, count); };

    planner = new Planner(engineProgram, this);
    planPanel = new PlanPanel;
    connect(planPanel, &PlanPanel::plan_wanted, this, &MainWindow::make_plan);
    connect(planPanel, &PlanPanel::marks_wanted, boardWidget, &BoardWidget::set_marks);
    connect(planPanel, &PlanPanel::labels_wanted, this, &MainWindow::set_labels_shown);
    connect(planPanel, &PlanPanel::line_clicked, this, [this](const std::vector<Move>& moves, int count) { play_moves(current, moves, count); });
    connect(planner, &Planner::progress, this, [this](double done) { if (!planner->recap(board)) planPanel->show_progress(done); });
    connect(planner, &Planner::planning, planPanel, &PlanPanel::show_planning);
    connect(planner, &Planner::ready, this, &MainWindow::show_plan);
    connect(planner, &Planner::failed, this, [this](const QString& reason) { planPanel->show_message("No plan. " + reason); });

    studier = new Studier(engineProgram, this);
    habitPanel = new HabitPanel;
    connect(habitPanel, &HabitPanel::player_changed, this, &MainWindow::show_habits);
    connect(habitPanel, &HabitPanel::study_wanted, this, &MainWindow::study_games);
    connect(habitPanel, &HabitPanel::example_clicked, this, &MainWindow::open_example);
    connect(studier, &Studier::game_done, this, [this](const StudiedGame& studied) {
        if (!habitBook.add(studied)) statusBar()->showMessage("Couldn't save to " + habitBook.file());
        habitPanel->show_working(studier->done(), studier->of(), studier->minutes_left());
    });
    connect(studier, &Studier::finished, this, &MainWindow::show_habits);
    connect(studier, &Studier::failed, this, [this](const QString& reason) {
        show_habits();
        habitPanel->show_status("Stopped. " + reason);
    });

    reviewButton = new QPushButton;
    reviewButton->setObjectName("primary");

    make_actions();

    // Layouts place widgets for you and move them when the window changes
    // size: rows (QHBoxLayout) inside columns (QVBoxLayout) inside rows...

    // ---- The engine: a row of settings, and a row for each line ----
    auto* engineRow = new QHBoxLayout;
    engineRow->addWidget(engineButton);
    engineRow->addWidget(arrowsButton);
    engineRow->addSpacing(6);
    engineRow->addWidget(named_label("muted", "Lines"));
    engineRow->addWidget(lineCountBox);
    engineRow->addStretch();  // empty space takes the spare width
    engineRow->addWidget(depthLabel);

    // A grid, so that the moves start at the same place in every row.
    auto* lines = new QGridLayout;
    lines->setColumnStretch(1, 1);  // the moves take the spare width
    lines->setHorizontalSpacing(10);
    lines->setVerticalSpacing(7);
    // The style sheet makes these bigger than other text (#line, and the
    // chips). The scores' room is measured in that bigger font.
    QFont scoreFont = font();
    scoreFont.setPointSizeF(10.5);
    scoreFont.setBold(true);
    for (int i = 0; i < MAX_LINES; ++i) {
        scoreLabels[i] = new QLabel;
        scoreLabels[i]->setAlignment(Qt::AlignCenter);
        scoreLabels[i]->setMinimumWidth(QFontMetrics(scoreFont).horizontalAdvance("+00.00") + 16);
        moveLabels[i] = new LineLabel;
        moveLabels[i]->clicked = [this, i](int count) { play_line(i, count); };
        moveLabels[i]->setObjectName("line");
        lines->addWidget(scoreLabels[i], i, 0);
        lines->addWidget(moveLabels[i], i, 1);
    }

    auto* fenRow = new QHBoxLayout;
    fenRow->addWidget(named_label("muted", "FEN"));
    fenRow->addWidget(fenBox, 1);  // 1: this one takes the spare width
    fenRow->addWidget(showButton);

    // The engine's part, at the top of the panel: always in sight, whichever
    // tab is open.
    auto* engineBox = new QFrame;
    engineBox->setObjectName("engineBox");
    auto* engineColumn = new QVBoxLayout(engineBox);
    engineColumn->setContentsMargins(12, 10, 12, 12);
    engineColumn->setSpacing(10);
    engineColumn->addLayout(engineRow);
    engineColumn->addLayout(lines);

    // ---- The Moves tab ----
    auto* movesPage = new QWidget;
    auto* movesColumn = new QVBoxLayout(movesPage);
    movesColumn->setContentsMargins(0, 8, 0, 0);
    movesColumn->addWidget(openingLabel);
    movesColumn->addWidget(emptyMoves);
    movesColumn->addWidget(movesWidget, 1);  // the moves take the spare height
    movesColumn->addLayout(fenRow);

    // ---- The review, under the tabs: a card with what the review says about
    // the move on the board, and the graph ----
    reviewCard = new QFrame;
    reviewCard->setObjectName("card");
    auto* cardRow = new QHBoxLayout(reviewCard);
    cardRow->setContentsMargins(10, 8, 10, 8);
    cardRow->addWidget(gradeIcon, 0, Qt::AlignTop);
    auto* cardText = new QVBoxLayout;
    cardText->setSpacing(1);
    cardText->addWidget(gradeLabel);
    cardText->addWidget(verdictLabel);
    cardText->addSpacing(4);
    cardText->addWidget(punishLabel);
    cardText->addWidget(punishLine);
    cardText->addSpacing(2);
    cardText->addWidget(bestLabel);
    cardText->addWidget(bestLine);
    cardText->addSpacing(2);
    cardText->addWidget(whyLabel);
    cardRow->addLayout(cardText, 1);
    reviewPart = new QWidget;
    auto* reviewPartColumn = new QVBoxLayout(reviewPart);
    reviewPartColumn->setContentsMargins(0, 0, 0, 0);
    reviewPartColumn->setSpacing(8);
    cardScroll = new FitScroll(reviewCard);
    reviewPartColumn->addWidget(cardScroll);
    reviewPartColumn->addWidget(reviewGraph);

    // ---- The Review tab: how well each side played ----

    // White's numbers on the left, Black's on the right, like on chessigma.
    auto* table = new QGridLayout;
    table->setHorizontalSpacing(10);
    table->setVerticalSpacing(3);
    table->setColumnStretch(0, 1);
    table->setColumnStretch(3, 1);
    for (int side = 0; side < 2; ++side) {
        sideNames[side] = new QLabel;
        sideNames[side]->setAlignment(Qt::AlignCenter);
        accuracyLabels[side] = named_label("accuracy");
        accuracyLabels[side]->setProperty("side", side == 0 ? "white" : "black");
        accuracyLabels[side]->setAlignment(Qt::AlignCenter);
        accuracyLabels[side]->setMinimumHeight(42);
        table->addWidget(sideNames[side], 0, side * 3);
        table->addWidget(accuracyLabels[side], 1, side * 3);
    }
    auto* accuracyWord = named_label("muted", "Accuracy");
    accuracyWord->setAlignment(Qt::AlignCenter);
    table->addWidget(accuracyWord, 1, 1, 1, 2);
    for (int g = 0; g < GRADES; ++g) {
        gradeIcons[g] = new QLabel;
        auto* name = new QLabel(grade_name(GRADE_ORDER[g]));
        table->addWidget(gradeIcons[g], g + 2, 1);
        table->addWidget(name, g + 2, 2);
        for (int side = 0; side < 2; ++side) {
            countLabels[g][side] = new QLabel;
            countLabels[g][side]->setAlignment(Qt::AlignCenter);
            table->addWidget(countLabels[g][side], g + 2, side * 3);
        }
    }

    reviewBody = new QWidget;
    auto* bodyColumn = new QVBoxLayout(reviewBody);
    bodyColumn->setContentsMargins(0, 0, 0, 0);
    bodyColumn->setSpacing(12);
    bodyColumn->addLayout(table);

    auto* reviewPage = new QWidget;
    auto* reviewColumn = new QVBoxLayout(reviewPage);
    reviewColumn->setContentsMargins(0, 12, 0, 0);
    reviewColumn->addWidget(reviewHint);
    reviewColumn->addWidget(reviewBody);
    reviewColumn->addStretch();

    // If the window is too low for all of it, it can be scrolled.
    auto* reviewScroll = new QScrollArea;
    reviewScroll->setWidget(reviewPage);
    reviewScroll->setWidgetResizable(true);  // as wide as the tab
    reviewScroll->setFrameShape(QFrame::NoFrame);
    reviewScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    // ---- The panel: a title, the tabs, and buttons under them ----
    tabs = new QTabWidget;
    tabs->addTab(movesPage, "Moves");
    tabs->addTab(reviewScroll, "Review");
    auto* gamesPage = new QWidget;
    auto* gamesColumn = new QVBoxLayout(gamesPage);
    gamesColumn->setContentsMargins(0, 12, 6, 0);
    gamesColumn->addWidget(named_label("heading", "Paste a game"));
    gamesColumn->addWidget(pasteBox);
    auto* pasteRow = new QHBoxLayout;
    pasteRow->addWidget(pasteHint, 1);
    pasteRow->addWidget(analyzeButton);
    pasteRow->addWidget(reviewPastedButton);
    gamesColumn->addLayout(pasteRow);
    gamesColumn->addSpacing(10);
    gamesColumn->addWidget(named_label("heading", "More games"));
    gamesColumn->addWidget(accountButton);
    gamesColumn->addWidget(gamesHint);
    gamesColumn->addWidget(gameList, 1);
    gamesColumn->addStretch(0);
    gameList->setMinimumHeight(120);  // a few games, however low the window is
    auto* gamesScroll = new QScrollArea;
    gamesScroll->setWidget(gamesPage);
    gamesScroll->setWidgetResizable(true);
    gamesScroll->setFrameShape(QFrame::NoFrame);
    gamesScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tabs->addTab(gamesScroll, "Games");
    tabs->addTab(planPanel, "Plan");
    tabs->addTab(habitPanel, "Habits");

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(6);
    for (QAction* action : { startAction, backAction, forwardAction, endAction }) {
        auto* button = new QToolButton;
        button->setObjectName("nav");
        button->setDefaultAction(action);  // the button does it, and is grey when it isn't possible
        button->setFocusPolicy(Qt::NoFocus);
        button->setIconSize(QSize(22, 22));
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        button->setMinimumHeight(40);
        buttons->addWidget(button);
    }
    flipButton->setIconSize(QSize(22, 22));
    flipButton->setMinimumHeight(40);
    buttons->addWidget(flipButton);

    auto* actions = new QHBoxLayout;
    actions->addWidget(startButton);
    actions->addWidget(setupButton);

    auto* panel = new QFrame;
    panel->setObjectName("panel");
    auto* panelColumn = new QVBoxLayout(panel);
    panelColumn->setContentsMargins(14, 12, 14, 14);
    panelColumn->setSpacing(10);
    panelColumn->addWidget(titleLabel);
    panelColumn->addWidget(engineBox);
    panelColumn->addWidget(tabs, 1);
    panelColumn->addWidget(reviewPart);  // under the tabs: so they stay where they are when it comes and goes
    panelColumn->addLayout(buttons);
    panelColumn->addWidget(reviewButton);
    panelColumn->addLayout(actions);

    // The Games and Habits tabs are about other games, and the Plan tab about
    // what comes next: there the room goes to them instead of to the review.
    connect(tabs, &QTabWidget::currentChanged, this, &MainWindow::show_review_part);
    connect(tabs, &QTabWidget::currentChanged, this, &MainWindow::show_labels);
    connect(tabs, &QTabWidget::currentChanged, this, [this] { if (tabs->currentWidget() == habitPanel) show_habits(); });

    // Side by side. A QMainWindow has one widget in its middle, which holds the rest.
    auto* page = new Page(new BoardArea(evalBar, boardWidget, topBar, bottomBar), panel);
    page->setObjectName("page");
    setCentralWidget(page);
    evalBar->changed = [this, page] { page->show_evaluation(evalBar->white_share(), evalBar->is_flipped(), evalBar->text()); };
    lookChanged = [page] { page->look_changed(); };

    // Signals and slots, Qt's way to react to things: "when this object sends
    // this signal, call that function on that object".
    connect(showButton, &QPushButton::clicked, this, &MainWindow::load_fen);
    connect(fenBox, &QLineEdit::returnPressed, this, &MainWindow::load_fen);
    connect(startButton, &QPushButton::clicked, this, &MainWindow::load_start_position);
    connect(setupButton, &QPushButton::clicked, this, &MainWindow::set_up_position);

    connect(boardWidget, &BoardWidget::move_made, this, &MainWindow::play);
    connect(movesWidget, &MovesWidget::move_clicked, this, &MainWindow::go_to);
    connect(movesWidget, &MovesWidget::move_clicked, boardWidget, [this] { boardWidget->setFocus(); });
    connect(movesWidget, &MovesWidget::menu_wanted, this, [this](const QPoint& at) { movesMenu->popup(at); });
    connect(gameList, &QListWidget::currentRowChanged, this, &MainWindow::choose_game);
    connect(gameList, &QListWidget::itemDoubleClicked, this, [this] { if (!reviewer->running()) review_game(); });
    connect(accountButton, &QPushButton::clicked, this, &MainWindow::load_account);
    connect(analyzeButton, &QPushButton::clicked, this, [this] { load_pasted(false); });
    connect(reviewPastedButton, &QPushButton::clicked, this, [this] { load_pasted(true); });
    connect(pasteNowButton, &QPushButton::clicked, this, &MainWindow::paste_game);
    connect(pasteBox, &QPlainTextEdit::textChanged, pasteHint, &QLabel::clear);  // an old complaint is about old text
    connect(online, &OnlineGames::games_ready, this, &MainWindow::account_loaded);
    connect(online, &OnlineGames::failed, this, [this](const QString& reason) {
        accountButton->setEnabled(true);
        gamesHint->setText(reason);
        statusBar()->showMessage(reason);
    });
    connect(flipButton, &QPushButton::clicked, this, &MainWindow::flip_board);

    connect(engineButton, &QPushButton::toggled, this, &MainWindow::update_engine);
    connect(engineButton, &QPushButton::toggled, this, &MainWindow::update_actions);  // forward may need the engine
    connect(arrowsButton, &QPushButton::toggled, this, &MainWindow::show_arrows);
    connect(lineCountBox, &QSpinBox::valueChanged, this, &MainWindow::change_line_count);
    connect(lineCountBox, &QSpinBox::valueChanged, this, &MainWindow::update_engine);  // after the one above
    connect(engine, &Engine::analysis_ready, this, &MainWindow::show_analysis);
    linesTimer = new QTimer(this);
    linesTimer->setSingleShot(true);
    connect(linesTimer, &QTimer::timeout, this, &MainWindow::show_lines);
    connect(engine, &Engine::failed, this, &MainWindow::engine_failed);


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
    // "Like Windows" follows Windows when it switches between light and dark.
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        if (windowColors == "Like Windows") use_window_colors(windowColors);
    });

    // Keys for the buttons. While you type in the FEN box they go to the box
    // instead (the arrow keys move the cursor there), so the board starts with
    // the keyboard focus, and clicking it takes the focus back.
    flipButton->setShortcut(QKeySequence("F"));
    engineButton->setShortcut(QKeySequence("E"));
    boardWidget->setFocusPolicy(Qt::ClickFocus);
    boardWidget->setFocus();

    change_line_count();
    show_arrows(QSettings().value("arrows", true).toBool());
    set_labels_shown(QSettings().value("labels", true).toBool());
    resize(1280, 820);  // the first time; after that, where the window was last time
    restoreGeometry(QSettings().value("window").toByteArray());
    wear_look(wantedLook);  // now that all widgets are there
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
    add(file, "Set &up position...", { QKeySequence("Ctrl+E") }, &MainWindow::set_up_position);
    add(file, "&Open...", { QKeySequence("Ctrl+O") }, &MainWindow::open);
    add(file, "&Save", { QKeySequence("Ctrl+S") }, &MainWindow::save);
    add(file, "Save &as...", { QKeySequence("Ctrl+Shift+S") }, &MainWindow::save_as);
    file->addSeparator();
    add(file, "&Copy game", { QKeySequence("Ctrl+C") },
        [this] { QGuiApplication::clipboard()->setText(QString::fromStdString(write_pgn(game))); });
    add(file, "&Paste game or position", { QKeySequence("Ctrl+V") }, &MainWindow::paste_game);
    file->addSeparator();
    add(file, "Games from Chess.com or &Lichess...", { QKeySequence("Ctrl+L") }, &MainWindow::load_account);

    movesMenu = menuBar()->addMenu("&Moves");
    // Also with W A S D, the keys games use for the arrow keys: A and D step,
    // W and S jump to the start and the end. (Not Up and Down themselves: the
    // list of games and the Lines box need those.)
    startAction = add(movesMenu, "To the &start", { QKeySequence("Home"), QKeySequence("W") }, [this] { go_to(line.front()); });
    backAction = add(movesMenu, "&Back", { QKeySequence("Left"), QKeySequence("A"), QKeySequence("Ctrl+Z") }, &MainWindow::back);
    forwardAction = add(movesMenu, "&Forward", { QKeySequence("Right"), QKeySequence("D"), QKeySequence("Ctrl+Y") }, &MainWindow::forward);
    endAction = add(movesMenu, "To the &end", { QKeySequence("End"), QKeySequence("S") }, [this] { go_to(line.back()); });
    movesMenu->addSeparator();
    add(movesMenu, "Make a game &plan", { QKeySequence("P") }, [this] { make_plan(); });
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
    // The arrows: on or off, in the menu and with the button by the engine.
    arrowsAction = view->addAction("Show &arrows");
    arrowsAction->setCheckable(true);
    arrowsAction->setShortcut(QKeySequence("Shift+A"));  // A alone steps back
    connect(arrowsAction, &QAction::toggled, this, &MainWindow::show_arrows);
    view->addSeparator();
    // Everything at once: the board, the pieces, the fonts, the page.
    QMenu* lookMenu = view->addMenu("&Look");
    lookMenu->setToolTipsVisible(true);
    auto* lookGroup = new QActionGroup(this);
    QString usedLook = QSettings().value("look", looks()[0].name).toString();
    // A look that isn't there any more: back to the first.
    if (std::ranges::none_of(looks(), [&](const Look& each) { return usedLook == each.name; })) usedLook = looks()[0].name;
    int lookNumber = 1;
    for (const Look& each : looks()) {
        QAction* action = lookMenu->addAction(QString(each.name).replace("&", "&&"));  // one & alone would underline a letter
        action->setCheckable(true);
        action->setToolTip(each.about);
        action->setShortcut(QKeySequence(QString("Ctrl+%1").arg(lookNumber++)));
        lookGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, id = each.id, name = each.name] {
            QSettings().setValue("look", name);
            wear_look(id);
        });
        if (usedLook == each.name) {
            action->setChecked(true);
            wantedLook = each.id;
        }
    }
    QMenu* colors = view->addMenu("&Board colors");
    auto* colorGroup = new QActionGroup(this);
    // (Saved as "boardTheme": the old "boardColors" had Wood in it for everyone.)
    const QString usedColors = QSettings().value("boardTheme", board_themes()[0].name).toString();
    for (const BoardTheme& theme : board_themes())
        choice(colors, colorGroup, theme.name, usedColors == theme.name, [this, &theme] { use_theme(theme); });

    QMenu* window = view->addMenu("&Window colors");
    classicMenus[0] = colors, classicMenus[1] = window;  // the other looks bring their own
    auto* windowGroup = new QActionGroup(this);
    windowColors = QSettings().value("windowColors", "Dark").toString();
    for (const char* name : { "Dark", "Light", "Like Windows" }) {
        QAction* action = window->addAction(name);
        action->setCheckable(true);
        action->setChecked(windowColors == name);
        windowGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, name] {
            use_window_colors(name);
            QSettings().setValue("windowColors", name);
        });
    }
}

void MainWindow::use_window_colors(const QString& choice) {
    windowColors = choice;
    // Windows draws the window's title bar dark or light by this.
    const auto& own = std::find_if(looks().begin(), looks().end(), [&](const Look& each) { return each.id == wantedLook; })->colors;
    const bool classic = wantedLook == LookId::CLASSIC;
    QGuiApplication::styleHints()->setColorScheme((classic ? choice == "Dark" : own.dark) ? Qt::ColorScheme::Dark
                                                  : !classic || choice == "Light" ? Qt::ColorScheme::Light : Qt::ColorScheme::Unknown);
    use_look(wantedLook, QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);
    color_title_bar(this);

    // The pictures are drawn in the colors of the moment, so draw them again.
    startAction->setIcon(button_icon(ButtonIcon::FIRST));
    backAction->setIcon(button_icon(ButtonIcon::BACK));
    forwardAction->setIcon(button_icon(ButtonIcon::FORWARD));
    endAction->setIcon(button_icon(ButtonIcon::LAST));
    flipButton->setIcon(button_icon(ButtonIcon::FLIP));
    for (int g = 0; g < GRADES; ++g) gradeIcons[g]->setPixmap(grade_pixmap(GRADE_ORDER[g], 18, this));
    movesWidget->set_game(game);  // its text has colors too
    movesWidget->set_current(current);
    show_review();
    update();
}

void MainWindow::wear_look(LookId id) {
    wantedLook = id;
    use_window_colors(windowColors);
    // The board colors of the menu are the classic look's.
    const QString chosen = QSettings().value("boardTheme", board_themes()[0].name).toString();
    const BoardTheme* theme = &board_themes()[0];
    for (const BoardTheme& each : board_themes()) if (chosen == each.name) theme = &each;
    boardWidget->set_theme(id == LookId::CLASSIC ? *theme : look().board);
    for (QMenu* menu : classicMenus) menu->setEnabled(id == LookId::CLASSIC);
    if (lookChanged) lookChanged();
    planPanel->refit();
    // Once everything has its new size: the move on the board stays in sight.
    QTimer::singleShot(0, movesWidget, [this] { movesWidget->set_current(current); });
}

void MainWindow::use_theme(const BoardTheme& theme) {
    boardWidget->set_theme(theme);
    QSettings().setValue("boardTheme", theme.name);
}

void MainWindow::flip_board() {
    boardWidget->flip();
    evalBar->flip();
    topBar->set_side(boardWidget->is_flipped() ? WHITE : BLACK);
    bottomBar->set_side(boardWidget->is_flipped() ? BLACK : WHITE);
    show_players();
}

void MainWindow::show_players() {
    const auto tag = [&](const std::string& name) {
        const QString value = QString::fromStdString(game.tag(name));
        return value.startsWith('?') || value == "-" ? QString() : value;  // how PGN writes "unknown"
    };
    for (PlayerBar* bar : { topBar, bottomBar }) {
        const std::string side = bar->side() == WHITE ? "White" : "Black";
        bar->set_player(tag(side), tag(side + "Elo"));
        bar->set_position(board);
    }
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

void MainWindow::set_up_position() {
    SetupDialog dialog(board, boardWidget->is_flipped(), boardWidget->board_theme(), this);
    // exec waits here until the editor is closed. Analyze can only be pressed
    // once the position is a legal one.
    if (dialog.exec() != QDialog::Accepted) return;
    if (dialog.is_flipped() != boardWidget->is_flipped()) flip_board();  // the way you set it up
    // Nothing changed: keep the game and its moves.
    if (dialog.fen() == setup_fen(setup_of(board))) return;
    Board start;
    if (start.set_fen(dialog.fen()) && may_leave()) new_game(start);
}

void MainWindow::new_game(const Board& start) {
    game = Game(start);
    filePath.clear();
    accountName.clear();
    games = { "" };
    gameIndex = 0;
    gameEdited = gameDamaged = losesText = false;
    setWindowModified(false);
    show_games();
    show_game();
}

void MainWindow::show_game() {
    // First of all: the move on the board and the quick grades were about the
    // old game's moves. Its moves aren't there any more.
    current = Game::ROOT;
    liveScores.clear();
    describedMoves.clear();
    titleLabel->setText(game_title(game));
    titleLabel->setVisible(!titleLabel->text().isEmpty());
    clear_review();
    reviewMarks.clear();
    movesWidget->set_game(game);
    line = game.line_through(Game::ROOT);
    go_to(Game::ROOT);
}

void MainWindow::play(Move move) {
    const std::size_t known = game.node(current).children.size();
    const int node = game.add_move(current, move);
    if (game.node(current).children.size() > known) game_changed();  // a new move, not one the game had
    go_to(node);
}

void MainWindow::back() {
    if (current != Game::ROOT) go_to(game.node(current).parent);
}

void MainWindow::forward() {
    // Along `line`: inside a variation, forward stays in it.
    const auto here = std::find(line.begin(), line.end(), current);
    if (here + 1 != line.end()) go_to(*(here + 1));
    else if (const std::optional<Move> move = next_engine_move()) play(*move);
}

std::optional<Move> MainWindow::next_engine_move() const {
    if (!game.node(current).children.empty() || game.in_main_line(current) || final_result(board)) return std::nullopt;
    // If you step quickly, the engine has hardly looked at this position yet.
    // But it may have looked far ahead from an earlier one, and expected just
    // the moves that led here: then its line from there goes on here. A line
    // that began 3 moves ago with depth 20 still looks 17 ahead from here. Of
    // all these lines, take the one that looks furthest.
    std::optional<Move> move;
    int furthest = 0;
    std::vector<Move> played;  // from the earlier position to here
    for (int node = current; node != -1; node = game.node(node).parent) {
        const auto known = liveScores.find(node);
        if (known != liveScores.end()) {
            const std::vector<Move>& best = known->second.score.best;
            const int ahead = known->second.depth - int(played.size());
            if (ahead > furthest && best.size() > played.size() && std::equal(played.begin(), played.end(), best.begin())) {
                move = best[played.size()];
                furthest = ahead;
            }
        }
        played.insert(played.begin(), game.node(node).move);
    }
    return move;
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
    // The line to step along: the one we are in, as long as it goes through
    // this move. But where it turns off into a variation, it's forgotten: back
    // where the variation began, forward goes on with the game, the main
    // continuation, like on the websites.
    const auto here = std::find(line.begin(), line.end(), node);
    const std::vector<int>& next = game.node(node).children;
    if (here == line.end() || (here + 1 != line.end() && !next.empty() && *(here + 1) != next[0])) line = game.line_through(node);
    board = game.board_at(node);

    boardWidget->set_position(board);
    movesWidget->set_current(node);
    fenBox->setText(QString::fromStdString(board.fen()));
    fenBox->setCursorPosition(0);  // show the beginning if it's too long to fit
    statusBar()->showMessage(describe(board));
    if (const std::optional<double> result = final_result(board)) {  // over: the result is the score
        liveScores[node] = { 1000, { *result, result_text(*result).toStdString(), {}, "" } };
        update_grades();
    }
    emptyMoves->setVisible(game.node(Game::ROOT).children.empty());
    const QString opening = QString::fromStdString(opening_of_game(board));
    openingLabel->setText(opening);
    openingLabel->setToolTip(opening);  // it may be cut off
    update_actions();
    show_players();
    show_verdict();
    planner->stop();  // a plan for the old position is of no use now
    show_plan();
    update_engine();
}

void MainWindow::make_plan() {
    tabs->setCurrentWidget(planPanel);
    planner->make(board);
    if (planner->recap(board)) show_plan();
}

void MainWindow::show_plan() {
    planPanel->set_side(board.side_to_move());
    const Recap* recap = planner->recap(board);
    const GamePlan* plan = planner->find(board);
    const Vision* vision = planner->vision(board);
    // The longer plan may be ready first: then the recap is still on its way.
    if (recap) {
        // Made for a move that the engine doesn't like best any more?
        const Move better = planner->better();
        const QString note = better.is_null() ? "" : "The engine likes " + QString::fromStdString(line_to_san(board, { better })) + " better now. Thinking it through again...";
        planPanel->show_recap(tell_recap(*recap, planner->balance(board), plan, planner->study(board), vision), !recap->over && !(recap->quiet ? plan != nullptr : vision != nullptr) && planner->running(), note);
    }
    else if (!planner->running()) planPanel->show_hint();
    show_labels();
}

void MainWindow::show_labels() {
    if (!labelsShown || tabs->currentWidget() != planPanel) { boardWidget->set_tags({}); return; }
    const GamePlan* plan = planner->find(board);
    if (const BoardStudy* study = plan ? planner->study(board) : nullptr) {
        // What the best move takes off is worth that much: "misplaced" would say the opposite.
        std::vector<BoardLabel> labels = study->labels;
        if (const Recap* recap = planner->recap(board); recap && !recap->line.empty())
            std::erase_if(labels, [&](const BoardLabel& l) {
                if (l.kind != BoardLabel::MISPLACED) return false;
                // The same if it's part of what the other side threatens.
                const bool threatens = std::any_of(recap->parts.begin(), recap->parts.end(), [&](const Recap::Part& p) { return p.kind == Recap::Part::THREAT && std::any_of(p.moves.begin(), p.moves.end(), [&](Move m) { return m.from() == l.square; }); });
                return threatens || recap->line[0].to() == l.square;
            });
        // The recap looked for longer whether taking a piece is a trap. If it is,
        // no sign may say that the piece can be won. (The text says why not.)
        if (const Recap* recap = planner->recap(board))
            std::erase_if(labels, [&](const BoardLabel& l) { return (recap->traps & square_bb(l.square)) && (l.kind == BoardLabel::HANGING || l.kind == BoardLabel::BADLY_GUARDED); });
        BoardStudy kept = *study;
        kept.labels = labels;
        GamePlan told = *plan;
        if (const Recap* recap = planner->recap(board); recap && !recap->line.empty()) told.line = recap->line;
        const std::vector<BoardLabel> drawn = tell_plan(told, nullptr, &kept).labels;
        boardWidget->set_tags(board_tags(study->start, labels, drawn, plan->side, board, &told));
        return;
    }
    const std::vector<BoardLabel> labels = board_labels(board);
    boardWidget->set_tags(board_tags(board, labels, main_labels(labels, 4), board.side_to_move(), board));
}

void MainWindow::set_labels_shown(bool shown) {
    labelsShown = shown;
    QSettings().setValue("labels", shown);
    planPanel->set_labels_on(shown);
    show_labels();
}

void MainWindow::update_actions() {
    const bool atStart = current == Game::ROOT, atEnd = current == line.back();
    backAction->setEnabled(!atStart);
    startAction->setEnabled(!atStart);
    // At the end of a variation the engine's line goes on. If it is still
    // thinking about its first answer, that comes in a moment.
    const bool engineGoesOn = atEnd && !game.in_main_line(current) && !final_result(board)
                              && (engineButton->isChecked() || next_engine_move());
    forwardAction->setEnabled(!atEnd || engineGoesOn);
    endAction->setEnabled(!atEnd);
    deleteAction->setEnabled(!atStart);
    mainLineAction->setEnabled(!game.in_main_line(current));
    reviewButton->setEnabled(!game.node(Game::ROOT).children.empty());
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

    accountName.clear();
    open_games(std::move(found), path);
    return true;
}

void MainWindow::open_games(std::vector<std::string> found, const QString& path) {
    games = std::move(found);
    filePath = path;
    gameEdited = losesText = false;
    setWindowModified(false);
    show_games();
    load_game(0);
    if (games.size() > 1) tabs->setCurrentIndex(2);  // the list of games
}

void MainWindow::load_account() {
    const std::optional<AccountChoice> choice = ask_for_account(this);
    if (!choice || !may_leave()) return;
    accountButton->setEnabled(false);
    const QString loading = QString("Loading the games of %1 from %2...").arg(choice->name, site_name(choice->site));
    gamesHint->setText(loading);
    gamesHint->show();
    statusBar()->showMessage(loading);
    tabs->setCurrentIndex(2);
    online->fetch(choice->site, choice->name, choice->count);
}

void MainWindow::account_loaded(const std::vector<std::string>& found) {
    accountButton->setEnabled(true);
    if (found.empty()) {
        gamesHint->setText("No games found.");
        statusBar()->showMessage("No games found");
        return;
    }
    // You may have started something else while they were coming.
    if (!may_leave()) return;
    open_account_games(found, online->name_fetched(), site_name(online->site_fetched()));
    statusBar()->showMessage(QString("%1 games of %2 from %3").arg(found.size()).arg(accountName, accountSite));
}

void MainWindow::open_account_games(std::vector<std::string> found, const QString& name, const QString& site) {
    accountName = name;
    accountSite = site;
    open_games(std::move(found), QString());
}

void MainWindow::show_games() {
    // Filling the list would look like choosing games, so no signals meanwhile.
    const QSignalBlocker quiet(gameList);
    gameList->clear();
    if (games.size() > 1)
        for (std::size_t i = 0; i < games.size(); ++i) gameList->addItem(game_row(read_pgn_tags(games[i]), int(i) + 1, accountName));
    gameList->setVisible(games.size() > 1);
    gamesHint->setVisible(games.size() <= 1);
    if (games.size() <= 1)
        gamesHint->setText("Open a file with several games (Ctrl+O), or load the games of a Chess.com or Lichess account. "
                           "Double-click a game to review it.");
    show_file_name();
    find_players();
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
    // The account's player at the bottom of the board, as on the websites.
    if (!accountName.isEmpty()) {
        const bool black = QString::fromStdString(game.tag("Black")).compare(accountName, Qt::CaseInsensitive) == 0;
        const bool white = QString::fromStdString(game.tag("White")).compare(accountName, Qt::CaseInsensitive) == 0;
        if ((black || white) && boardWidget->is_flipped() != black) flip_board();
    }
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
    if (load_text(text) == Loaded::NOTHING) {
        // Nothing to analyze was copied: the box in the Games tab shows how.
        tabs->setCurrentIndex(2);
        pasteBox->setFocus();
        pasteHint->setText(text.trimmed().isEmpty() ? "Nothing was copied. Copy a game's PGN, then paste it here."
                                                    : "What was copied isn't a game or a position. Paste a game's PGN here.");
    }
}

MainWindow::Loaded MainWindow::load_text(const QString& text) {
    Board start;
    if (start.set_fen(text.trimmed().toStdString())) {  // a position is fine too
        if (!may_leave()) return Loaded::STAYED;
        new_game(start);
        return Loaded::GAME;
    }
    // Is there a game in it at all? Asking to save the old one first would
    // be for nothing otherwise.
    QString lines = text;
    lines.remove('\r');
    const std::vector<std::string> found = split_pgn(lines.toStdString());
    const bool any = std::any_of(found.begin(), found.end(), [](const std::string& one) {
        const PgnGame read = read_pgn(one);
        return !read.game.tags().empty() || !read.game.node(Game::ROOT).children.empty();
    });
    if (!any) return Loaded::NOTHING;
    if (!may_leave()) return Loaded::STAYED;
    return open_text(text) ? Loaded::GAME : Loaded::NOTHING;
}

void MainWindow::load_pasted(bool andReview) {
    const QString text = pasteBox->toPlainText();
    if (text.trimmed().isEmpty()) {
        pasteHint->setText("First paste a game into the box (Ctrl+V).");
        pasteBox->setFocus();
        return;
    }
    switch (load_text(text)) {
    case Loaded::NOTHING:
        pasteHint->setText("That isn't a game (PGN) or a position (FEN).");
        return;
    case Loaded::STAYED:
        return;
    case Loaded::GAME:
        pasteBox->clear();
        pasteHint->clear();
        tabs->setCurrentIndex(0);  // the moves
        boardWidget->setFocus();
        if (andReview && game.node(Game::ROOT).children.size() > 0) review_game();
        return;
    }
}

bool MainWindow::may_leave() {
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
    if (!filePath.isEmpty()) setWindowTitle(QFileInfo(filePath).fileName() + "[*] - Chess analysis");
    else if (!accountName.isEmpty()) setWindowTitle(accountName + " on " + accountSite + "[*] - Chess analysis");
    else setWindowTitle("Chess analysis");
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
    tabs->setCurrentIndex(1);  // the Review tab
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
        PositionScore score{ expected_points(best), score_text(best).toStdString(), best.moves, line_to_san(position, { best.moves[0] }) };
        if (analysis.lines.size() > 1) score.secondPoints = expected_points(analysis.lines[1]);
        review.set_score(index, std::move(score));
    }
    reviewer->look_closer(review.take_doubtful());
    reviewer->look_closer(review.take_only_move_checks(), 2);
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
    // Work out the explanations of the moves worth explaining now, so they're
    // there when you step to them.
    for (int i = 1; i < review.size(); ++i) ask_explanations(review.at(i).node, review.grade(i), false);
    ask_quiet();
}

void MainWindow::clear_review() {
    reviewer->stop();
    explainer->forget_waiting();
    quietExplainer->forget_waiting();
    review = Review();
    show_review();
}

void MainWindow::show_review() {
    std::vector<ReviewGraph::Point> points(review.size());
    for (int i = 0; i < review.size(); ++i) {
        points[i].tip = verdict(review, i);
        points[i].grade = review.grade(i);
        if (!review.at(i).score) continue;
        points[i].points = review.at(i).score->points;
    }
    reviewGraph->set_points(std::move(points));

    update_grades();  // the icons in the list of moves

    for (int side = 0; side < 2; ++side) {
        const bool white = side == 0;
        const QString name = QString::fromStdString(game.tag(white ? "White" : "Black"));
        sideNames[side]->setText(name.isEmpty() || name.startsWith('?') ? (white ? "White" : "Black") : name);
        const std::optional<double> accuracy = review.accuracy(white);
        accuracyLabels[side]->setText(accuracy ? QString::number(*accuracy, 'f', 1) : QString(u"\u2013"));
        for (int g = 0; g < GRADES; ++g) {
            const int count = review.count(white, GRADE_ORDER[g]);
            countLabels[g][side]->setText(QString::number(count));
            // A count in the grade's color, if there is something to count.
            countLabels[g][side]->setStyleSheet(count ? QString("color: %1; font-weight: 700;").arg(grade_text_color(GRADE_ORDER[g]).name())
                                                      : QString());
        }
    }

    const bool there = review.size() > 0;
    reviewBody->setVisible(there);
    reviewGraph->setVisible(there);
    reviewHint->setVisible(!there);
    reviewButton->setText(reviewer->running() ? QString("Stop the review (%1%2 of %3)")
                                .arg(reviewer->looking_closer() ? "closer look: " : "").arg(reviewer->done()).arg(reviewer->of()) : "Review game");
    reviewButton->setShortcut(QKeySequence("R"));  // a new text takes the key away
    show_verdict();
}

void MainWindow::show_verdict() {
    const int i = review.index_of(current);
    reviewGraph->set_current(i);

    // What to say about the move on the board: the review's verdict if it has
    // this move, or else a quick one from the live engine.
    Grade grade = Grade::NONE;
    std::vector<Move> answer;  // the engine's line after the move
    double lost = 0;           // the points the move cost
    std::vector<Move> better;  // the review's best line instead of it
    QString head, more;
    Square square = NO_SQUARE;
    if (i == 0) {
        head = "The start";
        more = details(nullptr, review.at(0), grade);
    } else if (i > 0) {
        grade = review.grade(i);
        if (review.at(i).score) answer = review.at(i).score->best;
        lost = lost_points(review.at(i - 1), review.at(i));
        if (!reviewer->running() && review.at(i - 1).score) better = review.at(i - 1).score->best;
        head = headline(review.at(i), grade);
        more = details(&review.at(i - 1), review.at(i), grade);
        square = review.at(i).played.to();
    } else if (const auto quick = quick_look(current)) {
        grade = grade_move(quick->first, quick->second);
        if (quick->second.score) answer = quick->second.score->best;
        lost = lost_points(quick->first, quick->second);
        head = headline(quick->second, grade);
        more = details(&quick->first, quick->second, grade);
        square = quick->second.played.to();
    } else if (current != Game::ROOT && engineButton->isChecked()) {
        // The engine is looking: there will be something to say in a moment.
        head = QString::fromStdString(line_to_san(game.board_at(game.node(current).parent), { game.node(current).move }));
        more = QString(u"Looking at it\u2026");
    }

    // This runs at every step and every time the engine says something new,
    // so only what changed is set: a new style sheet makes Qt work out the
    // label's look and size again, and the icon is drawn afresh.
    if (gradeIcon->property("grade").toInt() != int(grade)) {
        gradeIcon->setProperty("grade", int(grade));
        gradeIcon->setPixmap(grade == Grade::NONE ? QPixmap() : grade_pixmap(grade, 30, this));
    }
    gradeIcon->setVisible(grade != Grade::NONE);
    if (gradeLabel->text() != head) cardScroll->verticalScrollBar()->setValue(0);  // another move: from the top
    gradeLabel->setText(head);
    // In the grade's color; without a grade, in the normal text color.
    const QString color = grade == Grade::NONE ? QString() : QString("color: %1; ").arg(grade_text_color(grade).name());
    const QString style = color + "font-weight: 700; font-size: 11pt;";
    if (gradeLabel->styleSheet() != style) gradeLabel->setStyleSheet(style);
    verdictLabel->setText(more);
    verdictLabel->setVisible(!more.isEmpty());
    show_explanation(i > 0 || grade != Grade::NONE ? current : Game::ROOT, grade, answer, lost, better);
    reviewCard->setVisible(!head.isEmpty());
    show_review_part();
    // And on the board, in the corner of the square the piece went to.
    boardWidget->set_badge(grade == Grade::NONE ? NO_SQUARE : square, grade);
}

void MainWindow::show_review_part() {
    const bool onGames = tabs->currentIndex() == 2, onPlan = tabs->currentWidget() == planPanel || tabs->currentWidget() == habitPanel;
    cardScroll->setVisible(!reviewCard->isHidden());
    reviewPart->setVisible(!onGames && !onPlan && (!cardScroll->isHidden() || !reviewGraph->isHidden()));
    // The plan needs the room too. (The File menu has both of these.)
    startButton->setVisible(!onPlan);
    setupButton->setVisible(!onPlan);
    reviewButton->setVisible(!onPlan || reviewer->running());  // (it says how far the review is)
}

namespace {

bool is_bad(Grade grade) { return grade == Grade::INACCURACY || grade == Grade::MISTAKE || grade == Grade::BLUNDER; }
// Moves that are likely to be a tactic of their own, worth a look at what they do.
bool is_strong(Grade grade) { return grade == Grade::BRILLIANT || grade == Grade::GREAT || grade == Grade::BEST; }

// Sets a label's text and shows it if there is one. (Only if it changed:
// this runs at every step.)
void set_shown(QLabel* label, const QString& text) {
    if (label->text() != text) label->setText(text);
    label->setVisible(!text.isEmpty());
}

}  // namespace

void MainWindow::ask_explanations(int node, Grade grade, bool urgent) {
    if (node == Game::ROOT || !(is_bad(grade) || is_strong(grade))) return;
    const GameNode& move = game.node(node);
    // After a mistake: what the opponent can do now. The mistake is the move
    // before the winning line, like the move that sets up a puzzle.
    if (is_bad(grade)) explainer->find(game.board_at(move.parent), {move.move}, urgent);
    // What the best move here does: then the opponent's move before it is
    // the one that sets it up.
    if (move.parent != Game::ROOT) {
        const GameNode& previous = game.node(move.parent);
        explainer->find(game.board_at(previous.parent), {previous.move}, urgent);
    }
}

bool MainWindow::is_quiet_mistake(int node, Grade grade) {
    if (node == Game::ROOT || !is_bad(grade)) return false;
    const GameNode& move = game.node(node);
    const Explainer::Result* after = explainer->find(game.board_at(move.parent), {move.move}, false);
    if (!after || !after->story.empty()) return false;
    if (move.parent == Game::ROOT) return true;
    const GameNode& previous = game.node(move.parent);
    const Explainer::Result* instead = explainer->find(game.board_at(previous.parent), {previous.move}, false);
    return instead && instead->story.empty();
}

void MainWindow::ask_quiet() {
    if (reviewer->running()) return;  // the grades can still change
    for (int i = 1; i < review.size(); ++i) {
        const int node = review.at(i).node;
        const double lost = lost_points(review.at(i - 1), review.at(i));
        if (lost >= QuietMistake::LEAST_LOST && is_quiet_mistake(node, review.grade(i)))
            quietExplainer->find(game.board_at(game.node(node).parent), game.node(node).move, lost, false);
    }
}

void MainWindow::show_explanation(int node, Grade grade, const std::vector<Move>& answer, double lost, const std::vector<Move>& better) {
    QString punish, best, why;
    bool cause = false;    // it is told already what is wrong with the move
    punishMoves = {};
    bestMoves = {};
    if (node != Game::ROOT && (is_bad(grade) || is_strong(grade))) {
        ask_explanations(node, grade, true);  // the move on the board goes first
        const GameNode& move = game.node(node);
        const Board before = game.board_at(move.parent);
        const bool white = before.side_to_move() == WHITE;
        const std::string mover = white ? "White" : "Black", opponent = white ? "Black" : "White";
        if (is_bad(grade)) {
            if (const Explainer::Result* r = explainer->find(before, {move.move}, true)) {
                // The story, or if the line wins nothing yet (as far as it is
                // clear-cut), just the move that stands out.
                if (!r->story.empty()) {
                    cause = true;
                    punish = QString::fromStdString(r->story.sentence(opponent));
                    punishMoves = {node, std::vector<Move>(r->line.begin() + 1, r->line.end())};
                } else if (!answer.empty()) {
                    // No clear-cut win to tell about (or two good ways): then
                    // at least the engine's answer, and its line to click through.
                    const Board after = game.board_at(node);
                    punish = QString::fromStdString(opponent + "'s best answer is " + line_to_san(after, {answer[0]}) + ".");
                    punishMoves = {node, answer};
                }
            } else {
                punish = QString(u"Looking for what it allows\u2026");
            }
        }
        if (move.parent != Game::ROOT) {
            const GameNode& previous = game.node(move.parent);
            if (const Explainer::Result* r = explainer->find(game.board_at(previous.parent), {previous.move}, true)) {
                // After a mistake: what the best move would have done. After a
                // strong move: what it does, if it's the move the line begins with.
                const bool played = r->line.size() > 1 && r->line[1] == move.move;
                if (!r->story.empty() && played != is_bad(grade)) {
                    best = QString::fromStdString(r->story.sentence(mover));
                    if (!played) best = "Instead, " + best;
                    bestMoves = {move.parent, std::vector<Move>(r->line.begin() + 1, r->line.end())};
                }
            }
        }
    }
    const bool tactic = !best.isEmpty();  // that says what the best move does
    // No tactic on either side: then the reason is in the plans.
    if (lost >= QuietMistake::LEAST_LOST && is_quiet_mistake(node, grade)) {
        const GameNode& move = game.node(node);
        const QuietExplainer::Result* r = quietExplainer->find(game.board_at(move.parent), move.move, lost, true);
        if (r && !r->text.empty()) {
            cause = true;
            // It takes the place of the bare best answer, which says less.
            punish.clear();
            punishMoves = {};
            (r->missed ? best : punish) = QString::fromStdString(r->text);
            (r->missed ? bestMoves : punishMoves) = {r->missed ? move.parent : node, r->line};
        } else if (!r && !quietExplainer->gave_up()) {
            best = QString(u"No tactic here. Comparing the plans to see why\u2026");
        }
    }
    // What the best move is for, and if nothing else told it, what is wrong
    // with the one that was played.
    bool wanted = false;
    if (node != Game::ROOT && !better.empty() && !tactic && (is_bad(grade) || is_strong(grade))) {
        const GameNode& move = game.node(node);
        const Board before = game.board_at(move.parent);
        // (A strong move that isn't the engine's first choice: then its own line isn't known.)
        if (is_bad(grade) != (better[0] == move.move)) {
            wanted = true;
            const Commentary* c = moveExplainer->find(before, better, move.move);
            if (c) why = QString::fromStdString(short_reasons(*c, is_bad(grade), !cause));
            else if (!moveExplainer->gave_up() && is_bad(grade)) why = QString(u"Working out why %1 is better\u2026").arg(QString::fromStdString(line_to_san(before, {better[0]})));
        }
    }
    if (!wanted) moveExplainer->stop();
    set_shown(whyLabel, why);
    set_shown(punishLabel, punish);
    set_shown(bestLabel, best);
    // The lines, from the move the story starts with.
    const auto line_text = [&](const ShownLine& shown) {
        return shown.moves.empty() ? QString() : QString::fromStdString(line_to_san(game.board_at(shown.from), shown.moves));
    };
    set_shown(punishLine, line_text(punishMoves));
    set_shown(bestLine, line_text(bestMoves));
}

std::optional<std::pair<ReviewedPosition, ReviewedPosition>> MainWindow::quick_look(int node) {
    if (node == Game::ROOT) return std::nullopt;
    const int parent = game.node(node).parent;
    const auto before = liveScores.find(parent), after = liveScores.find(node);
    // A look too short can be far off: the grade waits for a few moves of depth.
    constexpr int ENOUGH = 10;
    if (before == liveScores.end() || after == liveScores.end() || before->second.depth < ENOUGH || after->second.depth < ENOUGH)
        return std::nullopt;

    // What the board says about the move, worked out once per move.
    auto described = describedMoves.find(node);
    if (described == describedMoves.end()) {
        // A book move only if every move before it was one too.
        bool inBook = true;
        for (int at : game.path_to(parent))
            if (at != Game::ROOT) inBook = inBook && !opening_at(game.board_at(at)).empty();
        Board position = game.board_at(parent);
        described = describedMoves.emplace(node, describe_move(position, game.node(node).move, inBook)).first;
    }
    ReviewedPosition first, second = described->second;
    first.score = before->second.score;
    second.score = after->second.score;
    second.node = node;
    return std::make_pair(first, second);
}

void MainWindow::update_grades() {
    // The review's grades, but only once it is done, because the whole list
    // is written again for them. And quick ones for the other moves.
    std::unordered_map<int, Grade> grades;
    if (!reviewer->running())
        for (int i = 1; i < review.size(); ++i) grades[review.at(i).node] = review.grade(i);
    for (const auto& [node, live] : liveScores) {
        if (review.index_of(node) >= 0) continue;
        if (const auto quick = quick_look(node)) grades[node] = grade_move(quick->first, quick->second);
    }
    movesWidget->set_grades(grades);
}

// ---------------------------------------------------------------------------
// Habits
//
// The studier works through the games of the list in the background, the book
// keeps what it finds, and habits.h makes a report of it.
// ---------------------------------------------------------------------------

namespace {
bool same_name(const std::string& a, const QString& b) { return QString::fromStdString(a).compare(b, Qt::CaseInsensitive) == 0; }
// A game this short has hardly anything to study: ten moves each.
constexpr int SHORTEST = 20;
}  // namespace

void MainWindow::find_players() {
    std::map<QString, std::pair<int, QString>> count;  // by the name in small letters: how often, and as it's written
    if (games.size() > 1)
        for (const std::string& text : games) {
            const Game tags = read_pgn_tags(text);
            for (const char* side : { "White", "Black" }) {
                const QString name = QString::fromStdString(tags.tag(side));
                if (name.isEmpty() || name.startsWith('?')) continue;
                auto& [times, written] = count[name.toLower()];
                if (++times == 1) written = name;
            }
        }
    std::vector<std::pair<int, QString>> often;
    for (const auto& [name, seen] : count) if (seen.first > 1) often.push_back({ -seen.first, seen.second });
    std::sort(often.begin(), often.end());
    // The account's player, then who played most of these games, and then who
    // was studied before.
    QStringList players;
    const auto add = [&](const QString& name) { if (!name.isEmpty() && !players.contains(name, Qt::CaseInsensitive)) players << name; };
    if (count.size() > 0) add(accountName);
    for (std::size_t i = 0; i < often.size() && i < 10; ++i) add(often[i].second);
    for (const StudiedGame& studied : habitBook.games()) add(QString::fromStdString(studied.player()));
    habitPanel->set_players(players);
}

std::vector<std::pair<Game, bool>> MainWindow::games_to_study() const {
    std::vector<std::pair<Game, bool>> found;
    const QString player = habitPanel->player();
    if (player.isEmpty() || games.size() < 2) return found;
    int seen = 0;
    for (const std::string& text : games) {
        const Game tags = read_pgn_tags(text);
        const bool white = same_name(tags.tag("White"), player), black = same_name(tags.tag("Black"), player);
        if (white == black) continue;
        if (++seen > MOST_GAMES) break;  // an account's games come newest first
        Game one = read_pgn(text).game;
        if (int(one.line_through(Game::ROOT).size()) <= SHORTEST || habitBook.has(study_key(one, white))) continue;
        found.push_back({ std::move(one), white });
    }
    return found;
}

void MainWindow::show_habits() {
    if (tabs->currentWidget() != habitPanel || studier->running()) return;  // when it's looked at
    const QString player = habitPanel->player();
    const int waiting = int(games_to_study().size());
    habitPanel->show_waiting(waiting);
    habitGames.clear();
    for (const StudiedGame& studied : habitBook.games()) if (same_name(studied.player(), player)) habitGames.push_back(studied);
    habitPanel->show_status(player.isEmpty() ? "First load your games in the Games tab: from Chess.com or Lichess, or a file with several games."
                                             : QString());
    habitPanel->show_report(player.isEmpty() ? HabitReport() : habit_report(habitGames));
}

void MainWindow::study_games() {
    if (studier->running()) {
        studier->stop();  // what is done is kept
        show_habits();
        return;
    }
    studier->start(games_to_study());
    if (studier->running()) habitPanel->show_working(studier->done(), studier->of(), 0);
}

void MainWindow::open_example(int index, int ply) {
    if (index < 0 || index >= int(habitGames.size())) return;
    const StudiedGame wanted = habitGames[index];
    const std::string key = wanted.key();
    if (study_key(game, wanted.playerWhite) != key) {
        // Is it in the list? Names first, that's quicker than reading the moves.
        int found = -1;
        for (int i = 0; i < int(games.size()) && found < 0; ++i) {
            const Game tags = read_pgn_tags(games[i]);
            if (tags.tag("White") == wanted.white && tags.tag("Black") == wanted.black && study_key(read_pgn(games[i]).game, wanted.playerWhite) == key) found = i;
        }
        if (found >= 0) choose_game(found);
        else {
            // It was studied some other time. Then it's opened on its own.
            if (!may_leave()) return;
            Game old(wanted.start);
            old.set_tag("White", wanted.white);
            old.set_tag("Black", wanted.black);
            old.set_tag("Date", wanted.date);
            old.set_tag("Result", wanted.result);
            int at = Game::ROOT;
            for (Move m : wanted.moves) at = old.add_move(at, m);
            accountName.clear();
            open_games({ write_pgn(old) }, QString());
        }
    }
    if (boardWidget->is_flipped() == wanted.playerWhite) flip_board();
    const std::vector<int> moves = game.line_through(Game::ROOT);
    if (ply < int(moves.size())) go_to(moves[ply]);
    // What the opponent can do now, as an arrow.
    for (const StudiedMistake& m : wanted.mistakes)
        if (m.ply + 1 == ply && !m.line.empty()) boardWidget->set_marks(square_bb(m.line[0].to()), { m.line[0] });
}

// ---------------------------------------------------------------------------
// The engine
// ---------------------------------------------------------------------------

void MainWindow::update_engine() {
    linesTimer->stop();  // what is waiting to be shown is about the old position
    const std::optional<double> result = final_result(board);
    if (engineButton->isChecked() && !result) {
        // The bar and the rows keep showing the last position's until the
        // first answer comes, a moment later. Clearing them would flicker.
        engine->analyze(board);
        return;
    }
    engine->stop();
    engineArrows.clear();
    boardWidget->set_arrows({});
    clear_lines();
    depthLabel->clear();
    if (result) evalBar->show_result(*result);
    else evalBar->clear();
}

void MainWindow::show_analysis(const Analysis& a) {
    const AnalysisLine& best = a.lines[0];

    // Remembered for the quick grades: what the engine thinks of this position.
    // (It answers several times per depth. The grades are worked out again
    // only when something they depend on changed.)
    LiveScore& live = liveScores[current];
    if (best.depth >= live.depth) {
        PositionScore score{ expected_points(best), score_text(best).toStdString(), best.moves, line_to_san(board, { best.moves[0] }) };
        if (a.lines.size() > 1) score.secondPoints = expected_points(a.lines[1]);
        const bool news = best.depth > live.depth || score.text != live.score.text || score.bestText != live.score.bestText;
        live = { best.depth, std::move(score) };
        if (news) {
            update_grades();
            show_verdict();
        }
    }

    planner->hear(board, a);  // a plan has to be about the same move

    waitingLines = a;
    waitingLinesAt = current;
    if (linesTimer->isActive()) return;  // it will show this one
    const qint64 since = linesShown.isValid() ? linesShown.elapsed() : LINES_EVERY;
    if (since >= LINES_EVERY) show_lines();
    else linesTimer->start(int(LINES_EVERY - since));
}

void MainWindow::show_lines() {
    if (waitingLinesAt != current) return;  // never, as update_engine stops the timer, but to be sure
    linesShown.start();
    const Analysis& a = waitingLines;
    const AnalysisLine& best = a.lines[0];
    evalBar->show_score(best);
    depthLabel->setText(QString(u"Depth %1 \u00B7 %2M/s")
                            .arg(best.depth).arg(double(a.nodesPerSecond) / 1e6, 0, 'f', 1));

    std::vector<Move> arrows;
    const int count = std::min(int(a.lines.size()), MAX_LINES);
    engineLines.assign(count, {});
    engineLinesAt = current;
    for (int i = 0; i < count; ++i) {
        const AnalysisLine& next = a.lines[i];
        scoreLabels[i]->setText(score_text(next));
        set_chip(scoreLabels[i], next.score > 0 || (!next.mate && next.score == 0) ? "white" : "black");
        moveLabels[i]->setText(QString::fromStdString(line_to_san(board, next.moves)));
        engineLines[i] = next.moves;
        // An arrow says "this is a good move", so only draw it for moves that
        // are nearly as good as the best: at most 0.05 points worse, which is
        // about half a pawn in an even game.
        if (std::abs(expected_points(next) - expected_points(best)) <= 0.05) arrows.push_back(next.moves[0]);
    }
    clear_lines(count);  // the position may have fewer moves than there are rows
    engineArrows = arrows;
    boardWidget->set_arrows(arrowsShown ? arrows : std::vector<Move>());
}

void MainWindow::show_arrows(bool shown) {
    arrowsShown = shown;
    QSettings().setValue("arrows", shown);
    // The button and the menu say the same. (setChecked would call this
    // again; the blockers keep them quiet meanwhile.)
    const QSignalBlocker quietButton(arrowsButton), quietAction(arrowsAction);
    arrowsButton->setChecked(shown);
    arrowsAction->setChecked(shown);
    boardWidget->set_arrows(shown ? engineArrows : std::vector<Move>());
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

void MainWindow::play_line(int row, int count) {
    // Only the lines about the position on the board: right after a move the
    // rows still show the old position's for a moment.
    if (engineLinesAt != current || row >= int(engineLines.size())) return;
    play_moves(current, engineLines[row], count);
}

void MainWindow::play_moves(int from, const std::vector<Move>& moves, int count) {
    Board position = game.board_at(from);
    int at = from;
    bool added = false;
    for (int k = 0; k < std::min(count, int(moves.size())); ++k) {
        MoveList legal;
        generate_legal_moves(position, legal);
        if (std::find(legal.begin(), legal.end(), moves[k]) == legal.end()) break;  // never, but to be sure
        const std::size_t known = game.node(at).children.size();
        const int next = game.add_move(at, moves[k]);  // goes along the moves the game has, adds the others
        added = added || game.node(at).children.size() > known;
        at = next;
        position.make_move(moves[k]);
    }
    if (added) game_changed();
    go_to(at);
    boardWidget->setFocus();
}

void MainWindow::clear_lines(int first) {
    if (first < int(engineLines.size())) engineLines.resize(first);
    for (int i = first; i < MAX_LINES; ++i) {
        scoreLabels[i]->clear();
        set_chip(scoreLabels[i], "");
        moveLabels[i]->clear();
    }
}

void MainWindow::engine_failed(const QString& reason) {
    engineButton->setChecked(false);  // pressing it again starts a new one
    moveLabels[0]->setText(reason);
}
