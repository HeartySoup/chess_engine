// Tests for the app (gui/): clicks and drags pieces in the real window and
// checks the position that comes out. The window is never shown, and your own
// mouse isn't touched: the test hands the mouse events to the board itself.
// It runs the real engine too, so engine.exe must be next to this program.
//
//   test_gui [folder]     with a folder, it also saves pictures of the window there
//   test_gui --online [folder]     only fetches games from Chess.com and Lichess,
//                         over the internet, from public accounts

#include <QRegularExpression>
#include <QAction>
#include <QClipboard>
#include <QKeyEvent>
#include <QPlainTextEdit>
#include <QTabWidget>
#include <QTabBar>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QApplication>
#include <QContextMenuEvent>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QNetworkProxy>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextFragment>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <cstdlib>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <unordered_map>
#include <utility>

#include "account_dialog.h"
#include "bitboard.h"
#include "board_widget.h"
#include "engine.h"
#include "eval_bar.h"
#include "looks.h"
#include "main_window.h"
#include "movegen.h"
#include "moves_widget.h"
#include "notation.h"
#include "online.h"
#include "pgn.h"
#include "review_graph.h"
#include "cards.h"
#include "habit_panel.h"
#include "studier.h"
#include "plan_panel.h"
#include "planner.h"
#include "move_explainer.h"
#include "quiet_explainer.h"
#include "reviewer.h"
#include "setup_dialog.h"

static int failures = 0;
#define CHECK(x) \
    do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)
#define CHECK_FEN(expected) \
    do { if (ui.fen() != (expected)) { \
        std::printf("FAIL line %d: the position is %s\n", __LINE__, ui.fen().c_str()); ++failures; } } while (0)

// Lets the window and the engine work until done() is true. False if that
// takes longer than timeoutMs.
template <typename Condition>
static bool wait_until(Condition done, int timeoutMs = 20000) {
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
        if (timer.elapsed() > timeoutMs) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return true;
}
// "White - Black, Result" of a PGN text.
static std::string game_title_line(const std::string& text) {
    const Game game = read_pgn_tags(text);
    return game.tag("White") + " - " + game.tag("Black") + ", " + game.tag("Result") + ", " + game.tag("Date");
}

// Keeps menus and questions off your screen too, just before they would appear.
struct Hider : QObject {
    bool eventFilter(QObject* object, QEvent* event) override {
        auto* widget = event->type() == QEvent::Polish ? qobject_cast<QWidget*>(object) : nullptr;
        if (widget && widget->isWindow()) widget->setAttribute(Qt::WA_DontShowOnScreen);
        return false;
    }
};
// Presses this button in the question that the next line of the test makes the window ask.
static int questions = 0;
static void answer_next(QMessageBox::StandardButton button) {
    QTimer::singleShot(0, [button] {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) { ++questions; box->button(button)->click(); }
    });
}

static void run_for(int ms) { wait_until([] { return false; }, ms); }

// The window, and hands to use it with.
struct Ui {
    MainWindow window;
    Engine* engine = window.findChild<Engine*>();
    EvalBar* bar = window.findChild<EvalBar*>();
    BoardWidget* board = window.findChild<BoardWidget*>();
    MovesWidget* moves = window.findChild<MovesWidget*>();
    QListWidget* games = window.findChild<QListWidget*>();
    QLineEdit* fenBox = window.findChild<QLineEdit*>("fen");
    bool flipped = false;
    QString folder;

    int answers = 0;         // how many times the engine reported something
    bool staleAnswer = false;  // one was about another position than the one shown
    Analysis last;
    bool badLines = false;  // lines that aren't all different moves, or not best first

    explicit Ui(const QString& engineProgram) : window(engineProgram) {
        QObject::connect(engine, &Engine::analysis_ready, &window, [this](const Analysis& a) {
            ++answers;
            last = a;
            // In the test below the side to move always has a mate in 1.
            const bool white = fen().find(" w ") != std::string::npos;
            const AnalysisLine& best = a.lines[0];
            if (best.mate && std::abs(best.score) == 1 && (best.score > 0) != white) staleAnswer = true;
            for (std::size_t i = 1; i < a.lines.size(); ++i) {
                for (std::size_t j = 0; j < i; ++j)
                    if (a.lines[i].depth == a.lines[j].depth && a.lines[i].moves[0] == a.lines[j].moves[0]) badLines = true;
                if (a.lines[i].depth != a.lines[0].depth || a.lines[i].mate || a.lines[i - 1].mate) continue;
                if (white ? a.lines[i].score > a.lines[i - 1].score : a.lines[i].score < a.lines[i - 1].score) badLines = true;
            }
        });
        window.setAttribute(Qt::WA_DontShowOnScreen);  // everything but the last step of showing it
        window.show();
    }

    // The middle of a square, worked out here rather than asked from the
    // widget, so that a mistake there shows up.
    QPointF center(const char* name) const {
        const Square s = square_from_string(name);
        const int size = std::min(board->width(), board->height()) / 8;
        const int column = flipped ? 7 - file_of(s) : file_of(s), row = flipped ? rank_of(s) : 7 - rank_of(s);
        return { (board->width() - 8 * size) / 2 + (column + 0.5) * size,
                 (board->height() - 8 * size) / 2 + (row + 0.5) * size };
    }
    void mouse(QEvent::Type type, QPointF at, Qt::MouseButton button = Qt::LeftButton) {
        const bool move = type == QEvent::MouseMove;
        QMouseEvent event(type, at, board->mapToGlobal(at), move ? Qt::NoButton : button,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : button, Qt::NoModifier);
        QCoreApplication::sendEvent(board, &event);
    }
    void press(QPointF at) { mouse(QEvent::MouseButtonPress, at); }
    void move(QPointF at) { mouse(QEvent::MouseMove, at); }
    void release(QPointF at) { mouse(QEvent::MouseButtonRelease, at); }
    void click(const char* square) { press(center(square)); release(center(square)); }
    void drag(const char* from, const char* to) {
        press(center(from));
        move((center(from) + center(to)) / 2);
        move(center(to));
        release(center(to));
    }
    void drag_to_point(const char* from, QPointF to) { press(center(from)); move(to); release(to); }

    QPushButton* button(const char* text) {
        for (QPushButton* b : window.findChildren<QPushButton*>())
            if (b->text() == text || b->toolTip() == text) return b;  // a button with a picture has only a tip
        std::printf("FAIL no button \"%s\"\n", text);
        std::exit(1);
    }
    QAction* action(const char* text) {
        for (QAction* a : window.findChildren<QAction*>())
            if (a->text().remove('&') == text) return a;
        std::printf("FAIL no action \"%s\"\n", text);
        std::exit(1);
    }
    void back(int times = 1) { while (times-- > 0) action("Back")->trigger(); }
    void forward(int times = 1) { while (times-- > 0) action("Forward")->trigger(); }
    // The move list as plain text, one line per paragraph.
    std::string move_text() const { return moves->text().toStdString(); }
    void click_move(int node, Qt::MouseButton button = Qt::LeftButton) {
        const QPointF at = moves->move_rect(node).center();
        QMouseEvent press(QEvent::MouseButtonPress, at, moves->viewport()->mapToGlobal(at), button, button, Qt::NoModifier);
        QCoreApplication::sendEvent(moves->viewport(), &press);
    }
    void load(const char* fen) { fenBox->setText(fen); button("Show")->click(); }
    std::string fen() const { return fenBox->text().toStdString(); }
    std::string status() const { return window.statusBar()->currentMessage().toStdString(); }
    // Is this text somewhere in the window's labels?
    bool shows(const char* text) const {
        for (const QLabel* label : window.findChildren<QLabel*>())
            if (label->text().contains(text)) return true;
        return false;
    }
    // What the label with this name says.
    QString label_text(const char* name) const { return window.findChild<QLabel*>(name)->text(); }
    // How many of the engine's rows have something in them.
    int rows_used() const {
        int used = 0;
        for (const QLabel* label : window.findChildren<QLabel*>())
            used += label->isVisible() && (label->text().startsWith("+") || label->text().startsWith("-") || label->text().startsWith("#"));
        return used;
    }
    // Waits for an answer about the position as it is now, and for the
    // window to show it: it shows the engine's answers at most every 100 ms.
    bool wait_for_depth(int depth) {
        last = {};
        const bool answered = wait_until([&] { return !last.lines.empty() && last.lines.back().depth >= depth; });
        run_for(150);
        return answered;
    }
    const AnalysisLine& best() const { return last.lines.at(0); }
    void picture(const char* name) {
        if (!folder.isEmpty()) window.grab().save(folder + "/" + name + ".png");
    }
};

// Fetches real games from both sites, with the app's own code. Not part of
// the normal test: it needs the internet, and the games change every day.
static int online_test(const QString& engineProgram, const QString& folder) {
    OnlineGames online;
    std::vector<std::string> games;
    QString error;
    bool done = false;
    QObject::connect(&online, &OnlineGames::games_ready, [&](const std::vector<std::string>& found) { games = found; done = true; });
    QObject::connect(&online, &OnlineGames::failed, [&](const QString& reason) { error = reason; done = true; });
    const auto fetch = [&](Site site, const char* name, int count) {
        games.clear(); error.clear(); done = false;
        QElapsedTimer timer; timer.start();
        online.fetch(site, name, count);
        CHECK(wait_until([&] { return done; }, 60000));
        std::printf("%s %s: %d games in %lld ms%s\n", site_name(site).toUtf8().constData(), name, int(games.size()),
                    (long long)timer.elapsed(), error.isEmpty() ? "" : (", " + error).toUtf8().constData());
    };
    const auto check_games = [&](const char* name) {
        for (const std::string& text : games) {
            const PgnGame read = read_pgn(text);
            CHECK(read.error.empty());
            CHECK(!read.game.node(Game::ROOT).children.empty() || text.find("\n1. ") == std::string::npos);  // it has moves, unless someone resigned before the first
            const std::string white = read.game.tag("White"), black = read.game.tag("Black");
            CHECK(QString::fromStdString(white).compare(name, Qt::CaseInsensitive) == 0 || QString::fromStdString(black).compare(name, Qt::CaseInsensitive) == 0);
        }
        if (!games.empty()) std::printf("  newest: %s\n", game_title_line(games[0]).c_str());
    };
    fetch(Site::CHESS_COM, "hikaru", 30); CHECK(error.isEmpty()); CHECK(games.size() == 30); check_games("hikaru");
    fetch(Site::LICHESS, "thibault", 10); CHECK(error.isEmpty()); CHECK(games.size() == 10); check_games("thibault");
    fetch(Site::CHESS_COM, "zz_no_such_player_zz9", 5); CHECK(error.contains("has no player"));
    fetch(Site::LICHESS, "zz_no_such_player_zz9", 5); CHECK(error.contains("has no player"));
    // As the program starts: the games of the account asked for last time.
    QSettings().setValue("account/site", 0); QSettings().setValue("account/name0", "Hikaru"); QSettings().setValue("account/count", 0);
    Ui ui(engineProgram);
    ui.folder = folder;
    QElapsedTimer timer; timer.start();
    ui.window.load_last_account(); ui.picture("start_loading");
    CHECK(wait_until([&] { return ui.games->count() == 20; }, 60000));
    std::printf("at the start: %d games in %lld ms, \"%s\"\n", ui.games->count(), (long long)timer.elapsed(), ui.status().c_str());
    CHECK(ui.games->isVisible()); CHECK(ui.window.windowTitle() == "Hikaru on Chess.com[*] - Chess analysis"); CHECK(!ui.move_text().empty());
    run_for(500); ui.picture("start_loaded");
    // And the Refresh button. (A game may have ended since.)
    ui.games->setCurrentRow(3); timer.restart();
    ui.button("Refresh")->click(); CHECK(wait_until([&] { return ui.button("Refresh")->isEnabled(); }, 60000));
    std::printf("refresh: %d games after %lld ms, \"%s\"\n", ui.games->count(), (long long)timer.elapsed(), ui.status().c_str());
    CHECK(QString::fromStdString(ui.status()).contains(QRegularExpression("^(No|\\d+) new games? of Hikaru")));
    if (ui.status().starts_with("No")) CHECK(ui.games->count() == 20 && ui.games->currentRow() == 3);
    run_for(300); ui.picture("refreshed");
    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}

// What a label with <b> and <br> in it says.
static QString plain_text(const QString& html) { QTextDocument d; d.setHtml(html); return d.toPlainText().replace('\n', ' ').replace(QChar(0xa0), ' '); }

