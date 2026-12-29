#pragma once

#include <QPixmap>
#include <QPointF>
#include <QRectF>
#include <QWidget>

#include <vector>

#include "board.h"
#include "move.h"
#include "movegen.h"
#include "review.h"
#include "themes.h"

// ---------------------------------------------------------------------------
// The chess board on screen: draws whatever position it was last given, and
// turns mouse clicks and drags into moves.
//
// A "widget" is Qt's word for anything you see in a window: a button, a text
// box, or this board. To make your own kind, you inherit from QWidget and
// override the functions for what should be different. Here that is
// paintEvent ("draw yourself") and the mouse events.
//
// It only lets you make legal moves, but it never changes the position
// itself. It reports the move with a signal, and whoever owns the position
// (MainWindow) plays it and calls set_position with the result.
// ---------------------------------------------------------------------------
class QVariantAnimation;

// A word on a piece or a square ("Pinned"), with what it means for whoever
// points at it. Not all of them are drawn: the others only answer the mouse.
struct BoardTag {
    Square square;
    QString word;
    bool good;    // for the side the plan is for: green, or else red
    bool drawn;
    QString tip;  // rich text
    bool operator==(const BoardTag&) const = default;
};

class BoardWidget : public QWidget {
    Q_OBJECT  // needed by Qt in every class that has signals or slots

public:
    explicit BoardWidget(QWidget* parent = nullptr);

    // Show this position from now on. The widget keeps its own copy. Any
    // arrows go away: they belonged to the old position. If it is one move
    // after the old one (or one before), the piece slides there.
    void set_position(const Board& position);

    // Draws an arrow for each of these moves, instead of any earlier ones. The
    // first is the most important, so it stands out the most.
    void set_arrows(const std::vector<Move>& moves);

    // Marks these squares, and draws these moves as arrows in the same color,
    // to show what a part of the game plan is about. Meanwhile the arrows
    // from set_arrows are hidden. Empty: no marks. They go away with the
    // position, like the arrows.
    void set_marks(Bitboard squares, const std::vector<Move>& moves);

    // Puts these words on the board, instead of any earlier ones. They go away
    // with the position.
    void set_tags(const std::vector<BoardTag>& tags);
    const std::vector<BoardTag>& board_tags() const { return tags; }
    QString tip_at(QPointF point) const;  // what pointing there shows, or empty

    // Turn the board around: Black at the bottom, or White again.
    void flip();
    bool is_flipped() const { return flipped; }

    void set_theme(const BoardTheme& newTheme);
    const BoardTheme& board_theme() const { return theme; }

    // Shows the review's icon for a move in the corner of this square, like
    // the websites do. NO_SQUARE (or Grade::NONE) for none.
    void set_badge(Square square, Grade grade);

    // While it's locked, no piece can be moved: it's somebody else's turn.
    void set_locked(bool nowLocked);

    // Qt asks these when it lays out the window.
    QSize sizeHint() const override { return { 640, 640 }; }         // the size it would like
    QSize minimumSizeHint() const override { return { 240, 240 }; }  // the smallest it can live with

Q_SIGNALS:
    // The user made this move on the board. It is always legal. (A signal is
    // only declared; Qt's moc writes the function itself.)
    void move_made(Move move);

protected:
    // Qt calls this whenever the widget has to be drawn: when it first
    // appears, when it changes size, and after update(). Never call it yourself.
    void paintEvent(QPaintEvent* event) override;

    // All other events come through here: also "the mouse rests, is there a tip?"
    bool event(QEvent* event) override;

    // Qt calls these when a mouse button goes down, when the mouse moves with
    // a button down, and when the button is let go.
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    // --- Where things are ---
    // The whole board's place inside the widget: the largest square that
    // fits, in the middle.
    QRectF board_rect() const;
    double corner_radius() const;  // how round its corners are
    // Where one square of the board goes.
    QRectF square_rect(Square s) const;
    // The other way around: which square is at this point? NO_SQUARE if it's
    // outside the board.
    Square square_at(QPointF point) const;

