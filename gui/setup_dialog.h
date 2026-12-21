#pragma once

#include <QDialog>
#include <QPixmap>
#include <QPointF>
#include <QRectF>
#include <QWidget>

#include <string>

#include "board.h"
#include "setup.h"
#include "themes.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

// ---------------------------------------------------------------------------
// The board of the position editor, with a row of spare pieces above it and
// one below it, like the analysis boards on the websites. Any piece can go
// on any square here; whether the result is a real position is for the
// dialog around it to say (setup_problem).
//
//   - drag a piece on the board to move it; drop it off the board and it's gone
//   - drag a piece out of a row onto the board to put a new one there
//   - click a piece in a row, and from then on each click on the board puts
//     one of those there (or takes it away again, if one is there already);
//     dragging over the board puts down a whole line of them. The pointer at
//     the left end of a row goes back to moving pieces, the bin at the right
//     end takes away whatever you click.
//   - the right button takes away the piece under it, or a line of them
//   - Ctrl while you drag a piece on the board copies it instead
//
// Each color has one king: putting down another moves it there. And a pawn
// can never be put on the first or the last rank.
// ---------------------------------------------------------------------------
class SetupBoard : public QWidget {
    Q_OBJECT

public:
    explicit SetupBoard(QWidget* parent = nullptr);

    const Setup& setup() const { return pieces; }
    // Shows these pieces (only the pieces: the side to move and the rest are
    // the dialog's).
    void set_pieces(const Setup& setup);
    void flip();
    bool is_flipped() const { return flipped; }
    void set_theme(const BoardTheme& newTheme);

    // What a click on the board does: move pieces, put down this piece, or
    // take pieces away.
    static constexpr int MOVE = -1, ERASE = PIECE_NB;
    int tool() const { return chosen; }
    void choose(int tool);

    // Where things are. Public for the tests, which use them to aim the mouse.
    // The cells of a row: 0 is the pointer (MOVE), 1 to 6 the king, queen,
    // rook, bishop, knight and pawn, and 7 the bin (ERASE).
    QRectF square_rect(Square s) const;
    QRectF cell_rect(Color color, int cell) const;

    QSize sizeHint() const override { return { 560, 700 }; }
    QSize minimumSizeHint() const override { return { 240, 300 }; }

Q_SIGNALS:
    // The user changed the pieces.
    void changed();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    // How big a square is, and where the top left corner of everything is:
    // the row on top, the board, and the row at the bottom, with a small gap
    // between them, as large as the widget allows.
    int square_size() const;
    QPointF origin() const;
    QRectF board_rect() const;
    Square square_at(QPointF point) const;
    // The row at the top shows the pieces of the side at the top of the board.
    Color top_color() const { return flipped ? WHITE : BLACK; }
    // The cell of a row under this point: its tool, or NONE.
    static constexpr int NONE = -2;
    int tool_at(QPointF point) const;
    static int tool_of(Color color, int cell);

    // Changes to the pieces. put refuses a pawn on the first or last rank
    // (and says so by returning false), and takes away a king of the same
    // color that stands elsewhere.
    bool put(Square s, Piece piece);
    void take(Square s);
    // What a click (or a drag over the square) with a piece or the bin does.
    void use_tool(Square s);

    const QPixmap& piece_image(Piece piece);
    void draw_tray(QPainter& painter, Color color);

    Setup pieces;
    bool flipped = false;
    BoardTheme theme;
    int chosen = MOVE;

    // A piece in your hand, following the mouse.
    Piece held = NO_PIECE;
    Square heldFrom = NO_SQUARE;   // where it was picked up, or NO_SQUARE if it came from a row
    bool copying = false;          // Ctrl was down: the piece stays where it was too
    bool dragging = false;         // it moved far enough to be a drag, not a click
    QPointF pressedAt, mouseAt;

    // Using a tool over several squares, while the button is down: each
    // square the mouse enters gets the same thing done to it as the first.
    enum class Stroke { NONE, PUT, TAKE };
    Stroke stroke = Stroke::NONE;
    Square lastStroked = NO_SQUARE;

    QPointF hoverAt { -1, -1 };    // where the mouse is, without a button down

    QPixmap pieceImages[PIECE_NB];
    int pieceImagesSize = 0;
};

// ---------------------------------------------------------------------------
// The position editor: the board above, and next to it whose turn it is,
// castling, en passant, the FEN, and what's still wrong with the position.
// Analyze can only be pressed once nothing is.
// ---------------------------------------------------------------------------
class SetupDialog : public QDialog {
    Q_OBJECT

public:
    SetupDialog(const Board& start, bool flipped, const BoardTheme& theme, QWidget* parent = nullptr);

    // The position as set up, as a FEN that Board::set_fen takes once
    // problem() is empty.
    std::string fen() const;
    std::string problem() const;
    bool is_flipped() const;

private:
    // Shows this setup: the pieces on the board, and the rest in the boxes.
    void show_setup(const Setup& setup);
    // Something changed: the castling boxes that make sense, the en passant
    // squares there are, the FEN, and the problem, if any.
    void update_controls();
    // The position as the board and the boxes have it now.
    Setup current() const;
    void load_fen_box();

    SetupBoard* board;
    QComboBox* sideBox;
    QCheckBox* castlingBoxes[4];  // K, Q, k, q
    QComboBox* epBox;
    QLineEdit* fenBox;
    QLabel* problemLabel;
    QPushButton* okButton;
    bool updating = false;  // update_controls is busy: the boxes it changes mustn't call it again
};
