// Tests for the app (gui/): clicks and drags pieces in the real window and
// checks the position that comes out. The window is never shown, and your own
// mouse isn't touched: the test hands the mouse events to the board itself.
//
//   test_gui [folder]     with a folder, it also saves pictures of the window there

#include <QApplication>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPushButton>
#include <QStatusBar>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>

#include "bitboard.h"
#include "board_widget.h"
#include "main_window.h"

static int failures = 0;
#define CHECK(x) \
    do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)
#define CHECK_FEN(expected) \
    do { if (ui.fen() != (expected)) { \
        std::printf("FAIL line %d: the position is %s\n", __LINE__, ui.fen().c_str()); ++failures; } } while (0)

// The window, and hands to use it with.
struct Ui {
    MainWindow window;
    BoardWidget* board = window.findChild<BoardWidget*>();
    QLineEdit* fenBox = window.findChild<QLineEdit*>();
    bool flipped = false;
    QString folder;

    Ui() {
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
    void picture(const char* name) {
        if (!folder.isEmpty()) window.grab().save(folder + "/" + name + ".png");
    }
};

int main(int argc, char* argv[]) {
    init_attack_tables();
    QApplication app(argc, argv);
    Ui ui;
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

    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures != 0;
}