    // --- Making moves ---
    // Picks up the piece on s if it can be moved now; otherwise lets go.
    void select(Square s);
    void deselect() { select(NO_SQUARE); }
    // The legal moves from the selected square to this one. Usually none or
    // one, but four for a promotion (one per piece).
    std::vector<Move> moves_to(Square to) const;
    // Moves the selected piece there if that is legal, or asks which piece to
    // promote to. Returns false if it isn't legal.
    bool try_move_to(Square to);
    // Where the choice for promotions[i] is shown: on the promotion square
    // and the three next to it, towards the middle of the board.
    Square promotion_square(int i) const;

    // --- Drawing ---
    // Drawing every piece from its outline takes a while, and while a piece
    // follows the mouse the board is drawn up to a few hundred times a
    // second. So the pieces are drawn once into pictures (pixmaps), and so is
    // everything that stands still: then each mouse move only copies that
    // picture and puts the moving piece on top.
    const QPixmap& piece_image(Piece piece);
    // Draws everything but the moving piece into `still`.
    void draw_still();
    // Draws the squares and the letters at the edge into their pictures,
    // and remembers for what (the size, the colors, which way up).
    void draw_pictures(const QString& key);
    // Something changed that is part of `still`: it must be drawn again.
    void redraw();
    // Where the piece that moves is now: under the mouse, or on its way.
    QRectF moving_rect() const;
    // The piece that moves stands here in `board`, or NO_SQUARE.
    Square moving_square() const;
    void draw_squares(QPainter& painter) const;
    void draw_highlights(QPainter& painter) const;
    void draw_coordinates(QPainter& painter) const;
    void draw_targets(QPainter& painter) const;
    void draw_arrow(QPainter& painter, Move move, const QColor& color, bool thick) const;
    void draw_promotion_choice(QPainter& painter) const;
    void draw_badge(QPainter& painter) const;
    void draw_tags(QPainter& painter) const;

    Board board;
    MoveList legalMoves;  // in `board`
    bool flipped = false;
    bool locked = false;
    BoardTheme theme;
    std::vector<Move> arrows;  // most important first
    Bitboard marks = 0;        // squares
    std::vector<Move> markMoves;
    std::vector<BoardTag> tags;
    Square badgeSquare = NO_SQUARE;
    Grade badge = Grade::NONE;

    QPixmap still;                 // everything but the moving piece
    QPixmap squaresPicture, lettersPicture;  // the parts of it that stay the same from move to move ...
    QString picturesKey;           // ... for this size, these colors and this side up
    bool stillReady = false;       // ... and it shows what it should
    QPixmap pieceImages[PIECE_NB];
    int pieceImagesSize = 0;       // ... for squares this big (in pixels on the screen)

    // A piece sliding from one square to another, for a move made by a click,
    // the engine, or the arrow keys.
    QVariantAnimation* slide;
    Square slideFrom = NO_SQUARE, slideTo = NO_SQUARE;  // NO_SQUARE: none is sliding
    double slideAt = 0;            // how far it got, from 0 to 1
    // The ring around a strong move, once per move: when its piece has arrived
    // and its grade is known, whichever comes last.
    QVariantAnimation* ring;
    Square landed = NO_SQUARE;     // where the last move went, until it had its ring
    Grade ringGrade = Grade::NONE;
    void ring_if_strong();
    Move dropped;                  // the move just made by dragging: no slide for that one

    Square selected = NO_SQUARE;   // the piece being moved stands here
    bool buttonDown = false;       // the mouse button went down on it and is still down: it follows the mouse
    bool dragging = false;         // ... and the mouse has moved far enough to say it's a drag, not a click
    Square hovered = NO_SQUARE;    // while dragging: the square under the piece
    bool selectedBefore = false;   // it was already selected when the button went down
    QPointF pressedAt, mouseAt;    // where the button went down, and where the mouse is now
    std::vector<Move> promotions;  // while asking which piece to promote to: the four moves
};
