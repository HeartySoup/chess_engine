// Tests for the app (gui/): clicks and drags pieces in the real window and
// checks the position that comes out. The window is never shown, and your own
// mouse isn't touched: the test hands the mouse events to the board itself.
// It runs the real engine too, so engine.exe must be next to this program.
//
//   test_gui [folder]     with a folder, it also saves pictures of the window there

#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QProcess>
#include <QPushButton>
#include <QSpinBox>
#include <QStatusBar>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>

#include "bitboard.h"
#include "board_widget.h"
#include "engine.h"
#include "eval_bar.h"
#include "main_window.h"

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
static void run_for(int ms) { wait_until([] { return false; }, ms); }

// The window, and hands to use it with.
struct Ui {
    MainWindow window;
    Engine* engine = window.findChild<Engine*>();
    EvalBar* bar = window.findChild<EvalBar*>();
    BoardWidget* board = window.findChild<BoardWidget*>();
    QLineEdit* fenBox = window.findChild<QLineEdit*>();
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
            if (b->text() == text) return b;
        std::printf("FAIL no button \"%s\"\n", text);
        std::exit(1);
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
    // How many of the engine's rows have something in them.
    int rows_used() const {
        int used = 0;
        for (const QLabel* label : window.findChildren<QLabel*>())
            used += label->isVisible() && (label->text().startsWith("+") || label->text().startsWith("-") || label->text().startsWith("#"));
        return used;
    }
    // Waits for an answer about the position as it is now.
    bool wait_for_depth(int depth) {
        last = {};
        return wait_until([&] { return !last.lines.empty() && last.lines.back().depth >= depth; });
    }
    const AnalysisLine& best() const { return last.lines.at(0); }
    void picture(const char* name) {
        if (!folder.isEmpty()) window.grab().save(folder + "/" + name + ".png");
    }
};

int main(int argc, char* argv[]) {
    init_attack_tables();
    QApplication app(argc, argv);
    const QString engineProgram = QCoreApplication::applicationDirPath() + "/engine";
    auto owner = std::make_unique<Ui>(engineProgram);
    Ui& ui = *owner;
    if (argc > 1) ui.folder = argv[1];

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

    // ---- 3. Undo and redo ----
    ui.button("Undo")->click(); CHECK_FEN(afterD5);
    ui.button("Undo")->click();
    ui.button("Undo")->click(); CHECK_FEN(START_FEN);
    CHECK(!ui.button("Undo")->isEnabled());
    ui.button("Redo")->click();
    ui.button("Redo")->click(); CHECK_FEN(afterD5);
    CHECK(ui.button("Redo")->isEnabled());
    ui.click("b1"); ui.click("c3");  // another move: the old one is gone
    CHECK(!ui.button("Redo")->isEnabled());
    ui.button("Starting position")->click(); CHECK_FEN(START_FEN);
    CHECK(!ui.button("Undo")->isEnabled());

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
    ui.button("Undo")->click(); CHECK(ui.wait_for_depth(3));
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