// The Plan tab. Also on its own: test_gui --plan [folder for pictures]
// It takes minutes, so it has two halves (--plan1, --plan2) that can run at the
// same time.
static void plan_test(Ui& ui, bool first = true, bool second = true) {
    auto* planner = ui.window.findChild<Planner*>();
    auto* tabs = ui.window.findChild<QTabWidget*>();
    const auto parts = [&] {
        std::vector<QLabel*> found;
        for (QLabel* l : ui.window.findChildren<QLabel*>()) if (!l->isHidden() && (l->objectName() == "planPart" || l->objectName() == "planLink")) found.push_back(l);
        return found;
    };
    // What is under a heading: the labels come in the order they are shown.
    const auto under = [&](const QString& heading) {
        std::vector<QLabel*> found;
        bool in = false;
        for (QLabel* l : ui.window.findChild<PlanPanel*>()->findChildren<QLabel*>()) {
            if (l->isHidden()) continue;
            // (The best move has the title for a heading.)
            if (l->objectName() == "planHeading" || l->objectName() == "planHeadline") in = l->objectName() == "planHeadline" ? QString(heading) == "The best move now" : l->text() == heading;
            else if (in && (l->objectName() == "planPart" || l->objectName() == "planLink")) found.push_back(l);
        }
        return found;
    };
    const auto part = [&](const char* heading) -> QLabel* { const auto all = under(heading); return all.empty() ? nullptr : all[0]; };
    const auto says = [&](const char* heading, const char* text) {
        const auto all = under(heading);
        return std::any_of(all.begin(), all.end(), [&](QLabel* l) { return plain_text(l->text()).contains(text); });
    };
    const auto stands = [&](const char* text) {
        for (QLabel* l : ui.window.findChildren<QLabel*>("planKind")) if (!l->isHidden()) return l->text().contains(text);
        return false;
    };
    const auto w_text = [&](const char* name) {
        for (QLabel* l : tabs->currentWidget()->findChildren<QLabel*>(name)) if (l->isVisible()) return l->text();
        return QString();
    };
    const auto headline = [&] {
        for (QLabel* l : ui.window.findChildren<QLabel*>("planHeadline")) if (!l->isHidden()) return l->text();
        return QString();
    };
    const auto press = [](QWidget* w, QPointF at) {
        QMouseEvent event(QEvent::MouseButtonPress, at, w->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(w, &event);
        QCoreApplication::processEvents();
    };
    const auto point = [](QWidget* w, bool on) {
        if (on) { QEnterEvent in(QPointF(3, 3), QPointF(3, 3), QPointF(3, 3)); QCoreApplication::sendEvent(w, &in); }
        else { QEvent out(QEvent::Leave); QCoreApplication::sendEvent(w, &out); }
    };
    // (Qt shows new labels only when it next handles events, so give it a moment.)
    const auto planned = [&] { const bool done = wait_until([&] { return !planner->running(); }, 120000); run_for(150); return done; };  // (the layout takes a moment)
    const auto print = [&](const char* name) {
        std::printf("%s: %s\n", name, headline().toStdString().c_str());
        for (QLabel* l : parts()) std::printf("  %s\n", plain_text(l->text()).toStdString().c_str());
    };

    // All text is shown whole, and there's no need to scroll.
    const auto shown_whole = [&](const char* name) {
        for (QLabel* l : tabs->currentWidget()->findChildren<QLabel*>())
            if (l->isVisible() && l->wordWrap() && l->height() < l->heightForWidth(l->width())) {
                std::printf("FAIL %s: \"%.60s\" is %d high, needs %d\n", name, l->text().toStdString().c_str(), l->height(), l->heightForWidth(l->width()));
                ++failures;
            }
        for (QScrollArea* area : tabs->currentWidget()->findChildren<QScrollArea*>())
            if (area->verticalScrollBar()->maximum() > 0) { std::printf("FAIL %s: too long by %d\n", name, area->verticalScrollBar()->maximum()); ++failures; }
        for (QLabel* l : tabs->currentWidget()->findChildren<QLabel*>()) CHECK(!l->text().contains("**"));
    };
    const bool engineOn = ui.button("Engine")->isChecked();
    if (first) {
    // White forks the king and the queen with 1. Nd5+.
    ui.load("8/2q1k1pp/8/8/8/2N5/PP3PPP/6K1 w - - 0 1");
    CHECK(headline().isEmpty());
    ui.button("Engine")->click();
    QElapsedTimer timer; timer.start();
    CHECK(ui.label_text("planSide") == "Plan for White");
    ui.button("Find the plan")->click();
    CHECK(planner->running()); CHECK(tabs->tabText(tabs->currentIndex()) == "Plan"); CHECK(ui.shows("Thinking it through"));
    CHECK(!ui.button("Review game")->isVisible());  // the room is for the text
    CHECK(wait_until([&] { return !headline().isEmpty(); }, 60000));
    std::printf("a recap in %.1f s\n", timer.elapsed() / 1000.0);
    CHECK(planned());
    std::printf("... and all of it in %.1f s\n", timer.elapsed() / 1000.0);
    print("the fork");
    CHECK(headline().startsWith("1. Nd5+ wins ")); CHECK(stands("You're down a queen")); CHECK(says("The best move now", "forks the king and the queen"));
    CHECK(parts().size() >= 3); shown_whole("the fork");
    // Pointing at a part shows it on the board, and a click keeps it there.
    const QImage before = ui.board->grab().toImage();
    QLabel* move = part("The best move now");
    if (move) {
        point(move, true); CHECK(ui.board->grab().toImage() != before); point(move, false); CHECK(ui.board->grab().toImage() == before);
        // (Not on a move in the text: that one would be played.)
        const QPointF beside(move->width() - 5, move->height() - 3);
        press(move, beside); CHECK(ui.board->grab().toImage() != before); CHECK(move->property("chosen").toBool()); ui.picture("plan_tactic");
        press(move, beside); CHECK(ui.board->grab().toImage() == before);
        press(move, beside);
    }
    // Trying out moves: the plan stays, and there's a button that goes back to it.
    auto* backTo = ui.window.findChild<QPushButton*>("planBack");
    CHECK(backTo->isHidden());
    ui.drag("c3", "d5"); CHECK(headline().startsWith("1. Nd5+ wins ")); CHECK(ui.label_text("planSide") == "Plan for White");
    CHECK(backTo->isVisible() && backTo->text() == "Back to move 1"); shown_whole("away from the plan"); ui.picture("plan_away");
    ui.drag("e7", "d6"); CHECK(!headline().isEmpty()); CHECK(!planner->running());
    backTo->click(); CHECK(backTo->isHidden()); run_for(600);  // (the knight slides back)
    CHECK(headline().startsWith("1. Nd5+ wins ")); CHECK(ui.board->grab().toImage() == before); CHECK(ui.label_text("planSide") == "Plan for White");
    CHECK(!planner->running());
    // A click on a move in the text plays up to it.
    const std::string home = ui.fen();
    const auto move_over = [](QWidget* w, QPointF at) {
        QMouseEvent event(QEvent::MouseMove, at, w->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(w, &event);
    };
    bool clicked = false;
    for (QLabel* l : parts()) {
        if (!l->text().contains("href=")) continue;
        for (int y = 6; y < l->height() && !clicked; y += 6)
            for (int x = 10; x < l->width() && !clicked; x += 6) {
                move_over(l, QPointF(x, y));
                if (l->text().contains("underline")) press(l, QPointF(x, y)), clicked = true;
            }
        if (clicked) break;
    }
    CHECK(clicked); CHECK(ui.fen() != home); CHECK(backTo->isVisible());
    { bool here = false; for (QLabel* l : parts()) here = here || l->text().contains("background-color"); CHECK(here); }  // that move stands out now
    ui.picture("plan_clicked");
    if (backTo->isVisible()) backTo->click();
    CHECK(ui.fen() == home);

    // Always for the side to move: Black's plan, and a move later White's.
    CHECK(ui.window.open_text("1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 4. Ba4 Nf6 5. O-O Be7")); ui.action("To the end")->trigger();
    ui.back(); CHECK(ui.label_text("planSide") == "Plan for Black");
    ui.button("Find the plan")->click(); CHECK(planned()); CHECK(!headline().isEmpty()); CHECK(says("The best move now", "5... ")); ui.picture("plan_black");
    ui.action("To the end")->trigger(); CHECK(w_text("planSide") == "Plan for Black"); CHECK(!headline().isEmpty());  // still the one before it
    ui.button("Find the plan")->click(); CHECK(planned()); ui.picture("plan_white");
    print("Ruy Lopez, White"); shown_whole("Ruy Lopez"); CHECK(stands("Material is even"));
    // In a smaller window less is told, and it comes back in a bigger one.
    const QSize size = ui.window.size();
    const int all = int(parts().size());
    for (int width : {1000, 1200, 1300, 1375, 1500, 1920}) {
        ui.window.resize(width, 1000); run_for(80); shown_whole(("at a width of " + std::to_string(width)).c_str());
        CHECK(part("The best move now"));
    }
    ui.window.resize(size); run_for(80); CHECK(int(parts().size()) == all);
    // The line can be played: its first move.
    const std::string at = ui.fen();
    bool there = false;  // (without room for it the line isn't shown)
    for (QLabel* l : ui.window.findChildren<QLabel*>("line"))
        if (!l->isHidden() && l->text().startsWith("6. ") && tabs->currentWidget()->isAncestorOf(l)) {
            l->grab();
            press(l, QPointF(l->fontMetrics().horizontalAdvance("6. ") + 5, l->fontMetrics().height() / 2.0));
            there = true;
            break;
        }
    if (there) { CHECK(ui.fen() != at); ui.back(); CHECK(ui.fen() == at); }
    // Going on while it thinks stops it; asking again right away works too.
    ui.back(); ui.back(); ui.button("Find the plan")->click(); run_for(100); CHECK(planner->running());
    ui.back(); CHECK(!planner->running()); run_for(300); CHECK(headline().isEmpty());
    ui.button("Find the plan")->click(); run_for(50); ui.button("Find the plan")->click(); CHECK(planned()); CHECK(!headline().isEmpty());
    }
    if (second) {
    if (ui.button("Engine")->isChecked()) ui.button("Engine")->click();
    // A rook up, but White threatens Rf1+. (This one was told wrong before there were recaps.)
    // In a window as big as a common screen.
    const QSize small = ui.window.size();
    ui.window.resize(1536, 800);
    ui.load("r2r4/1bq1bkpQ/p3p3/1p1nP3/3N4/2P1B1N1/PP4PP/4R1K1 b - - 0 19"); ui.button("Find the plan")->click(); CHECK(planned());
    print("A rook up"); shown_whole("A rook up"); ui.picture("plan_rook_up");
    CHECK(headline() == "Stop the threat first: 19... Nxe3"); CHECK(stands("You're up a rook for two pawns, and you're completely winning."));
    CHECK(says("What White wants", "20. Rf1+")); CHECK(says("The best move now", "20. Rf1+")); CHECK(says("The best move now", "From there the knight covers f1")); CHECK(says("The best move now", "20... Nxf1"));
    CHECK(!says("What's on the board", "trade pieces")); 
    // What follows from the rook. Or a longer plan with its reason, if one was found
    // (two times out of six): then there isn't room for both in this window.
    // The rook itself always stands among what each side has.
    CHECK(says("What's on the board", "A rook: for two pawns"));
    CHECK(says("The best move now", "Up a rook for two pawns \u2192 19... Nxe3 trades pieces, and that's what you want") || says("The longer plan", "Once that's settled"));
    // The order to think in: the board, what they want, and then the move.
    {
        QStringList order;
        for (QLabel* l : ui.window.findChild<PlanPanel*>()->findChildren<QLabel*>()) if (!l->isHidden() && (l->objectName() == "planHeading" || l->objectName() == "planHeadline")) order << l->text();
        CHECK(order.mid(0, 3) == QStringList({ "What's on the board", "What White wants", "Stop the threat first: 19... Nxe3" }));
        // All in one size, also the title and the line.
        for (QLabel* l : ui.window.findChild<PlanPanel*>()->findChildren<QLabel*>()) if (l->isVisible() && !l->text().isEmpty()) CHECK(l->font().pointSizeF() == 10);
    }
    ui.window.resize(small); run_for(80); shown_whole("a rook up, in a smaller window");
    // A quiet one: the longer plan is told as well. And the signs on the board.
    ui.load("r1bq1rk1/5ppp/p1np1b2/1p1Np3/4P3/N1P5/PP3PPP/R2QKB1R w KQ - 1 12"); ui.button("Find the plan")->click(); CHECK(planned());
    print("Sveshnikov"); shown_whole("Sveshnikov"); ui.picture("plan_sveshnikov");
    CHECK(stands("Material is even"));
    const QImage calm = ui.board->grab().toImage();
    bool any = false;
    for (const BoardTag& t : ui.board->board_tags()) { const QString tip = ui.board->tip_at(ui.center(square_to_string(t.square).c_str())); CHECK(tip.contains(t.word)); any = true; }
    CHECK(any); CHECK(ui.board->tip_at(QPointF(-5, -5)).isEmpty());
    ui.button("Labels")->click(); CHECK(ui.board->board_tags().empty()); CHECK(ui.board->grab().toImage() != calm); CHECK(!parts().empty());
    ui.button("Labels")->click(); CHECK(ui.board->grab().toImage() == calm);
    // They belong to the Plan tab.
    const int plan = tabs->currentIndex();
    tabs->setCurrentIndex(0); CHECK(ui.board->board_tags().empty());
    tabs->setCurrentIndex(plan); CHECK(ui.board->grab().toImage() == calm); run_for(50); shown_whole("another tab and back");
    // Much to say. It still fits without scrolling, also with a game and the engine's lines above it.
    ui.load("r3k2r/p3bp2/2p4p/1p3bp1/Q3p1n1/2NqP1P1/PP1B1PBP/2RR2K1 w kq b6 0 18"); ui.button("Find the plan")->click(); CHECK(planned());
    print("Much to say"); shown_whole("much to say"); ui.picture("plan_much");
    ui.button("Engine")->click(); run_for(1500); shown_whole("with the engine on"); ui.button("Engine")->click();
    // The engine on the board likes another move: then the plan is made for that
    // one. Going back to the first move needs no new thinking.
    {
        ui.load("r2r2k1/1bq1bppp/p3p2B/1p1nP3/3N4/2PQ2N1/PP4PP/4RRK1 b - - 1 18");
        Board b;
        b.set_fen(ui.fen());
        const auto hear = [&](const char* move, std::uint64_t nodes) {
            std::string error;
            Analysis a;
            a.lines = { { 30, -47, false, { parse_san(b, move, error) } } };
            a.nodes = nodes;
            planner->hear(b, a);
        };
        const auto noted = [&] { for (QLabel* l : ui.window.findChildren<QLabel*>("planNote")) if (!l->isHidden()) return l->text(); return QString(); };
        const auto is_for = [&](const char* move) { return headline().endsWith(move); };
        hear("b4", 900000000);
        ui.button("Find the plan")->click(); CHECK(wait_until([&] { return is_for("18... b4"); }, 60000));
        hear("Bf8", 1000); run_for(2500); CHECK(is_for("18... b4"));  // it has hardly looked yet
        hear("Bf8", 900000000); CHECK(is_for("18... b4"));
        CHECK(wait_until([&] { return !noted().isEmpty(); }, 10000)); CHECK(noted().contains("18... Bf8")); ui.picture("plan_better");
        CHECK(wait_until([&] { return is_for("18... Bf8"); }, 60000)); CHECK(planned());
        CHECK(noted().isEmpty()); print("The engine's move"); shown_whole("the engine's move"); ui.picture("plan_followed");
        for (const BoardTag& t : ui.board->board_tags()) if (square_to_string(t.square) == "h6") CHECK(QString(t.word) != "Hanging" && QString(t.word) != "Badly guarded");
        // Yet another one: between equal moves it isn't made again each time at once.
        hear("Qc5", 900000000); run_for(3500); CHECK(is_for("18... Bf8"));
        CHECK(wait_until([&] { return is_for("18... Qc5"); }, 60000)); CHECK(planned());
        QElapsedTimer again; again.start();
        hear("b4", 900000000); CHECK(wait_until([&] { return is_for("18... b4"); }, 10000)); std::printf("back to the first plan: %lld ms\n", static_cast<long long>(again.elapsed())); CHECK(again.elapsed() < 4000);
    }
    // Nothing to plan when the game is over.
    ui.load("R5k1/5ppp/8/8/8/8/8/6K1 b - - 0 1"); ui.button("Find the plan")->click(); CHECK(planned()); CHECK(ui.shows("there's nothing to plan"));
    // Without an engine it says so, and the next one works.
    ui.load("8/2q1k1pp/8/8/8/2N5/PP3PPP/7K w - - 0 1"); ui.button("Find the plan")->click(); run_for(200);
    planner->findChild<QProcess*>()->kill(); CHECK(wait_until([&] { return ui.shows("No plan. "); }));
    ui.button("Find the plan")->click(); CHECK(planned()); CHECK(headline().startsWith("1. Nd5+ wins "));
    }
    if (ui.button("Engine")->isChecked() != engineOn) ui.button("Engine")->click();
    tabs->setCurrentIndex(0);
}

// Why a quiet move was a mistake, on the review card. Also on its own:
// test_gui --quiet [folder for pictures]
static void quiet_test(Ui& ui) {
    auto* quiet = ui.window.findChild<QuietExplainer*>();
    // White wins the pawn ending, so trade queens. (For Stockfish that's worth more than
    // five pawns, and every move that keeps the queens on is a draw.)
    CHECK(ui.window.open_text("[SetUp \"1\"]\n[FEN \"8/4k3/3q1ppp/8/3Q4/P4PPP/4K3/8 w - - 0 40\"]\n\n40. Qe3+ Kf7 *"));
    ui.window.findChild<QPushButton*>("primary")->click();
    CHECK(wait_until([&] { return !ui.window.findChild<Reviewer*>()->running(); }, 120000));
    ui.click_move(1);
    CHECK(wait_until([&] { return ui.label_text("bestExplanation").startsWith("No tactic here"); }, 60000));
    CHECK(wait_until([&] { return !quiet->running(); }, 120000)); run_for(150);
    const QString why = ui.label_text("bestExplanation");
    std::printf("40. Qe3+: %s\n", why.toStdString().c_str());
    CHECK(why.startsWith("The better plan for White was to trade queens (40. Qxd6+")); CHECK(why.contains("% of a win."));
    CHECK(ui.label_text("explanation").isEmpty());  // instead of "Black's best answer is"
    // The line of the better plan is there to click through.
    bool line = false;
    for (QLabel* l : ui.window.findChildren<QLabel*>("line")) line = line || (l->isVisible() && l->text().startsWith("40. Qxd6+"));
    CHECK(line);
    // What the better move is for comes under it, a moment later.
    auto* reasons = ui.window.findChild<MoveExplainer*>();
    CHECK(wait_until([&] { return !reasons->running(); }, 120000)); run_for(150);
    std::printf("  %s\n", ui.label_text("moveReasons").toStdString().c_str());
    CHECK(ui.label_text("moveReasons").startsWith("Why 40. Qxd6+? It trades queens"));
    ui.picture("review_quiet");
    // It's kept: there at once when you come back.
    ui.click_move(2); ui.click_move(1); CHECK(ui.label_text("bestExplanation") == why);
    // What a mistake simply loses: the pinned knight, though not at one blow.
    CHECK(ui.window.open_text("[SetUp \"1\"]\n[FEN \"rnb1k2r/pp3pp1/2pp1q1p/2b1p3/2B1P3/2NP1N2/PPP2PPP/R2QK2R w KQkq - 0 8\"]\n\n8. g3 Bg4 *"));
    ui.window.findChild<QPushButton*>("primary")->click();
    CHECK(wait_until([&] { return !ui.window.findChild<Reviewer*>()->running(); }, 120000));
    ui.click_move(1);
    CHECK(wait_until([&] { return ui.label_text("bestExplanation").startsWith("No tactic here"); }, 60000));
    CHECK(wait_until([&] { return !quiet->running(); }, 120000)); run_for(150);
    std::printf("8. g3: %s\n", ui.label_text("explanation").toStdString().c_str());
    // (How much exactly, not all lines agree on: "a knight" or "at least a piece's worth".)
    CHECK(ui.label_text("explanation").startsWith("This loses ")); CHECK(ui.label_text("explanation").endsWith("The pawn on g2 was protecting the knight on f3.")); CHECK(ui.label_text("bestExplanation").isEmpty());
    line = false;
    for (QLabel* l : ui.window.findChildren<QLabel*>("line")) line = line || (l->isVisible() && l->text().startsWith("8... Bg4"));
    CHECK(line);
    ui.picture("review_loss");
    // Nothing is lost by force, but the answer only works because of the move.
    CHECK(ui.window.open_text("[SetUp \"1\"]\n[FEN \"r2qkb1r/1p1n1pp1/p3pn1p/2pp1b2/3P1B2/P1P1PN1P/1P1N1PP1/R2QKB1R w KQkq - 0 9\"]\n\n9. Nh4 g5 *"));
    ui.window.findChild<QPushButton*>("primary")->click();
    CHECK(wait_until([&] { return !ui.window.findChild<Reviewer*>()->running(); }, 120000));
    ui.click_move(1);
    // (The review has a fixed time for each move. On a busy computer it finds
    // less wrong with this one, too little to look for the reason in the plans.)
    const QStringList scores = ui.label_text("verdict").split(' ');
    const bool enough = scores.size() > 3 && scores[1].toDouble() - QString(scores[3]).chopped(1).toDouble() >= 0.95;
    std::printf("  %s\n", ui.label_text("verdict").toStdString().c_str());
    if (enough) CHECK(wait_until([&] { return ui.label_text("bestExplanation").startsWith("No tactic here"); }, 60000));
    CHECK(wait_until([&] { return !quiet->running(); }, 120000)); run_for(150);
    CHECK(wait_until([&] { return !reasons->running(); }, 120000)); run_for(150);
    std::printf("  %s\n", ui.label_text("moveReasons").toStdString().c_str());
    // (About ten moves are equally good here, and which one the review likes best changes from
    // time to time. Where no reason can be proven, as for 9. Bh2, nothing is said.)
    const QString better = ui.label_text("verdict");
    const bool known = better.contains("9. a4") || better.contains("9. Be2") || better.contains("9. c4");
    CHECK(ui.label_text("moveReasons").contains("Why 9. ") || (!known && !ui.label_text("moveReasons").contains("Why ")));
    // Going on stops it, and what was found is kept.
    const QString found = ui.label_text("moveReasons");
    ui.click_move(2); ui.click_move(1); CHECK(ui.label_text("moveReasons") == found);
    std::printf("9. Nh4: %s\n", ui.label_text("explanation").toStdString().c_str());
    // (What it loses, if the engine sees that, or else why the answer works. It gives up a
    // knight for a pawn, but that takes some moves to see.)
    if (enough) CHECK(ui.label_text("explanation") == "This is what makes 9... g5 strong. The knight on f3 was keeping the pawn out of g5." || ui.label_text("explanation").startsWith("This loses at least a pawn. The knight was safe on f3, but it isn't on h4."));
    else CHECK(ui.label_text("moveReasons").startsWith("9. Nh4 "));  // then this says what is wrong with it
    ui.picture("review_allowed");
}

// Is all text in the panel shown whole, at several window sizes? Also on its
// own: test_gui --layout [folder for pictures]
static void layout_test(Ui& ui) {
    auto* tabs = ui.window.findChild<QTabWidget*>();
    auto* panel = ui.window.findChild<QFrame*>("panel");
    const QSize old = ui.window.size();
    // Everything in the panel gets the height its text needs, and stays inside
    // what it's in. (What is scrolled away is inside its scrolled page.)
    const auto check = [&](const char* name) {
        for (const QSize size : {QSize(1280, 820), QSize(1920, 1000), QSize(1000, 680), QSize(700, 400)}) {
            ui.window.resize(size); run_for(80);
            // The engine may have just written something: let the panel make room for
            // it first, as it does before the next picture on the screen. (Each round
            // reaches one level further out.)
            for (int i = 0; i < 10; ++i) QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
            const std::string at = std::string(name) + "_" + std::to_string(size.width());
            for (QWidget* w : panel->findChildren<QWidget*>()) {
                if (!w->isVisible()) continue;
                auto* label = qobject_cast<QLabel*>(w);
                const bool text = label && !label->text().isEmpty(), button = qobject_cast<QPushButton*>(w);
                if (!text && !button && w->objectName() != "paste") continue;
                const int needs = text && label->wordWrap() ? label->heightForWidth(w->width()) : w->minimumSizeHint().height();
                const bool low = (text || button) && w->height() < needs;
                const bool outside = !w->parentWidget()->rect().contains(w->geometry());
                const bool narrow = (button || (text && w->objectName() == "depth")) && w->width() < w->minimumSizeHint().width();
                if (low || outside || narrow) {
                    std::printf("FAIL %s: %s \"%.50s\" is %dx%d, needs height %d%s\n", at.c_str(), w->objectName().toStdString().c_str(),
                                text ? label->text().toStdString().c_str() : "", w->width(), w->height(), needs, outside ? ", sticks out" : "");
                    ++failures;
                }
            }
            if (panel->height() < panel->minimumSizeHint().height()) {
                std::printf("FAIL %s: the panel is %d high, needs %d\n", at.c_str(), panel->height(), panel->minimumSizeHint().height()); ++failures;
            }
            if (!panel->parentWidget()->rect().contains(panel->geometry())) { std::printf("FAIL %s: the panel sticks out\n", at.c_str()); ++failures; }
            ui.picture(("layout_" + at).c_str());
        }
        ui.window.resize(old); run_for(50);
    };
    tabs->setCurrentIndex(2); check("paste");
    ui.window.findChild<QPlainTextEdit*>("paste")->setPlainText("hello"); ui.button("Analyze")->click(); check("paste_wrong");
    ui.window.findChild<QPlainTextEdit*>("paste")->clear();
    // The review card with an explanation, on each tab.
    CHECK(ui.window.open_text("1. e4 e5 2. Nf3 Nc6 3. Bc4 Nd4 4. Nxe5 Qg5 5. Nxf7 Qxg2 6. Rf1 Qxe4+ 7. Be2 Nf3# 0-1"));
    ui.window.findChild<QPushButton*>("primary")->click();
    CHECK(wait_until([&] { return !ui.window.findChild<Reviewer*>()->running(); }, 120000));
    ui.click_move(9);
    CHECK(wait_until([&] { return ui.label_text("explanation").startsWith("Black"); }, 30000));
    run_for(1500);
    for (int tab = 0; tab < 4; ++tab) { tabs->setCurrentIndex(tab); check(("explained_" + std::to_string(tab)).c_str()); }
    // The buttons of the tabs stay where they are, whatever is shown with them:
    // the review's card and graph are under the tabs, and only where they belong.
    auto* graph = ui.window.findChild<ReviewGraph*>();
    std::vector<QPoint> places;
    for (int tab = 0; tab < tabs->count(); ++tab) {
        tabs->setCurrentIndex(tab); run_for(80);
        places.push_back(tabs->tabBar()->mapTo(&ui.window, QPoint(0, 0)));
        CHECK(places.back() == places[0]);
        CHECK(graph->isVisible() == (tab < 2));
        if (tab < 2) CHECK(graph->mapTo(&ui.window, QPoint(0, 0)).y() > tabs->mapTo(&ui.window, QPoint(0, tabs->height() - 1)).y());
    }
    tabs->setCurrentIndex(0);
    quiet_test(ui);
    check("explained_quiet");
    // The plan.
    ui.button("Find the plan")->click();
    CHECK(wait_until([&] { return !ui.window.findChild<Planner*>()->running(); }, 120000)); run_for(50);
    check("plan_explained");
    ui.load("r1bqk2r/5ppp/p1np1b2/1p1Np3/4P3/N1P5/PP3PPP/R2QKB1R b KQkq - 0 11");
    ui.button("Find the plan")->click();
    CHECK(wait_until([&] { return !ui.window.findChild<Planner*>()->running(); }, 120000)); run_for(50);
    check("plan");
    tabs->setCurrentIndex(0);
}

// The parts of a recap are always shown whole, however quickly it follows on
// the progress text, and however many there are. (No engine: the recaps are
// made up, so that a hundred can be shown quickly.)
static void cards_test(Ui& ui) {
    auto* panel = ui.window.findChild<PlanPanel*>();
    auto* tabs = ui.window.findChild<QTabWidget*>();
    tabs->setCurrentWidget(panel);
    std::mt19937 random(1);
    int cut = 0, scrolled = 0, shown = 0, without = 0;
    const QSize size = ui.window.size();
    for (int round = 0; round < 100; ++round) {
        Recap recap;
        recap.start.set_fen("r1bqk2r/1pppbppp/p1n2n2/4p3/B3P3/5N2/PPPP1PPP/RNBQ1RK1 w kq - 0 6");
        std::string error;
        recap.title = random() % 2 ? "Play 6. d4" : "Stop the threat first, and only then think about what to do with the rooks: 6. d4";
        recap.line = {parse_san(recap.start, "d4", error)};
        const auto some = [&](Recap::Part::Kind kind, const char* heading, int most, const char* text) {
            for (int n = int(random() % (most + 1)); n > 0; --n) recap.parts.push_back({kind, heading, random() % 2 ? text : "**6. d4** & that's it.", square_bb(Square(27)), recap.line});
        };
        some(Recap::Part::STAND, Recap::BOARD, 1, "You're up the exchange (a rook for a knight), but don't get carried away: Black's knights are better, and your king isn't safe: no pawn covers it on the f-file and the g-file.");
        for (int n = int(random() % 5); n > 0; --n) {
            recap.parts.push_back({random() % 2 ? Recap::Part::LINK : Recap::Part::NOTICE, Recap::BOARD, random() % 5 ? "open the position up: two bishops love long diagonals." : "", square_bb(Square(27)), recap.line});
            recap.parts.back().leads = random() % 2;
            recap.parts.back().tested = recap.parts.back().kind == Recap::Part::NOTICE && random() % 3 == 0;
            if (recap.parts.back().kind == Recap::Part::LINK && random() % 4) recap.parts.back().has = random() % 2 ? "Two bishops" : "Lead in development", recap.parts.back().detail = random() % 3 ? "Black's bishop on c8, bishop on f8 and knight on g8 are still at home" : "";
            recap.parts.back().name = random() % 2 ? "Your two bishops (Black has only one)" : "Up a rook & <two> pawns"; recap.parts.back().good = random() % 2;
        }
        if (random() % 2) some(Recap::Part::WISH, "What Black wants", 1, "Nothing you have to stop right now. With a free move, Black would play **6... O-O**, which brings the king to safety.");
        else some(Recap::Part::THREAT, "What Black wants", 1, "If you did nothing, Black would play **6... Nxe4**, which wins the pawn on e4. And just like that, Black is clearly better.");
        recap.parts.push_back({Recap::Part::MOVE, "The best move now", "**6. d4** challenges the pawn on e5. Now look at **6... Nxe4** again: this time you have **7. Re1**, which attacks the knight.", 0, recap.line});
        for (int n = int(random() % 3); n > 0; --n) {
            recap.parts.push_back({Recap::Part::USE, Recap::BEST, "**6. d4** opens lines for the bishops.", square_bb(Square(27)), recap.line});
            recap.parts.back().name = "Your two bishops";
        }
        if (random() % 2) {
            recap.parts.push_back({Recap::Part::PLAN, Recap::STRENGTHS, "your king is the weaker one, and without the queen Black can't attack it so easily. And Black has more pieces in play, and each trade takes one of them off.", square_bb(Square(27)), {}});
            recap.parts.back().name = "Trade queens", recap.parts.back().strength = true, recap.parts.back().leads = random() % 2;
        }
        if (random() % 2) {
            const char* ROWS[][2] = {{"", "Push your pawn to d5, against White's pawn on c4. First **6. d4**, then **7. d5**."}, {"Why here", "The pawn on c4 is doubled, and no other pawn can protect it, so White's pieces have to. Right now only the queen on d3 protects it."},
                {"What it changes", "White has to decide. If White takes with the c-pawn, the way is open for **14... Bxd3**, which wins the queen on d3. If White takes with the e-pawn, you take back with the e-pawn, and that pawn attacks c4 again. If the pawn stays, you take on c4 and win a pawn."}};
            for (const auto& row : ROWS) recap.parts.push_back({Recap::Part::PLAN, "The longer plan", row[1], square_bb(Square(27)), {}}), recap.parts.back().name = row[0];
        }
        some(Recap::Part::NEXT, Recap::GOES_ON, 1, "Black's best answer is **6... exd4**, and then you play **7. e5**, which attacks the knight on f6. Black answers **7... Ne4**, and you go on with **8. Nxd4**.");
        some(Recap::Part::ALTERNATIVE, "Looks good, but fails", 2, "Taking the knight on c6 with **6. Bxc6** looks natural. But then Black has **6... dxc6**, which takes back. And your advantage is gone: it would be about equal.");
        some(Recap::Part::LESSON, "Remember", 1, "Before you grab something, ask what the other side would play next.");
        for (int n = int(random() % 3); n > 0; --n) { panel->show_progress(0.5); for (int k = int(random() % 3); k > 0; --k) QCoreApplication::processEvents(); }
        if (random() % 4 == 0) { ui.window.resize(1000 + int(random() % 900), 700 + int(random() % 300)); QCoreApplication::processEvents(); }
        const int needed = int(std::count_if(recap.parts.begin(), recap.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::THREAT || (p.kind == Recap::Part::PLAN && p.name.empty()) || p.kind == Recap::Part::MOVE; }));
        const int reasons = int(std::count_if(recap.parts.begin(), recap.parts.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::PLAN && !p.name.empty() && !p.strength; }));
        panel->show_recap(recap, random() % 3 == 0, random() % 4 ? "" : "The engine likes 6. Re1 better now. Thinking it through again...");
        panel->show_planning(0.5);
        for (int k = int(random() % 3); k > 0; --k) QCoreApplication::processEvents();
        QCoreApplication::processEvents();  // at once: a user would see it otherwise
        int here = 0, told = 0;
        for (QLabel* l : panel->findChildren<QLabel*>()) here += l->isVisible() && l->wordWrap() && l->height() < l->heightForWidth(l->width());
        for (QLabel* l : panel->findChildren<QLabel*>("planPart")) told += l->isVisible();
        if (here && !cut++) ui.picture("cards_cut");
        // It may only be too long if everything that can be left out is gone.
        const bool long_ = panel->findChild<QScrollArea*>()->verticalScrollBar()->maximum() > 0;
        scrolled += long_ && told > needed;
        CHECK(told >= needed);
        // The plan's reasons only go once the wish and all that the best move uses are gone.
        const auto on_show = [&](const char* what) { for (QLabel* l : panel->findChildren<QLabel*>()) if (l->isVisible() && (l->objectName() == "planPart" || l->objectName() == "planLink") && l->text().contains(what)) return true; return false; };
        if (reasons && !on_show("What it changes")) { ++without; CHECK(!on_show("With a free move") && !on_show("Remember"));
            // A short row may use the room that is left, if the reason needs more than that.
            for (QLabel* l : panel->findChildren<QLabel*>("planLink")) if (l->isVisible() && l->text().contains("opens lines for the bishops")) {
                const auto* area = panel->findChild<QScrollArea*>();
                const int left = area->viewport()->height() - area->widget()->layout()->heightForWidth(area->widget()->width());
                std::string longest;
                for (const Recap::Part& p : recap.parts) if (p.name == "What it changes") longest = p.name + ": " + p.text;
                const int more = l->fontMetrics().boundingRect(QRect(0, 0, l->width(), 9999), Qt::TextWordWrap, QString::fromStdString(longest)).height();
                CHECK(left + l->height() < more);
            }
        }
        ++shown;
    }
    ui.window.resize(size); run_for(50);
    std::printf("%d of %d recaps were cut off, %d too long, %d without the plan's reasons\n", cut, shown, scrolled, without);
    CHECK(cut == 0); CHECK(scrolled == 0);
}

