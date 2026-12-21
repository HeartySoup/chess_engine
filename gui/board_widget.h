#pragma once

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
class BoardWidget : public QWidget {
    Q_OBJECT  // needed by Qt in every class that has signals or slots

public:
    explicit BoardWidget(QWidget* parent = nullptr);

    // Show this position from now on. The widget keeps its own copy. Any
    // arrows go away: they belonged to the old position.
    void set_position(const Board& position);

    // Draws an arrow for each of these moves, instead of any earlier ones. The
    // first is the most important, so it stands out the most.
    void set_arrows(const std::vector<Move>& moves);

    // Turn the board around: Black at the bottom, or White again.
    void flip();
    bool is_flipped() const { return flipped; }

    void set_theme(const BoardTheme& newTheme);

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

    // Qt calls these when a mouse button goes down, when the mouse moves with
    // a button down, and when the button is let go.
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    // --- Where things are ---
    // The whole board's place inside the widget: the largest square that
    // fits, in the middle.
    QRectF board_rect() const;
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
    void draw_squares(QPainter& painter) const;
    void draw_highlights(QPainter& painter) const;
    void draw_coordinates(QPainter& painter) const;
    void draw_targets(QPainter& painter) const;
    void draw_arrow(QPainter& painter, int i) const;
    void draw_promotion_choice(QPainter& painter) const;
    void draw_badge(QPainter& painter) const;

    Board board;
    MoveList legalMoves;  // in `board`
    bool flipped = false;
    bool locked = false;
    BoardTheme theme;
    std::vector<Move> arrows;  // most important first
    Square badgeSquare = NO_SQUARE;
    Grade badge = Grade::NONE;

    Square selected = NO_SQUARE;   // the piece being moved stands here
    bool buttonDown = false;       // the mouse button went down on it and is still down
    bool dragging = false;         // ... and the mouse has moved since: the piece follows it
    bool selectedBefore = false;   // it was already selected when the button went down
    QPointF pressedAt, mouseAt;    // where the button went down, and where the mouse is now
    std::vector<Move> promotions;  // while asking which piece to promote to: the four moves
};