// The Habits tab. Also on its own: test_gui --habits [folder for pictures]
static void habits_test(Ui& ui) {
    auto* tabs = ui.window.findChild<QTabWidget*>();
    auto* studier = ui.window.findChild<Studier*>();
    auto* panel = ui.window.findChild<HabitPanel*>();
    auto* study = panel->findChild<QPushButton*>("study");
    auto* who = panel->findChild<QComboBox*>("habitPlayer");
    const auto examples = [&] {
        std::vector<PartLabel*> found;
        for (QLabel* l : panel->findChildren<QLabel*>("planPart")) if (l->isVisible()) found.push_back(static_cast<PartLabel*>(l));
        return found;
    };
    studier->set_part(4);
    ui.button("Engine")->click();  // off: it would take most of the processor
    // One game isn't enough to choose a player from.
    CHECK(ui.window.open_text("1. e4 e5"));
    tabs->setCurrentWidget(panel);
    CHECK(who->count() == 0); CHECK(!study->isEnabled()); CHECK(ui.label_text("habitStatus").startsWith("First load your games"));

    // Three games in which Bob leaves the same knight to be taken, one of
    // another player's, and one that is too short.
    const std::string rest = " 6. d3 d6 7. c3 O-O 8. h3 h6 9. Be3 Bd7 10. Nbd2 Re8 1-0\n\n";
    const auto game = [&](const char* white, const char* black, const char* date, const std::string& moves) {
        return "[White \"" + std::string(white) + "\"]\n[Black \"" + black + "\"]\n[Date \"" + date + "\"]\n[Result \"1-0\"]\n\n" + moves;
    };
    const std::string all = game("Ann", "Bob", "2024.01.01", "1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 4. Ba4 Nd4 5. Nxd4 exd4 6. O-O c5 7. c3 Nf6 8. e5 Ng4 9. Qxg4 Be7 10. Qg3 O-O 1-0\n\n")
                          + game("Cid", "bob", "2024.01.02", "1. d4 Nf6 2. c4 e6 3. Nc3 Bb4 4. e3 Ne4 5. Qc2 Nxc3 6. bxc3 Bd6 7. e4 Qh4 8. Nf3 Qh5 9. e5 Bxe5 10. Nxe5 f6 1-0\n\n")
                          + game("Bob", "Dan", "2024.01.03", "1. e4 e5 2. Nf3 Nc6 3. Nxe5 Nxe5 4. d4 Ng6 5. Bc4 Nf6 6. Nc3 Bb4 7. O-O O-O 8. f3 d5 9. exd5 h6 10. Ne4 Nxe4 0-1\n\n")
                          + game("Ann", "Dan", "2024.01.04", "1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 4. Ba4 Nf6 5. O-O Be7" + rest) + game("Ann", "Bob", "2024.01.05", "1. e4 e5 1-0\n");
    CHECK(ui.window.open_text(QString::fromStdString(all)));
    tabs->setCurrentWidget(panel);
    CHECK(who->count() == 3); CHECK(who->itemText(0) == "Ann" || who->itemText(0) == "Bob");
    who->setCurrentIndex(who->findText("Bob")); CHECK(study->text() == "Study 3 games"); CHECK(study->isEnabled());
    CHECK(examples().empty());

    // Stopping keeps what is done, and going on does only the rest.
    study->click(); CHECK(studier->running()); CHECK(study->text() == "Stop"); CHECK(ui.label_text("habitStatus").startsWith("Studying: 0 of 3 games."));
    CHECK(!who->isEnabled());
    tabs->setCurrentIndex(0); ui.forward(2); tabs->setCurrentWidget(panel);  // the app works meanwhile
    CHECK(study->text() == "Stop");
    CHECK(wait_until([&] { return studier->done() >= 1; }, 120000)); ui.picture("habits_running");
    if (studier->running()) study->click();
    CHECK(!studier->running()); CHECK(who->isEnabled());
    if (study->isEnabled()) { CHECK(study->text() == "Study 2 games" || study->text() == "Study 1 game"); study->click(); }
    CHECK(wait_until([&] { return !studier->running(); }, 180000));
    if (!ui.label_text("habitStatus").isEmpty()) std::printf("button: %s, status: %s, done %d of %d\n", study->text().toStdString().c_str(), ui.label_text("habitStatus").toStdString().c_str(), studier->done(), studier->of());
    CHECK(study->text() == "Study games"); CHECK(!study->isEnabled()); CHECK(ui.label_text("habitStatus").isEmpty());

    // The report, with moves to look at.
    CHECK(!examples().empty());
    for (PartLabel* e : examples()) std::printf("  %s\n", e->text().toStdString().c_str());
    run_for(50); ui.picture("habits");
    if (!examples().empty()) {
        PartLabel* example = examples()[0];
        const QPointF at(20, example->height() / 2.0);
        QMouseEvent press(QEvent::MouseButtonPress, at, example->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(example, &press);
        CHECK(ui.fen() != START_FEN); CHECK(tabs->currentWidget() == panel); CHECK(!examples().empty());  // the report stays
        CHECK(example->property("chosen").toBool());
        run_for(50); ui.picture("habits_example");
        ui.flipped = ui.board->is_flipped();
    }
    // Kept in a file: a new window knows them, also without the games.
    {
        Ui second(QCoreApplication::applicationDirPath() + "/engine");
        second.button("Engine")->click();
        auto* other = second.window.findChild<HabitPanel*>();
        second.window.findChild<QTabWidget*>()->setCurrentWidget(other);
        CHECK(other->player().compare("Bob", Qt::CaseInsensitive) == 0);
        int shown = 0;
        PartLabel* first = nullptr;
        for (QLabel* l : other->findChildren<QLabel*>("planPart")) { ++shown; if (!first) first = static_cast<PartLabel*>(l); }
        CHECK(shown > 0);
        if (first) { first->clicked(); CHECK(second.fen() != START_FEN); CHECK(second.move_text().size() > 40); }
        CHECK(!other->findChild<QPushButton*>("study")->isEnabled());
    }
    // Another player: nothing known yet.
    CHECK(ui.window.open_text(QString::fromStdString(all))); tabs->setCurrentWidget(panel);
    who->setCurrentIndex(who->findText("Dan")); CHECK(study->text() == "Study 2 games"); CHECK(examples().empty());
    // Without an engine it says so, and the next try works.
    study->click(); studier->findChild<QProcess*>()->kill();
    CHECK(wait_until([&] { return !studier->running(); })); CHECK(ui.label_text("habitStatus").startsWith("Stopped. "));
    study->click(); CHECK(studier->running()); study->click(); CHECK(!studier->running());
    ui.button("Engine")->click();
    tabs->setCurrentIndex(0);
}

int main(int argc, char* argv[]) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // if it hangs, what it said before is still there
    init_attack_tables();
    QApplication app(argc, argv);
    // Settings go into a folder of the test's own, not where yours are.
    QTemporaryDir settingsFolder;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsFolder.path());
    app.setOrganizationName("Test");
    app.setApplicationName("Test");
    QSettings().setValue("habits/file", settingsFolder.path() + "/data/habits.txt");
    Hider hider;
    app.installEventFilter(&hider);
    const QString engineProgram = QCoreApplication::applicationDirPath() + "/engine";
    if (argc > 1 && std::string(argv[1]) == "--online") return online_test(engineProgram, argc > 2 ? argv[2] : "");
    auto owner = std::make_unique<Ui>(engineProgram);
    Ui& ui = *owner;
    if (argc > 1 && std::string(argv[1]) == "--cards") {
        if (argc > 2) ui.folder = argv[2];
        cards_test(ui);
        std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
        return failures != 0;
    }
    // To look at: test_gui --show FILE FOLDER makes the plan of each position
    // (one FEN per line), saves a picture, and says whether it fits.
    if (argc > 3 && std::string(argv[1]).rfind("--show", 0) == 0) {
        ui.folder = argv[3];
        // (--show-on: with the engine on, as people have it.)
        if (std::string(argv[1]) == "--show") ui.button("Engine")->click();
        if (argc > 5) ui.window.resize(std::atoi(argv[4]), std::atoi(argv[5]));  // (in a window of this size)
        auto* planner = ui.window.findChild<Planner*>();
        std::ifstream in(argv[2]);
        int n = 0;
        for (std::string fen; std::getline(in, fen); ++n) {
            // "FEN | 194 | Qa5 Nf4 Bxf4": with what the engine next to the board says, from White's side.
            const std::size_t bar = fen.find(" | "), second = bar == std::string::npos ? bar : fen.find(" | ", bar + 3);
            ui.load(fen.substr(0, bar).c_str());
            if (second != std::string::npos) {
                Analysis a;
                a.nodes = 900000000;
                a.lines = { { 30, std::atoi(fen.c_str() + bar + 3), false, {} } };
                Board there;
                there.set_fen(ui.fen());
                std::istringstream words(fen.substr(second + 3));
                for (std::string san, error; words >> san;) { const Move m = parse_san(there, san, error); if (m.is_null()) break; a.lines[0].moves.push_back(m); there.make_move(m); }
                Board at;
                at.set_fen(ui.fen());
                planner->hear(at, a);
            }
            ui.button("Find the plan")->click();
            QElapsedTimer took;
            took.start();
            Move about;
            int again = 0;  // the engine changed its mind, and it was made again
            const bool done = wait_until([&] { if (const Move now = planner->better(); now != about) { about = now; again += !now.is_null(); if (!now.is_null()) std::printf("   after %.0f s again, for %s\n", took.elapsed() / 1000.0, now.to_uci().c_str()); } return !planner->running(); }, 240000);
            std::printf("%d: %s after %.0f s, made again %d times\n", n, done ? "ready" : "NOT READY", took.elapsed() / 1000.0, again);
            run_for(150);
            ui.picture(("show_" + std::to_string(n)).c_str());
            // What was found about the best move, and whether there was room for it.
            QString all;
            for (QLabel* l : ui.window.findChildren<QLabel*>()) if (l->isVisible()) all += l->text().remove(QRegularExpression("<[^>]*>")) + "\n";
            Board at;
            at.set_fen(fen);
            if (const Vision* v = planner->vision(at)) for (const KeyPiece& k : v->keys) {
                const KeyWords w = key_words(at, k, {});
                std::printf("%d: key piece %s: %s (%d)\n", n, all.contains(QString::fromStdString(w.name)) ? "shown" : "LEFT OUT", w.name.c_str(), k.worth);
            }
            if (const Vision* v = planner->vision(at)) for (const Clue& c : v->clues) std::printf("%d: %s: %s\n", n, all.contains(QString::fromStdString(c.text.substr(0, c.text.find('.'))).remove("**")) ? "clue shown" : "clue LEFT OUT", c.text.c_str());
            for (QScrollArea* area : ui.window.findChild<QTabWidget*>()->currentWidget()->findChildren<QScrollArea*>()) std::printf("%d: too long by %d\n", n, area->verticalScrollBar()->maximum());
            for (QLabel* l : ui.window.findChildren<QLabel*>()) if (l->isVisible() && (l->objectName() == "planPart" || l->objectName() == "planLink" || l->objectName() == "planKind" || l->objectName() == "planHeadline")) std::printf("   %s\n", plain_text(l->text()).toStdString().c_str());
        }
        return 0;
    }
    if (argc > 1 && std::string(argv[1]).rfind("--plan", 0) == 0) {
        const std::string half = argv[1];
        if (argc > 2) ui.folder = argv[2];
        plan_test(ui, half != "--plan2", half != "--plan1");
        std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
        return failures != 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--layout") {
        if (argc > 2) ui.folder = argv[2];
        layout_test(ui);
        std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
        return failures != 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--quiet") {
        if (argc > 2) ui.folder = argv[2];
        quiet_test(ui);
        std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
        return failures != 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--habits") {
        if (argc > 2) ui.folder = argv[2];
        habits_test(ui);
        std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
        return failures != 0;
    }
    // Everything but those: so the parts can run at the same time.
    const bool rest = argc > 1 && std::string(argv[1]) == "--rest";
    if (argc > (rest ? 2 : 1)) ui.folder = argv[rest ? 2 : 1];

    // ---- 1. Two ways to move ----
    CHECK_FEN(START_FEN);
    ui.click("e2"); ui.picture("selected");
    ui.click("e4");
    CHECK_FEN("rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1");
    CHECK(ui.status() == "Black to move");
    ui.drag("d7", "d5");
    const char* afterD5 = "rnbqkbnr/ppp1pppp/8/3p4/4P3/8/PPPP1PPP/RNBQKBNR w KQkq d6 0 2";
    CHECK_FEN(afterD5);
    ui.press(ui.center("e4")); ui.move(ui.center("e4") + QPointF(20, -30)); ui.picture("dragging");
    ui.release(ui.center("e4"));
    CHECK_FEN(afterD5);  // dropped where it came from

    // ---- 2. What must not move ----
    ui.drag("e4", "e6"); CHECK_FEN(afterD5);                      // not legal
    ui.click("a1");                                               // (let go of e4)
    ui.drag("g8", "f6"); CHECK_FEN(afterD5);                      // not Black's turn
    ui.drag("e3", "e4"); CHECK_FEN(afterD5);                      // nothing there
    ui.drag_to_point("e4", { -5, -5 }); CHECK_FEN(afterD5);       // dropped outside the board
    ui.click("d3");                                               // (let go of e4)
    ui.click("e4"); ui.click("e4"); ui.click("d5"); CHECK_FEN(afterD5);  // clicking it again lets go
    ui.click("e4");
    ui.mouse(QEvent::MouseButtonPress, ui.center("d5"), Qt::RightButton);
    ui.mouse(QEvent::MouseButtonRelease, ui.center("d5"), Qt::RightButton);
    ui.click("d5"); CHECK_FEN(afterD5);                           // the right button lets go
    const QPointF e4 = ui.center("e4");                           // a shaky click is still a click
    ui.press(e4); ui.move(e4 + QPointF(1, 1)); ui.release(e4 + QPointF(1, 1)); ui.click("d5");
    CHECK_FEN("rnbqkbnr/ppp1pppp/8/3P4/8/8/PPPP1PPP/RNBQKBNR b KQkq - 0 2");

    // ---- 3. Back and forward ----
    ui.back(); CHECK_FEN(afterD5);
    ui.back(2); CHECK_FEN(START_FEN);
    CHECK(!ui.action("Back")->isEnabled());
    ui.forward(2); CHECK_FEN(afterD5);
    CHECK(ui.action("Forward")->isEnabled());
    ui.click("b1"); ui.click("c3");  // another move: a variation
    CHECK(ui.action("Forward")->isEnabled());  // at its end the engine's line goes on (see 12e)
    ui.button("Starting position")->click(); CHECK_FEN(START_FEN);
    CHECK(!ui.action("Back")->isEnabled());

    // ---- 4. Selecting another piece instead ----
    ui.click("b1"); ui.click("g1"); ui.click("f3");
    CHECK_FEN("rnbqkbnr/pppppppp/8/8/8/5N2/PPPPPPPP/RNBQKB1R b KQkq - 1 1");

    // ---- 5. Castling and en passant ----
    ui.load("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1");
    ui.drag("e1", "g1"); ui.drag("e8", "c8");
    CHECK_FEN("2kr3r/8/8/8/8/8/8/R4RK1 w - - 2 2");
    ui.load("4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1");
    ui.click("e5"); ui.picture("en_passant"); ui.click("d6");
    CHECK_FEN("4k3/8/3P4/8/8/8/8/4K3 b - - 0 1");

    // ---- 6. Promotion: it asks, and waits ----
    const char* promoting = "1r2k3/P7/8/8/8/8/8/4K3 w - - 0 1";
    ui.load(promoting);
    ui.drag("a7", "b8"); ui.picture("promotion");
    CHECK_FEN(promoting);
    ui.click("h4"); CHECK_FEN(promoting);            // a click elsewhere cancels
    ui.click("a7"); ui.click("a8"); ui.click("a8");  // the queen is on the square itself
    CHECK_FEN("Qr2k3/8/8/8/8/8/8/4K3 b - - 0 1");
    for (const auto& [square, letter] : { std::pair{ "b7", 'R' }, { "b6", 'B' }, { "b5", 'N' } }) {
        ui.load(promoting);
        ui.drag("a7", "b8"); ui.click(square);
        CHECK(ui.fen().starts_with(std::string("1") + letter + "2k3/"));
    }
    ui.load("4k3/8/8/8/8/8/p7/4K3 b - - 0 1");       // Black's choices go upwards
    ui.click("a2"); ui.click("a1"); ui.click("a1");
    CHECK_FEN("4k3/8/8/8/8/8/8/q3K3 w - - 0 2");
    CHECK(ui.status() == "White to move, in check");

    // ---- 7. The board turned around ----
    ui.button("Starting position")->click();
    ui.button("Flip board")->click(); ui.flipped = true;
    ui.drag("e2", "e4"); ui.click("g8"); ui.click("f6"); ui.picture("flipped");
    CHECK_FEN("rnbqkb1r/pppppppp/5n2/8/4P3/8/PPPP1PPP/RNBQKBNR w KQkq - 1 2");
    ui.load(promoting);
    ui.drag("a7", "b8"); ui.click("b5");             // the choices turn around too
    CHECK(ui.fen().starts_with("1N2k3/"));
    ui.button("Flip board")->click(); ui.flipped = false;

    // ---- 8. How games end ----
    ui.button("Starting position")->click();
    ui.drag("f2", "f3"); ui.drag("e7", "e5"); ui.drag("g2", "g4"); ui.drag("d8", "h4"); ui.picture("checkmate");
    CHECK(ui.status() == "Checkmate, Black wins");
    ui.drag("e1", "f2"); CHECK(ui.status() == "Checkmate, Black wins");
    ui.load("7k/5Q2/8/8/8/8/8/K7 b - - 0 1"); CHECK(ui.status() == "Draw by stalemate");
    ui.load("7k/8/8/8/8/8/8/KB6 w - - 0 1"); CHECK(ui.status().starts_with("Draw: neither side"));
    ui.button("Starting position")->click();
    for (int i = 0; i < 2; ++i) { ui.drag("g1", "f3"); ui.drag("g8", "f6"); ui.drag("f3", "g1"); ui.drag("f6", "g8"); }
    CHECK(ui.status() == "White to move (draw by threefold repetition)");

    // ---- 9. Other sizes: the squares move, and the mouse must follow ----
    for (const QSize size : { QSize(900, 450), QSize(400, 700), QSize(1300, 1000) }) {
        ui.window.resize(size);
        QCoreApplication::processEvents();
        ui.button("Starting position")->click();
        ui.drag("a2", "a4"); ui.drag("h7", "h5");
        CHECK_FEN("rnbqkbnr/ppppppp1/8/7p/P7/8/1PPPPPPP/RNBQKBNR w KQkq h6 0 2");
    }

    // ---- 10. The engine: it answers, and about the right position ----
    ui.window.resize(720, 860);
    ui.button("Starting position")->click();
    CHECK(ui.wait_for_depth(8)); ui.picture("engine");
    CHECK(!ui.best().mate && std::abs(ui.best().score) < 100);
    CHECK(ui.bar->white_share() > 0.3 && ui.bar->white_share() < 0.7);
    CHECK(ui.shows("Depth ") && ui.shows("1. "));
    ui.drag("e2", "e4"); ui.drag("e7", "e5"); ui.drag("g1", "f3");
    CHECK(ui.wait_for_depth(8)); ui.picture("engine_black");
    CHECK(ui.shows("2... "));  // it knows the moves so far
    ui.button("Flip board")->click(); ui.picture("engine_flipped"); ui.button("Flip board")->click();

    // Scores are from White's view, whoever is to move.
    ui.load("4k3/8/8/8/8/8/8/Q3K3 b - - 0 1");
    CHECK(ui.wait_for_depth(5)); CHECK(ui.best().score > 0); CHECK(ui.bar->white_share() > 0.9);
    const char* whiteMates = "6k1/5ppp/8/8/8/8/8/R3K3 w - - 0 1";
    const char* blackMates = "r3k3/8/8/8/8/8/5PPP/6K1 b - - 0 1";
    ui.load(whiteMates);
    CHECK(ui.wait_for_depth(3)); ui.picture("engine_mate");
    CHECK(ui.shows("#1") && ui.shows("1. Ra8#")); CHECK(ui.bar->white_share() == 1 && ui.bar->text() == "#1");
    ui.load(blackMates);
    CHECK(ui.wait_for_depth(3));
    CHECK(ui.shows("#-1") && ui.shows("1... Ra1#")); CHECK(ui.bar->white_share() == 0 && ui.bar->text() == "#1");

    // Change the position faster than the engine can follow: no answer may
    // be about an old one, and the last position must still get its answer.
    ui.staleAnswer = false;
    for (int i = 0; i < 300; ++i) {
        ui.load(i % 2 ? blackMates : whiteMates);
        if (i % 3 == 0) run_for(i % 7);
    }
    CHECK(ui.wait_for_depth(3)); CHECK(ui.best().mate && ui.best().score == -1);
    CHECK(!ui.staleAnswer);

    // Several lines: as many as asked for, or as many as there are moves.
    QSpinBox* lineCount = ui.window.findChild<QSpinBox*>();
    ui.button("Starting position")->click();
    for (const int count : { 1, 5, 2, 3 }) {
        lineCount->setValue(count);
        CHECK(ui.wait_for_depth(7)); CHECK(int(ui.last.lines.size()) == count); CHECK(ui.rows_used() == count);
        if (count == 5) ui.picture("lines_5");
    }
    ui.load("7k/5K2/8/8/8/8/P7/8 b - - 0 1");      // only Kh7: the other rows must be emptied
    CHECK(ui.wait_for_depth(5)); CHECK(ui.rows_used() == 1); ui.picture("lines_1_move");
    ui.load("r1bqkbnr/pppp1ppp/2n5/4p3/2B1P3/5Q2/PPPP1PPP/RNB1K1NR w KQkq - 0 1");  // Qxf7#, and then nothing as good
    CHECK(ui.wait_for_depth(6)); CHECK(ui.rows_used() == 3); CHECK(ui.best().mate); ui.picture("lines_mate");
    CHECK(!ui.badLines);

    // ---- 11. When it must rest ----
    ui.load(whiteMates);
    ui.drag("a1", "a8");
    CHECK(ui.status() == "Checkmate, White wins"); CHECK(ui.bar->text() == "1-0");
    run_for(100); int before = ui.answers; run_for(300);
    CHECK(ui.answers == before); CHECK(ui.bar->text() == "1-0");
    ui.back(); CHECK(ui.wait_for_depth(3));
    ui.button("Starting position")->click(); CHECK(ui.wait_for_depth(5));
    ui.button("Engine")->click();
    before = ui.answers; ui.drag("e2", "e4"); run_for(300); ui.picture("engine_off");
    CHECK(ui.answers == before); CHECK(!ui.shows("Depth ")); CHECK(ui.bar->text().isEmpty());
    ui.button("Engine")->click(); CHECK(ui.wait_for_depth(5));

    // ---- 12. When it goes wrong ----
    ui.engine->findChild<QProcess*>()->kill();
    CHECK(wait_until([&] { return ui.shows("stopped unexpectedly"); }));
    CHECK(!ui.button("Engine")->isChecked());
    ui.button("Engine")->click(); CHECK(ui.wait_for_depth(5));  // a new one
    {
        Ui broken(QCoreApplication::applicationDirPath() + "/no_such_engine");
        CHECK(wait_until([&] { return broken.shows("couldn't be started"); }));
        broken.drag("e2", "e4");
        CHECK(broken.status() == "Black to move");  // the rest of the window still works
        broken.button("Engine")->click();
        CHECK(wait_until([&] { return !broken.button("Engine")->isChecked(); }));
    }

    // ---- 12c. Clicking a move in the engine's lines, and quick grades ----
    {
        ui.button("Starting position")->click();
        CHECK(ui.wait_for_depth(8));
        run_for(100);  // drawn once, so the rows know where their moves are
        QLabel* row = ui.window.findChildren<QLabel*>("line").at(0);
        // Where the second move of the row is, worked out like the row does it.
        const QStringList words = row->text().split(' ', Qt::SkipEmptyParts);
        double x = 0;
        int moves = 0;
        QPointF second;
        for (const QString& word : words) {
            const int wide = row->fontMetrics().horizontalAdvance(word);
            if (!word.endsWith('.') && ++moves == 2) {
                second = { x + wide / 2.0, row->height() / 2.0 };
                break;
            }
            x += wide + row->fontMetrics().horizontalAdvance(' ');
        }
        const std::string expected = (words[0] + " " + words[1] + " " + words[2]).toStdString();  // "1. e4 e5"
        QMouseEvent press(QEvent::MouseButtonPress, second, row->mapToGlobal(second), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(row, &press);
        CHECK(ui.move_text() == expected);  // both moves played, and we are after the second
        CHECK(ui.fen().find(" w ") != std::string::npos);

        // A queen against a rook, and the queen goes where the rook takes it.
        ui.load("3r2k1/5ppp/8/8/8/8/5PPP/3Q2K1 w - - 0 1");
        CHECK(ui.wait_for_depth(12));
        ui.drag("d1", "d7");
        CHECK(ui.shows("Looking at it"));  // for a moment
        CHECK(wait_until([&] { return ui.shows("1. Qd7 is a blunder"); }));
        CHECK(ui.label_text("verdict").startsWith("From "));
        // The same in a variation: another move instead, and back to the blunder.
        ui.back(); ui.drag("d1", "f3");
        CHECK(ui.move_text() == "1. Qd7\n1. Qf3");
        CHECK(wait_until([&] { return ui.shows("1. Qf3 is"); })); CHECK(!ui.shows("1. Qf3 is a blunder"));
        ui.click_move(1); CHECK(ui.shows("1. Qd7 is a blunder"));  // remembered
        run_for(300); ui.picture("quick_grade");
    }

    // ---- 12e. Forward at the end of a variation goes on with the engine's best line ----
    {
        ui.button("Starting position")->click();
        ui.drag("e2", "e4"); ui.drag("e7", "e5");                            // moves 1 and 2
        CHECK(!ui.action("Forward")->isEnabled());                           // the end of the game itself: nothing to add
        ui.back(); ui.drag("c7", "c5");                                      // 3, a variation
        CHECK(ui.action("Forward")->isEnabled());
        CHECK(ui.wait_for_depth(12));
        // Pressed quickly, it follows the line it had, not first thoughts about each new position.
        // (A line can be cut short for a moment. A deeper look gives a longer one.)
        for (int i = 0; i < 40 && ui.best().moves.size() < 4; ++i) run_for(150);
        const std::vector<Move> best = ui.best().moves;
        CHECK(best.size() >= 4);
        Board expected;
        expected.set_fen(ui.fen());
        for (std::size_t i = 0; i < 4 && i < best.size(); ++i) { ui.forward(); expected.make_move(best[i]); CHECK(ui.fen() == expected.fen()); }
        // Back and forward again: along the same moves, and none are added.
        const std::string moves = ui.move_text();
        ui.back(3); ui.forward(3); CHECK(ui.fen() == expected.fen()); CHECK(ui.move_text() == moves);
        // Held down, with the engine answering meanwhile, it goes on and on.
        for (int i = 0; i < 60; ++i) { ui.forward(); run_for(30); }
        std::printf("forward along the engine's line: %s\n", ui.move_text().c_str());
        CHECK(ui.move_text().size() > moves.size() + 100);
        // Where the variation began, forward still goes on with the game.
        ui.click_move(1); ui.forward(); CHECK(ui.fen().starts_with("rnbqkbnr/pppp1ppp/8/4p3/4P3/8")); CHECK(!ui.action("Forward")->isEnabled());

        // Without the engine and anything it said, there's nothing to follow.
        ui.button("Engine")->click();
        ui.back(); ui.drag("a7", "a6"); CHECK(!ui.action("Forward")->isEnabled());
        ui.button("Engine")->click(); CHECK(ui.action("Forward")->isEnabled());

        // The end of the game on the board is the end of the line.
        ui.load("6k1/5ppp/8/1p6/8/8/8/R3K3 w - - 0 1");
        ui.drag("e1", "e2"); ui.back(); ui.drag("e1", "d1"); ui.drag("b5", "b4");  // now Ra8 is mate
        CHECK(ui.wait_for_depth(5));
        ui.forward(); CHECK(ui.status() == "Checkmate, White wins"); CHECK(!ui.action("Forward")->isEnabled());
    }

    // ---- 12d. Pasting a game: the box in the Games tab, and the button on an empty list ----
    {
        auto* box = ui.window.findChild<QPlainTextEdit*>("paste");
        auto* tabs = ui.window.findChild<QTabWidget*>();
        ui.button("Starting position")->click();
        CHECK(ui.button("Paste a game")->isVisible());  // nothing to show yet
        run_for(200); ui.picture("empty_moves");
        // Letters typed into the box stay there: A isn't "back" in it.
        QKeyEvent key(QEvent::ShortcutOverride, Qt::Key_A, Qt::NoModifier, "a");
        QCoreApplication::sendEvent(box, &key);
        CHECK(key.isAccepted());

        ui.button("Analyze")->click();
        CHECK(ui.shows("First paste a game"));
        box->setPlainText("hello there");
        ui.button("Analyze")->click(); CHECK(ui.shows("isn't a game")); CHECK(ui.move_text() == "");
        box->setPlainText("[White \"Me\"]\n\n1. e4 e5 2. Nf3 Nc6 *");
        CHECK(!ui.shows("isn't a game"));  // that was about the old text
        tabs->setCurrentIndex(2); run_for(200); ui.picture("paste_box");
        ui.button("Analyze")->click();
        CHECK(ui.move_text() == "1. e4 e5 2. Nf3 Nc6"); CHECK(box->toPlainText().isEmpty()); CHECK(tabs->currentIndex() == 0);
        CHECK(!ui.button("Paste a game")->isVisible());
        box->setPlainText("6k1/5ppp/8/8/8/8/8/R3K3 w - - 0 1");  // a position works too
        ui.button("Analyze")->click(); CHECK_FEN("6k1/5ppp/8/8/8/8/8/R3K3 w - - 0 1");
        box->setPlainText("1. e4 e5 2. Qh5 Ke7 3. Qxe5#");
        ui.button("Review")->click(); CHECK(ui.move_text() == "1. e4 e5 2. Qh5 Ke7 3. Qxe5#");
        CHECK(wait_until([&] { return !ui.window.findChild<Reviewer*>()->running(); }, 120000));
        CHECK(ui.moves->text().contains("Ke7??"));

        // The button pastes what was copied. (Your own clipboard comes back after.)
        QClipboard* clipboard = QGuiApplication::clipboard();
        const QString yours = clipboard->text();
        ui.button("Starting position")->click();
        clipboard->setText("1. d4 d5 *");
        ui.button("Paste a game")->click(); CHECK(ui.move_text() == "1. d4 d5");
        ui.button("Starting position")->click();
        clipboard->setText("no moves here");
        ui.button("Paste a game")->click(); CHECK(ui.move_text() == ""); CHECK(tabs->currentIndex() == 2);
        CHECK(ui.shows("isn't a game or a position"));
        clipboard->setText(yours);
        tabs->setCurrentIndex(0);
    }

    // ---- 12a. W A S D step through the moves like the arrow keys ----
    {
        const auto keys = [&](const char* name) {
            const QList<QKeySequence> all = ui.action(name)->shortcuts();
            QStringList text;
            for (const QKeySequence& k : all) text << k.toString();
            return text;
        };
        CHECK(keys("Back").contains("A") && keys("Forward").contains("D"));
        CHECK(keys("To the start").contains("W") && keys("To the end").contains("S"));
        // There is no menu bar, so the keys only work for what belongs to the window itself.
        CHECK(!ui.window.findChild<QMenuBar*>());
        for (const char* name : { "New game", "Open...", "Save", "Save as...", "Copy game", "Paste game or position", "Back", "Make a game plan", "Delete from here on" })
            CHECK(!keys(name).isEmpty() && ui.window.actions().contains(ui.action(name)));
    }

    // ---- 13. The move list ----
    ui.window.resize(1100, 860);
    ui.button("Starting position")->click(); CHECK(ui.move_text() == "");
    ui.drag("e2", "e4"); ui.drag("e7", "e5"); ui.drag("g1", "f3"); ui.drag("b8", "c6");  // moves 1 to 4
    CHECK(ui.move_text() == "1. e4 e5 2. Nf3 Nc6");
    ui.back(2); ui.drag("f2", "f4"); ui.drag("e5", "f4");                                // 5 and 6
    CHECK(ui.move_text() == "1. e4 e5 2. Nf3\n2. f4 exf4\n2... Nc6");
    ui.back(); ui.forward(); CHECK(ui.fen().starts_with("rnbqkbnr/pppp1ppp/8/8/4Pp2"));    // inside the variation: on in it
    ui.back(2); ui.forward(); CHECK(ui.fen().starts_with("rnbqkbnr/pppp1ppp/8/4p3/4P3/5N2"));  // back where it began: on with the game
    ui.forward(); CHECK(ui.fen().starts_with("r1bqkbnr/pppp1ppp/2n5"));
    ui.click_move(6); ui.click_move(2); ui.forward(); CHECK(ui.fen().starts_with("rnbqkbnr/pppp1ppp/8/4p3/4P3/5N2"));  // also after a click
    ui.back(2); ui.drag("c7", "c5"); ui.back(); ui.drag("e7", "e5"); ui.drag("g1", "f3");   // 7; and two that are there already
    CHECK(ui.move_text() == "1. e4 e5\n1... c5\n2. Nf3\n2. f4 exf4\n2... Nc6");
    ui.click_move(7); CHECK_FEN("rnbqkbnr/pp1ppppp/8/2p5/4P3/8/PPPP1PPP/RNBQKBNR w KQkq c6 0 2");
    ui.click_move(6); CHECK(!ui.action("To the end")->isEnabled()); ui.picture("moves");
    ui.click_move(4); CHECK_FEN("r1bqkbnr/pppp1ppp/2n5/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R w KQkq - 2 3");
    CHECK(!ui.action("Make this the main line")->isEnabled());
    CHECK(ui.wait_for_depth(4)); CHECK(ui.shows("3. "));
    // The review's icons are swapped right in the text, not written anew with
    // the whole list. After icons come, change and go, the text must be the
    // same as written anew, and a click on each move must still find it.
    {
        const Game game = read_pgn("1. e4 e5 2. Nf3 (2. f4 exf4 3. Nf3 {a comment} g5 (3... d5 4. exd5)) 2... Nc6 3. Bb5 a6").game;
        // The text, with each icon written as its name.
        const auto contents = [](const MovesWidget& list) {
            QString all;
            for (QTextBlock row = list.document()->begin(); row.isValid(); row = row.next()) {
                for (auto piece = row.begin(); !piece.atEnd(); ++piece) {
                    const QTextFragment part = piece.fragment();
                    all += part.charFormat().isImageFormat() ? "[" + part.charFormat().toImageFormat().name() + "]" : part.text();
                }
                all += '\n';
            }
            return all;
        };
        MovesWidget swapped, fresh;
        for (MovesWidget* list : { &swapped, &fresh }) {
            list->setAttribute(Qt::WA_DontShowOnScreen);
            list->resize(420, 400);
            list->show();
        }
        swapped.set_game(game);
        int clicked = -1;
        QObject::connect(&swapped, &MovesWidget::move_clicked, [&](int node) { clicked = node; });
        const std::vector<std::unordered_map<int, Grade>> steps = {
            { { 1, Grade::BEST }, { 4, Grade::BLUNDER }, { 9, Grade::GOOD } },
            { { 1, Grade::MISTAKE }, { 2, Grade::BOOK }, { 5, Grade::GREAT }, { 10, Grade::BRILLIANT } },  // changed, new, gone
            {},
            { { 3, Grade::INACCURACY }, { 6, Grade::EXCELLENT }, { 11, Grade::BEST } },
        };
        for (const auto& grades : steps) {
            swapped.set_grades(grades);
            fresh.set_grades(grades);
            fresh.set_game(game);
            CHECK(contents(swapped) == contents(fresh));
            for (int node = 1; node <= 12; ++node) {
                if (swapped.move_rect(node).isEmpty()) continue;
                clicked = -1;
                const QPointF at = swapped.move_rect(node).center();
                QMouseEvent press(QEvent::MouseButtonPress, at, swapped.viewport()->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QCoreApplication::sendEvent(swapped.viewport(), &press);
                CHECK(clicked == node);
            }
        }
        CHECK(contents(swapped).contains("[grade:"));
    }
    // Clicks beside the text do nothing.
    { QMouseEvent press(QEvent::MouseButtonPress, QPointF(5, ui.moves->viewport()->height() - 5), QPointF(), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
      const std::string fenBefore = ui.fen(); QCoreApplication::sendEvent(ui.moves->viewport(), &press); CHECK(ui.fen() == fenBefore); }
    ui.action("To the start")->trigger(); CHECK_FEN(START_FEN);
    ui.action("To the end")->trigger(); CHECK(ui.fen().starts_with("r1bqkbnr/pppp1ppp/2n5"));
    // The right mouse button goes to the move and opens the menu there.
    { const QPoint at = ui.moves->move_rect(5).center(); QContextMenuEvent event(QContextMenuEvent::Mouse, at, ui.moves->viewport()->mapToGlobal(at));
      QCoreApplication::sendEvent(ui.moves->viewport(), &event);
      int menus = 0;
      for (QMenu* menu : ui.window.findChildren<QMenu*>()) if (menu->isVisible()) { ++menus; CHECK(menu->title() == "&Moves"); menu->close(); }
      CHECK(menus == 1); }
    CHECK(ui.fen().starts_with("rnbqkbnr/pppp1ppp/8/4p3/4PP2"));
    ui.action("Make this the main line")->trigger();
    CHECK(ui.move_text() == "1. e4 e5\n1... c5\n2. f4\n2. Nf3 Nc6\n2... exf4");
    ui.click_move(2); ui.action("Delete from here on")->trigger();
    CHECK(ui.move_text() == "1. e4 c5"); CHECK_FEN("rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1");
    ui.button("Show")->click(); CHECK(ui.move_text() == "1. e4 c5");  // the same position: keeps the game

    // ---- 14. Files ----
    QTemporaryDir folder;
    const QString path = folder.filePath("games.pgn");
    const auto write = [&](const QByteArray& bytes) { QFile f(path); CHECK(f.open(QIODevice::WriteOnly)); f.write(bytes); };
    const auto read = [&] { QFile f(path); CHECK(f.open(QIODevice::ReadOnly)); return f.readAll().toStdString(); };
    const std::string one = "[White \"M\xC3\xBCller\"]\n[Black \"B\"]\n[Result \"1-0\"]\n\n1.e4   {kept  as it is} e5 1-0\n";
    const std::string three = "[Event \"Broken\"]\n\n1. d4 d5 2. Kd3 e6 *\n";
    write(QByteArray::fromStdString("\xEF\xBB\xBF" + one + "\n[White \"C\"]\n[Black \"D\"]\n[Date \"1999.01.02\"]\n\n1. c4 {[%clk 0:01] Nice (e.g. 1... e5) } c5 2. g3! (2. b3 b6 (2... e5 $14)) 2... g6 1/2-1/2\n\n" + three).replace("\n", "\r\n"));
    CHECK(ui.window.open_file(path));
    CHECK(ui.games->isVisible() && ui.games->count() == 3); CHECK_FEN(START_FEN); CHECK(!ui.window.isWindowModified());
    CHECK(ui.games->item(0)->text() == u"1. M\u00FCller \u2013 B, 1-0"); CHECK(ui.window.windowTitle() == "games.pgn[*] - Chess analysis");
    ui.games->setCurrentRow(1);
    CHECK(ui.shows("(1999)")); ui.action("To the end")->trigger(); ui.picture("file");
    CHECK(ui.moves->text() == u"1. c4 Nice (e.g. 1... e5) 1... c5 2. g3!\n2. b3 b6 (2... e5 \u2A72)\n2... g6");
    ui.drag("f1", "g2"); CHECK(ui.window.isWindowModified());
    ui.games->setCurrentRow(0); ui.games->setCurrentRow(1);
    CHECK(ui.move_text().ends_with("2... g6 3. Bg2")); CHECK(ui.window.isWindowModified());  // the change is still there
    // Questions about unsaved changes.
    answer_next(QMessageBox::Cancel); ui.button("Starting position")->click(); CHECK(questions == 1); CHECK(ui.move_text().ends_with("3. Bg2"));
    answer_next(QMessageBox::Cancel); CHECK(!ui.window.close()); CHECK(questions == 2); CHECK(ui.window.isVisible());
    answer_next(QMessageBox::Save); ui.button("Starting position")->click(); CHECK(questions == 3);
    CHECK(ui.move_text() == ""); CHECK(!ui.games->isVisible()); CHECK(ui.window.windowTitle() == "Chess analysis");
    { const std::string saved = read();   // only the game that was changed is written anew
      CHECK(saved.starts_with(one + "\n[Event \"?\"]")); CHECK(saved.ends_with("\n" + three));
      CHECK(saved.find("1. c4 {[%clk 0:01] Nice (e.g. 1... e5)} 1... c5 2. g3 $1 (2. b3 b6 (2... e5\n$14)) 2... g6 3. Bg2 1/2-1/2\n") != std::string::npos); }
    CHECK(ui.window.open_file(path)); CHECK(ui.games->count() == 3);
    ui.games->setCurrentRow(2); CHECK(ui.status().starts_with("Not everything could be read: move 2: 'Kd3'")); CHECK(ui.move_text() == "1. d4 d5");
    ui.drag("e2", "e3"); CHECK(ui.window.isWindowModified());
    answer_next(QMessageBox::Discard); ui.button("Starting position")->click(); CHECK(questions == 4); CHECK(ui.move_text() == "");
    CHECK(read().ends_with(three));
    // Files that aren't what they should be leave everything alone.
    ui.drag("e2", "e4");
    write("Dear diary, today nothing happened."); CHECK(!ui.window.open_file(path)); CHECK(ui.status() == "There are no games in this file");
    write(""); CHECK(!ui.window.open_file(path)); CHECK(!ui.window.open_file(folder.filePath("missing.pgn"))); CHECK(ui.move_text() == "1. e4");
    write("[White \"Andr\xE9\"]\n\n1. e4 *\n"); CHECK(ui.window.open_file(path)); CHECK(ui.shows("Andr\xC3\xA9"));  // Latin-1
    CHECK(!ui.games->isVisible());
    CHECK(ui.window.open_text("1. e4 c5")); CHECK(ui.move_text() == "1. e4 c5");
    ui.drag("d2", "d4"); CHECK(!ui.window.isWindowModified());  // no file: nothing to ask about
    CHECK(ui.window.save_file(path)); CHECK(read().ends_with("\n\n1. e4 (1. d4) 1... c5 *\n"));
    // ---- 14b. Games from an account (what the sites send, without the internet) ----
    CHECK(chesscom_months(R"({"archives":["https://x/2026/11","https://x/2026/12"]})") == QStringList({ "https://x/2026/11", "https://x/2026/12" }));
    CHECK(chesscom_months("not json").isEmpty());
    { const std::vector<std::string> month = chesscom_games(R"({"games":[{"rules":"chess","pgn":"first"},{"rules":"chess960","pgn":"x"},)"
                                                           R"({"rules":"chess","pgn":"last"}]})");
      CHECK(month == (std::vector<std::string>{ "last", "first" })); }  // newest first, no Chess960
    CHECK(valid_account_name("Hikaru") && valid_account_name("my-name_2")); CHECK(!valid_account_name("a b") && !valid_account_name("x/../y") && !valid_account_name(""));
    CHECK(time_control_text("600") == "Rapid 10 min"); CHECK(time_control_text("180+2") == "Blitz 3|2"); CHECK(time_control_text("60") == "Bullet 1 min");
    CHECK(time_control_text("90+1") == "Bullet 1.5|1"); CHECK(time_control_text("1/86400") == "Daily"); CHECK(time_control_text("-").isEmpty());
    CHECK(time_control_text("5400+30") == "Classical 90|30"); CHECK(time_control_text("15") == "Bullet 15 s");
    { const std::string won = "[Date \"2026.12.01\"]\n[White \"Hikaru\"]\n[Black \"Other\"]\n[Result \"1-0\"]\n[WhiteElo \"3440\"]\n[BlackElo \"2730\"]\n"
                              "[TimeControl \"300\"]\n\n1. e4 e5 1-0\n";
      const std::string lost = "[White \"Other\"]\n[Black \"hikaru\"]\n[Result \"1-0\"]\n[TimeControl \"180+2\"]\n\n1. d4 d5 1-0\n";
      if (ui.board->is_flipped()) ui.button("Flip board")->click();
      ui.window.open_account_games({ won, lost }, "Hikaru", "Chess.com");
      CHECK(ui.games->isVisible() && ui.games->count() == 2);
      CHECK(ui.games->item(0)->text() == u"1. Hikaru (3440) \u2013 Other (2730), 1-0\n2026.12.01 \u00B7 Blitz 5 min \u00B7 Won");
      CHECK(ui.games->item(1)->text() == u"2. Other \u2013 hikaru, 1-0\nBlitz 3|2 \u00B7 Lost");  // names in any case
      CHECK(ui.window.windowTitle() == "Hikaru on Chess.com[*] - Chess analysis"); CHECK(!ui.board->is_flipped());
      ui.games->setCurrentRow(1); CHECK(ui.board->is_flipped()); CHECK(ui.move_text() == "1. d4 d5");  // Hikaru had Black
      ui.games->setCurrentRow(0); CHECK(!ui.board->is_flipped());
      ui.picture("account");
      ui.button("Starting position")->click(); CHECK(ui.window.windowTitle() == "Chess analysis");

      // The program starts with the games of the account asked for last. The
      // internet is out of reach here: everything goes to a proxy that isn't there.
      QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", 1));
      auto* online = ui.window.findChild<OnlineGames*>();
      QPushButton* ask = ui.button("Games from Chess.com or Lichess...");
      const auto arrive = [&](const std::vector<std::string>& found) { online->stop(); Q_EMIT online->games_ready(found); };
      CHECK(!last_account()); ui.window.load_last_account(); CHECK(!online->busy() && ask->isEnabled());  // never asked for any
      QPushButton* refresh = ui.button("Refresh"); CHECK(refresh->isHidden());
      ui.action("Refresh the games")->trigger(); CHECK(!online->busy());
      // Ask for some, in the window that Ctrl+L opens.
      QTimer::singleShot(0, [] {
          QWidget* dialog = QApplication::activeModalWidget();
          const QList<QComboBox*> lists = dialog->findChildren<QComboBox*>();
          lists[0]->setCurrentIndex(1); lists[1]->setCurrentIndex(2);
          dialog->findChild<QLineEdit*>()->setText("Hikaru");
          dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
      });
      ask->click(); CHECK(online->busy());
      { const std::optional<AccountChoice> last = last_account();
        CHECK(last && last->site == Site::LICHESS && last->name == "Hikaru" && last->count == 100); }
      CHECK(wait_until([&] { return !online->busy(); })); CHECK(QString::fromStdString(ui.status()).startsWith("Couldn't reach Lichess: ")); CHECK(ask->isEnabled());
      // The next time it starts: they open by themselves.
      ui.window.load_last_account(); CHECK(online->busy()); CHECK(ui.status() == "Loading the games of Hikaru from Lichess...");
      arrive({ won, lost }); CHECK(ui.games->isVisible() && ui.games->count() == 2); CHECK(ui.move_text() == "1. e4 e5"); CHECK(ask->isEnabled());
      CHECK(ui.window.windowTitle() == "Hikaru on Lichess[*] - Chess analysis"); CHECK(ui.status() == "2 games of Hikaru from Lichess");
      // But not over something you began while they were coming: a move, a position, a game.
      const auto stays = [&](auto begin) {
          ui.button("Starting position")->click(); ui.window.load_last_account(); begin();
          const std::string moves = ui.move_text(), fen = ui.fen();
          arrive({ won, lost }); CHECK(ui.move_text() == moves && ui.fen() == fen); CHECK(!ui.games->isVisible());
          CHECK(QString::fromStdString(ui.status()).startsWith("The games of Hikaru weren't opened")); CHECK(ask->isEnabled());
      };
      stays([&] { ui.drag("e2", "e4"); CHECK(ui.move_text() == "1. e4"); });
      stays([&] { ui.load("4k3/8/8/8/8/8/4P3/4K3 w - - 0 1"); });
      stays([&] { CHECK(ui.window.open_text("1. c4 c5")); });
      // No internet: it says so, and the board can be used.
      ui.button("Starting position")->click(); ui.window.load_last_account();
      CHECK(wait_until([&] { return !online->busy(); })); CHECK(QString::fromStdString(ui.status()).startsWith("Couldn't reach Lichess: ")); CHECK(ask->isEnabled());
      // Refresh: new games come on top, and the others keep the moves you added to them.
      const auto played = [](const char* site, const char* moves) {
          return std::string("[Site \"https://lichess.org/") + site + "\"]\n[White \"Hikaru\"]\n[Black \"Other\"]\n[Result \"1-0\"]\n\n" + moves + " 1-0\n"; };
      const std::string a = played("a", "1. a3 a6"), b = played("b", "1. b3 b6"), c = played("c", "1. c3 c6"), d = played("d", "1. d3 d6"), e = played("e", "1. e3 e6");
      const auto row = [&](int index) { ui.games->setCurrentRow(index); return ui.move_text(); };
      CHECK(!refresh->isHidden() && refresh->isEnabled());
      refresh->click(); CHECK(online->busy()); CHECK(!refresh->isEnabled() && !ask->isEnabled());  // no list yet: all of them
      arrive({ b, a }); CHECK(ui.games->count() == 2); CHECK(ui.move_text() == "1. b3 b6"); CHECK(refresh->isEnabled() && ask->isEnabled());
      ui.forward(); ui.drag("c7", "c5"); CHECK(ui.move_text() == "1. b3 b6\n1... c5");
      refresh->click(); CHECK(ui.games->isVisible()); CHECK(ui.move_text() == "1. b3 b6\n1... c5");  // all stays while they come
      arrive({ c, b, a }); CHECK(ui.games->count() == 3 && ui.games->currentRow() == 0); CHECK(ui.move_text() == "1. c3 c6");
      CHECK(ui.status() == "1 new game of Hikaru from Lichess"); CHECK(ui.games->item(0)->text().startsWith("1. Hikaru")); CHECK(ui.games->isVisible());
      CHECK(row(1) == "1. b3 b6\n1... c5"); CHECK(row(2) == "1. a3 a6");
      // Nothing new: the board stays where it is, with what you are doing there.
      ui.forward(); const std::string there = ui.fen(); ui.action("Refresh the games")->trigger(); CHECK(online->busy());
      arrive({ c, b, a }); CHECK(ui.status() == "No new games of Hikaru on Lichess"); CHECK(ui.games->count() == 3 && ui.games->currentRow() == 2 && ui.fen() == there);
      // Only so many come: the oldest ones stay in the list. And a long game can end after shorter ones that began later.
      refresh->click(); arrive({ e, c, d }); CHECK(ui.status() == "2 new games of Hikaru from Lichess"); CHECK(ui.games->count() == 5);
      CHECK(ui.move_text() == "1. e3 e6"); CHECK(row(1) == "1. c3 c6"); CHECK(row(2) == "1. d3 d6"); CHECK(row(3) == "1. b3 b6\n1... c5"); CHECK(row(4) == "1. a3 a6");
      // The internet is gone: the list stays. And it's about the player in the list, whoever was asked for since.
      QSettings().setValue("account/name1", "Nobody"); refresh->click(); CHECK(online->name_fetched() == "Hikaru");
      CHECK(wait_until([&] { return !online->busy(); })); CHECK(QString::fromStdString(ui.status()).startsWith("Couldn't reach Lichess: "));
      CHECK(ui.games->isVisible() && ui.games->count() == 5); CHECK(ui.move_text() == "1. a3 a6"); CHECK(refresh->isEnabled());
      QSettings().setValue("account/name1", "Hikaru");
      // Another game on the board: the list comes back.
      ui.button("Starting position")->click(); CHECK(!ui.games->isVisible()); refresh->click(); arrive({ b, a }); CHECK(ui.games->isVisible() && ui.games->count() == 2);
      // Saved as a file: that doesn't have the new ones yet.
      CHECK(ui.window.save_file(path)); CHECK(!ui.window.isWindowModified());
      refresh->click(); arrive({ b, a }); CHECK(!ui.window.isWindowModified()); refresh->click(); arrive({ c, b, a }); CHECK(ui.window.isWindowModified());
      CHECK(ui.games->count() == 3); CHECK(ui.window.save_file(path)); CHECK(read().find("1. c3 c6") != std::string::npos);
      QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::DefaultProxy));
      ui.button("Starting position")->click(); }

    // A big file, and a long game with its list scrolled to the move.
    { std::string big; for (int i = 0; i < 5000; ++i) big += "[White \"W" + std::to_string(i) + "\"]\n[Black \"B\"]\n\n1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 *\n\n";
      QElapsedTimer timer; timer.start(); CHECK(ui.window.open_text(QString::fromStdString(big))); CHECK(ui.games->count() == 5000);
      std::printf("5000 games opened in %lld ms\n", (long long)timer.elapsed()); }
    { std::string text; for (int i = 0; i < 120; ++i) text += " Nf3 Nf6 Ng1 (Nd4 e5 (d5)) Ng8";
      CHECK(ui.window.open_text(QString::fromStdString(text))); ui.action("To the end")->trigger();
      QCoreApplication::processEvents();
      int last = 0; for (int n = 1; n < 2000; ++n) if (!ui.moves->move_rect(n).isEmpty()) last = n;
      QElapsedTimer timer; timer.start(); ui.back(480); const long long ms = timer.elapsed(); CHECK_FEN(START_FEN);
      std::printf("480 steps back in %lld ms\n", ms); CHECK(ms < 5000);
      ui.action("To the end")->trigger(); ui.picture("long");
      CHECK(ui.moves->viewport()->rect().contains(ui.moves->move_rect(last - 3 > 0 ? last : 1).center()) || last == 0); }

    // ---- 15. The review ----
    auto* reviewer = ui.window.findChild<Reviewer*>();
    auto* graph = ui.window.findChild<ReviewGraph*>();
    const auto reviewButton = [&] {
        for (QPushButton* b : ui.window.findChildren<QPushButton*>())
            if (b->objectName() != "reviewPasted" && b->text().contains("review", Qt::CaseInsensitive)) return b;
        return static_cast<QPushButton*>(nullptr);
    };
    const auto point_at = [&](int index, QEvent::Type type, Qt::MouseButtons held) {
        QMouseEvent event(type, QPointF(graph->place(index).x(), 10), graph->mapToGlobal(QPointF(graph->place(index).x(), 10)),
                          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, held, Qt::NoModifier);
        QCoreApplication::sendEvent(graph, &event);
    };
    const auto review_done = [&] { return wait_until([&] { return !reviewer->running(); }, 120000); };
    reviewer->set_times(60, 60);
    ui.button("Starting position")->click();
    CHECK(!reviewButton()->isEnabled()); CHECK(!graph->isVisible());
    const char* shortGame = "1. e4 e5 2. Qh5 Ke7 3. Qxe5#";
    CHECK(ui.window.open_text(shortGame)); CHECK(reviewButton()->isEnabled());
    ui.click_move(2);
    CHECK(ui.wait_for_depth(6));
    const int depthBefore = ui.best().depth; ui.answers = 0;
    std::vector<int> looks;
    const auto counting = QObject::connect(reviewer, &Reviewer::position_done, [&](int position, const Analysis&) { looks.push_back(position); });
    reviewButton()->click();
    CHECK(reviewer->running()); CHECK(graph->isVisible()); CHECK(reviewButton()->text() == "Stop the review (0 of 5)");  // the mate needs no engine
    CHECK(review_done()); CHECK(reviewButton()->text() == "Review game");
    // Every position once, the ones around the blunder a second time, and
    // where the best move was played maybe a third time, for the second best.
    QObject::disconnect(counting);
    const auto times = [&](int position) { return std::count(looks.begin(), looks.end(), position); };
    for (int i = 0; i < 5; ++i) CHECK(times(i) >= 1 && times(i) <= 3);
    CHECK(times(3) == 2 && times(4) >= 2); CHECK(times(5) == 0);  // the mate needs no look
    CHECK(times(4) == 3);  // 3. Qxe5# was the best move: but mate is no great move, it gets its look anyway
    CHECK(reviewer->looking_closer() && reviewer->done() == reviewer->of() && int(looks.size()) == 5 + reviewer->of());
    run_for(50);
    CHECK(ui.best().depth >= depthBefore);                         // the engine on the board just went on
    CHECK(ui.move_text().find("Ke7??\n2... ") != std::string::npos);  // with something better
    CHECK(ui.moves->text().contains("Ke7??")); CHECK(!ui.window.isWindowModified());  // no file
    CHECK_FEN("rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2");                  // still where it was
    ui.click_move(4); CHECK(ui.shows("2... Ke7 is a blunder")); CHECK(ui.shows("From ")); CHECK(ui.shows(" to #1. Better was 2... ")); ui.picture("review_short");
    // Why: what the blunder allows, with the line under it. A click on a move
    // of the line goes there.
    CHECK(wait_until([&] { return ui.label_text("explanation").startsWith("White mates with 3. Qxe5#"); }, 30000));
    {
        QLabel* shown = nullptr;
        for (QLabel* l : ui.window.findChildren<QLabel*>("line"))
            if (l->isVisible() && l->text() == "3. Qxe5#") shown = l;
        CHECK(shown != nullptr);
        if (shown) {
            shown->grab();  // drawn once, so it knows where its moves are
            const QPointF at(shown->fontMetrics().horizontalAdvance("3. ") + 5, shown->height() / 2.0);
            QMouseEvent press(QEvent::MouseButtonPress, at, shown->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(shown, &press);
            CHECK(ui.status() == "Checkmate, White wins");
            ui.click_move(4);
        }
    }
    // The graph: click a move, drag to another, and it knows the end of the game.
    CHECK(graph->place(5).y() == 0); CHECK(std::abs(graph->place(0).y() - graph->height() / 2.0) < graph->height() / 5.0);
    point_at(3, QEvent::MouseButtonPress, Qt::LeftButton); CHECK(ui.status() == "Black to move"); CHECK(ui.shows("2. Qh5"));
    point_at(5, QEvent::MouseMove, Qt::LeftButton); CHECK(ui.status() == "Checkmate, White wins"); CHECK(ui.shows("3. Qxe5# is the best move")); CHECK(ui.label_text("verdict") == "1-0");
    point_at(0, QEvent::MouseMove, Qt::NoButton); CHECK(ui.status() == "Checkmate, White wins");  // just looking
    point_at(0, QEvent::MouseButtonPress, Qt::LeftButton); CHECK_FEN(START_FEN); CHECK(ui.shows("The start")); CHECK(ui.label_text("verdict").startsWith("+"));
    // Another review doesn't add things twice.
    reviewButton()->click(); CHECK(review_done()); CHECK(ui.moves->text().count("Ke7??") == 1); CHECK(!ui.moves->text().contains("????"));
    // Deleting a move: the part before it stays.
    ui.click_move(4); ui.action("Delete from here on")->trigger();
    CHECK(graph->isVisible()); CHECK(ui.shows("2. Qh5"));
    ui.click_move(1); ui.action("Delete from here on")->trigger(); CHECK(!graph->isVisible());

    // Changing things while it runs.
    const char* longer = "1. e4 e5 2. Nf3 Nc6 3. Bc4 Nd4 4. Nxe5 Qg5 5. Nxf7 Qxg2 6. Rf1 Qxe4+ 7. Be2 Nf3# 0-1";
    CHECK(ui.window.open_text(longer)); reviewButton()->click();
    CHECK(wait_until([&] { return reviewer->done() >= 4; }));
    ui.click_move(2); ui.drag("d2", "d4"); CHECK(reviewer->running());        // a variation: it goes on
    ui.action("Make this the main line")->trigger(); CHECK(!reviewer->running()); CHECK(!graph->isVisible());
    CHECK(ui.window.open_text(longer)); reviewButton()->click();
    CHECK(wait_until([&] { return reviewer->done() >= 3; })); ui.picture("review_running");
    reviewButton()->click(); CHECK(!reviewer->running()); CHECK(graph->isVisible()); CHECK(reviewButton()->text() == "Review game");
    const QString stopped = ui.moves->text(); run_for(200); CHECK(ui.moves->text() == stopped); CHECK(!stopped.contains('?'));
    reviewButton()->click(); CHECK(ui.window.open_text(shortGame)); CHECK(!reviewer->running()); run_for(200); CHECK(!graph->isVisible());
    // In a file it counts as a change, and it's saved with the game.
    write(QByteArray(longer) + "\n"); CHECK(ui.window.open_file(path)); reviewButton()->click(); CHECK(review_done());
    CHECK(ui.window.isWindowModified()); CHECK(ui.window.save_file(path));
    { const std::string saved = read(); CHECK(saved.find("Qxg2") != std::string::npos); CHECK(saved.find(" $4 (") != std::string::npos || saved.find(" $2 (") != std::string::npos); }
    ui.action("To the end")->trigger(); ui.picture("review");
    // 5. Nxf7?? loses to 5... Qxg2. (4. Nxe5 before it is only just a mistake,
    // so a quick review doesn't always say so.) The card says what Black does:
    // what it wins, or at least its best answer.
    ui.click_move(9); CHECK(ui.shows("5. Nxf7 is a "));
    CHECK(wait_until([&] { return ui.label_text("explanation").startsWith("Black"); }, 30000));
    std::printf("5. Nxf7: %s\n", ui.label_text("explanation").toStdString().c_str());
    ui.picture("review_explained");
    // Without an engine there's no review, and the rest works.
    reviewButton()->click(); wait_until([&] { return reviewer->done() >= 3; });
    reviewer->findChild<QProcess*>()->kill();
    CHECK(wait_until([&] { return !reviewer->running(); })); CHECK(ui.status() == "No review. The engine stopped unexpectedly"); CHECK(!graph->isVisible());
    reviewButton()->click(); CHECK(review_done()); CHECK(graph->isVisible());  // a new engine
    // A game of one's own can start with Black, and the engine on the board can be off.
    ui.button("Engine")->click();
    CHECK(ui.window.open_text("[FEN \"6k1/5ppp/8/8/8/8/8/R3K3 b - - 0 1\"]\n\n1... h6 2. Ra8+ Kh7")); reviewButton()->click(); CHECK(review_done());
    CHECK(!ui.shows("Depth ")); CHECK(graph->place(0).y() < graph->height() / 2.0);
    ui.button("Engine")->click();

    // ---- 16. Opening names ----
    ui.button("Starting position")->click(); CHECK(!ui.shows("Opening"));
    CHECK(ui.window.open_text("1. d4 Nf6 2. c4 g6 3. Nc3 Bg7 4. e4 d6 5. a3 a6"));
    ui.forward(6); CHECK(ui.shows("King's Indian Defence"));
    ui.action("To the end")->trigger(); CHECK(ui.shows("King's Indian Defence"));  // still that one
    ui.back(9); CHECK(ui.shows("Queen's Pawn Opening")); CHECK(!ui.shows("Indian"));

    // ---- 17. Setting up a position ----
    ui.button("Starting position")->click(); if (ui.board->is_flipped()) ui.button("Flip board")->click(); ui.flipped = false;
    ui.drag("e2", "e4");
    {
        // Opens the editor, does `what` in it, and lets it close.
        const auto in_editor = [&](auto what) {
            QTimer::singleShot(0, [&, what] {
                auto* dialog = qobject_cast<SetupDialog*>(QApplication::activeModalWidget());
                CHECK(dialog);
                if (dialog) what(dialog, dialog->findChild<SetupBoard*>());
            });
            ui.button("Set up position")->click();
        };
        const auto send = [](SetupBoard* b, QEvent::Type type, QPointF at, Qt::MouseButton button = Qt::LeftButton,
                             Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
            QMouseEvent event(type, at, b->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : button,
                              type == QEvent::MouseButtonRelease ? Qt::NoButton : button, modifiers);
            QCoreApplication::sendEvent(b, &event);
        };
        const auto at = [](SetupBoard* b, const char* name) { return b->square_rect(square_from_string(name)).center(); };
        const auto cell = [](SetupBoard* b, Color color, int i) { return b->cell_rect(color, i).center(); };
        const auto drag = [&](SetupBoard* b, QPointF from, QPointF to, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
            send(b, QEvent::MouseButtonPress, from, Qt::LeftButton, modifiers);
            send(b, QEvent::MouseMove, (from + to) / 2, Qt::LeftButton, modifiers);
            send(b, QEvent::MouseMove, to, Qt::LeftButton, modifiers);
            send(b, QEvent::MouseButtonRelease, to, Qt::LeftButton, modifiers);
        };
        const auto click = [&](SetupBoard* b, QPointF where, Qt::MouseButton button = Qt::LeftButton) {
            send(b, QEvent::MouseButtonPress, where, button);
            send(b, QEvent::MouseButtonRelease, where, button);
        };
        const auto placement = [](SetupDialog* d) { const std::string f = d->fen(); return f.substr(0, f.find(' ')); };
        const auto press = [](SetupDialog* d, const char* text) {
            for (QPushButton* b : d->findChildren<QPushButton*>())
                if (b->text() == text) { CHECK(b->isEnabled()); b->click(); return; }
            CHECK(!"no such button");
        };
        const auto analyze_enabled = [](SetupDialog* d) {
            for (QPushButton* b : d->findChildren<QPushButton*>()) if (b->text() == "Analyze") return b->isEnabled();
            return false;
        };
        const std::string afterE4 = ui.fen();

        // Cancel: nothing changes.
        in_editor([&](SetupDialog* d, SetupBoard* b) {
            CHECK(d->fen() == "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1");  // (no en passant: nobody could take)
            drag(b, at(b, "d7"), at(b, "d5"));
            CHECK(placement(d) == "rnbqkbnr/ppp1pppp/8/3p4/4P3/8/PPPP1PPP/RNBQKBNR");
            d->reject();
        });
        CHECK_FEN(afterE4); CHECK(ui.action("Back")->isEnabled());
        // Analyze without a change: the game and its moves stay.
        in_editor([&](SetupDialog* d, SetupBoard*) { press(d, "Analyze"); });
        CHECK_FEN(afterE4); CHECK(ui.action("Back")->isEnabled());

        in_editor([&](SetupDialog* d, SetupBoard* b) {
            const std::string start = "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR";
            drag(b, at(b, "d8"), cell(b, BLACK, 3));  // dropped off the board: gone
            CHECK(placement(d) == "rnb1kbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR");
            drag(b, at(b, "c8"), at(b, "c8"));        // dropped where it was: nothing
            send(b, QEvent::MouseButtonPress, at(b, "c8")); send(b, QEvent::MouseMove, at(b, "c6"));
            click(b, at(b, "c6"), Qt::RightButton);   // the right button cancels a drag
            send(b, QEvent::MouseButtonRelease, at(b, "c6"));
            CHECK(placement(d) == "rnb1kbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR");
            drag(b, cell(b, WHITE, 5), at(b, "d5"));  // a new knight, from the row
            CHECK(placement(d) == "rnb1kbnr/pppppppp/8/3N4/4P3/8/PPPP1PPP/RNBQKBNR");
            drag(b, at(b, "g1"), at(b, "h3"), Qt::ControlModifier);  // copied
            CHECK(placement(d) == "rnb1kbnr/pppppppp/8/3N4/4P3/7N/PPPP1PPP/RNBQKBNR");
            click(b, at(b, "h7"), Qt::RightButton);   // taken away
            send(b, QEvent::MouseButtonPress, at(b, "g2"), Qt::RightButton);  // a line of them
            send(b, QEvent::MouseMove, at(b, "h2"), Qt::RightButton);
            send(b, QEvent::MouseButtonRelease, at(b, "h2"), Qt::RightButton);
            const std::string before = "rnb1kbnr/ppppppp1/8/3N4/4P3/7N/PPPP1P2/RNBQKBNR";
            CHECK(placement(d) == before);

            // A piece as the tool: each click puts one down, a click on one takes it away again.
            click(b, cell(b, WHITE, 2)); CHECK(b->tool() == W_QUEEN);
            click(b, at(b, "a3")); click(b, at(b, "b3")); click(b, at(b, "b3"));
            CHECK(placement(d) == "rnb1kbnr/ppppppp1/8/3N4/4P3/Q6N/PPPP1P2/RNBQKBNR");
            send(b, QEvent::MouseButtonPress, at(b, "a4")); send(b, QEvent::MouseMove, at(b, "a5")); send(b, QEvent::MouseMove, at(b, "a6"));
            send(b, QEvent::MouseButtonRelease, at(b, "a6"));  // a line of them
            CHECK(placement(d) == "rnb1kbnr/ppppppp1/Q7/Q2N4/Q3P3/Q6N/PPPP1P2/RNBQKBNR");
            CHECK(d->problem() == "White has more than 16 pieces");
            CHECK(!analyze_enabled(d));
            if (!ui.folder.isEmpty()) d->grab().save(ui.folder + "/setup_tool.png");
            QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
            QCoreApplication::sendEvent(b, &escape);
            CHECK(b->tool() == SetupBoard::MOVE); CHECK(d->isVisible());  // the first Esc only puts the tool down
            click(b, cell(b, BLACK, 7)); CHECK(b->tool() == SetupBoard::ERASE);  // the bin
            for (const char* s : { "a3", "a4", "a5", "a6" }) click(b, at(b, s));
            click(b, cell(b, WHITE, 0)); CHECK(b->tool() == SetupBoard::MOVE);
            CHECK(placement(d) == before); CHECK(d->problem().empty()); CHECK(analyze_enabled(d));

            // One king per color: a new one moves it, and castling goes with it.
            CHECK(d->fen().find(" b KQkq ") != std::string::npos);
            drag(b, cell(b, WHITE, 1), at(b, "e3"));
            CHECK(placement(d) == "rnb1kbnr/ppppppp1/8/3N4/4P3/4K2N/PPPP1P2/RNBQ1BNR");
            CHECK(d->fen().find(" b kq ") != std::string::npos);
            // No pawn on the first or last rank.
            drag(b, at(b, "a2"), at(b, "a8"));
            drag(b, cell(b, BLACK, 6), at(b, "c1"));
            CHECK(placement(d) == "rnb1kbnr/ppppppp1/8/3N4/4P3/4K2N/PPPP1P2/RNBQ1BNR");

            press(d, "Clear board");
            CHECK(placement(d) == "8/8/8/8/8/8/8/8"); CHECK(d->problem() == "White has no king"); CHECK(!analyze_enabled(d));
            press(d, "Starting position");
            CHECK(d->fen() == START_FEN);

            // The FEN box: en passant is offered where it's possible, and only then.
            auto* fen = d->findChild<QLineEdit*>("setupFen");
            fen->setText("4k3/8/8/3pP3/8/8/8/4K3 w - d6"); Q_EMIT fen->returnPressed();
            CHECK(d->fen() == "4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1");
            drag(b, at(b, "e5"), at(b, "e4"));
            CHECK(d->fen() == "4k3/8/8/3p4/4P3/8/8/4K3 w - - 0 1");
            fen->setText("not a fen"); Q_EMIT fen->returnPressed();
            CHECK(d->fen() == "4k3/8/8/3p4/4P3/8/8/4K3 w - - 0 1");  // unchanged
            fen->setText("4k3/8/8/8/8/8/8/4K2R b K"); Q_EMIT fen->returnPressed();
            CHECK(d->fen() == "4k3/8/8/8/8/8/8/4K2R b K - 0 1");
            press(d, "Flip board"); CHECK(d->is_flipped());
            if (!ui.folder.isEmpty()) d->grab().save(ui.folder + "/setup.png");
            press(d, "Analyze");
        });
        CHECK_FEN("4k3/8/8/8/8/8/8/4K2R b K - 0 1");
        CHECK(!ui.action("Back")->isEnabled());  // a new game, from there
        CHECK(ui.board->is_flipped());           // the way it was set up
        ui.button("Flip board")->click();
        ui.drag("e8", "d7"); CHECK_FEN("8/3k4/8/8/8/8/8/4K2R w K - 1 2");  // and it can be played on
    }

    // ---- 18. The game plan ----
    if (!rest) {
        plan_test(ui);
        cards_test(ui);
        habits_test(ui);
        layout_test(ui);
    }

    // ---- 19. How it looks ----
    const auto corner = [](Ui& of) { return of.board->grab().toImage().pixelColor(of.center("d4").toPoint() - QPoint(0, of.board->height() / 8 * 3 / 8)); };
    ui.button("Starting position")->click(); if (ui.board->is_flipped()) ui.button("Flip board")->click(); ui.flipped = false;
    CHECK(corner(ui) == look().darkSquare);
    {   // The evaluation bar glides to a new evaluation, and turns around on the way if that changes.
        ui.button("Engine")->click();
        const auto whites = [&] {  // how much of it is white (or lit up, near where it meets black)
            const QImage image = ui.bar->grab().toImage().convertToFormat(QImage::Format_RGB32);
            int white = 0;
            for (int y = 0; y < image.height(); ++y) white += qGray(image.pixel(image.width() / 8, y)) > 135;
            return double(white) / image.height();
        };
        ui.bar->show_result(0.5); run_for(1200); CHECK(std::abs(whites() - 0.5) < 0.02);
        ui.bar->show_result(1); run_for(100); const double onTheWay = whites(); CHECK(onTheWay > 0.5 && onTheWay < 0.95);
        ui.bar->show_result(0); run_for(1200); CHECK(whites() < 0.02);
        ui.bar->show_result(1); run_for(1200); CHECK(whites() > 0.95);  // (its corners are round)
        ui.button("Engine")->click();
    }
    {   // The tabs: one strip as wide as the panel, all equally wide, also after the window changes its size.
        const QSize size = ui.window.size();
        auto* tabs = ui.window.findChild<QTabWidget*>(); QTabBar* strip = tabs->tabBar();
        for (const QSize& now : { QSize(900, 640), QSize(1700, 950), size }) {
            ui.window.resize(now); run_for(80);
            const int last = strip->count() - 1;
            CHECK(strip->tabRect(0).left() == 0); CHECK(strip->tabRect(last).right() + 1 == tabs->width());
            for (int i = 0; i <= last; ++i) {
                CHECK(std::abs(strip->tabRect(i).width() - strip->tabRect(0).width()) <= 1);
                const QPointF at = strip->tabRect(i).center(), onScreen = strip->mapToGlobal(at);
                QMouseEvent down(QEvent::MouseButtonPress, at, onScreen, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QMouseEvent up(QEvent::MouseButtonRelease, at, onScreen, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(strip, &down); QApplication::sendEvent(strip, &up); CHECK(tabs->currentIndex() == i);
            }
        }
        tabs->setCurrentIndex(0);
    }
    {   // A ring spreads around a great or brilliant move, once, when its grade is known.
        // It only draws over the board, so without one the board looks the same all the time.
        BoardWidget board; board.resize(480, 480); board.setAttribute(Qt::WA_DontShowOnScreen); board.show();
        const auto rings = [&](Grade grade, bool back = false) {
            Board position; board.set_position(position);
            std::string error; const Move e4 = parse_san(position, "e4", error); position.make_move(e4);
            board.set_position(position);
            if (back) { position.undo_move(); board.set_position(position); }
            run_for(250); board.set_badge(e4.to(), grade);  // the engine takes a moment
            run_for(200); const QImage during = board.grab().toImage();
            run_for(900); return during != board.grab().toImage();
        };
        for (const Grade grade : { Grade::GREAT, Grade::BRILLIANT }) CHECK(rings(grade));
        for (const Grade grade : { Grade::NONE, Grade::BOOK, Grade::BEST, Grade::EXCELLENT, Grade::GOOD, Grade::BLUNDER }) CHECK(!rings(grade));
        CHECK(!rings(Grade::GREAT, true));  // a step back is no move
        rings(Grade::GREAT); const QImage after = board.grab().toImage();
        board.set_badge(E4, Grade::GREAT); run_for(200); CHECK(board.grab().toImage() == after);  // it had its ring
    }
    ui.drag("e2", "e4"); ui.drag("e7", "e5"); ui.drag("g1", "f3"); ui.drag("b8", "c6"); CHECK(ui.wait_for_depth(8));
    lineCount->setValue(2);
    { Ui second(engineProgram); CHECK(second.window.findChild<QSpinBox*>()->value() == 2); }  // it's remembered

    CHECK(ui.window.open_text(longer)); reviewButton()->click();  // closing must end all the engines

    // Closing the window in the middle of a search: the engine goes along at
    // once, not after the 2 seconds it's allowed.
    CHECK(ui.wait_for_depth(5));
    QElapsedTimer closing;
    closing.start();
    owner.reset();
    CHECK(closing.elapsed() < 1000);

    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}
