#pragma once

#include <QPainterPath>
#include <QRectF>
#include <QWidget>

#include "board.h"

// ---------------------------------------------------------------------------
// The chess board on screen: draws whatever position it was last given.
//
// A "widget" is Qt's word for anything you see in a window: a button, a text
// box, or this board. To make your own kind, you inherit from QWidget and
// override the functions for what should be different. Here that is
// paintEvent: "draw yourself".
//
// The widget knows nothing about the rules of chess. It asks its Board what
// stands on each square and draws that.
// ---------------------------------------------------------------------------
class BoardWidget : public QWidget {
    Q_OBJECT  // needed by Qt in every class that has signals or slots

public:
    explicit BoardWidget(QWidget* parent = nullptr);

    // Show this position from now on. The widget keeps its own copy.
    void set_position(const Board& position);

    // Qt asks these when it lays out the window.
    QSize sizeHint() const override { return { 640, 640 }; }         // the size it would like
    QSize minimumSizeHint() const override { return { 240, 240 }; }  // the smallest it can live with

protected:
    // Qt calls this whenever the widget has to be drawn: when it first
    // appears, when it changes size, and after update(). Never call it yourself.
    void paintEvent(QPaintEvent* event) override;

private:
    // The whole board's place inside the widget: the largest square that
    // fits, in the middle.
    QRectF board_rect() const;
    // Where one square of the board goes.
    QRectF square_rect(Square s) const;

    void draw_squares(QPainter& painter) const;
    void draw_coordinates(QPainter& painter) const;
    void draw_piece(QPainter& painter, Piece piece, const QRectF& square) const;

    Board board;

    // One piece's shape, as outlines rather than pixels, so it stays sharp at
    // any size. Made once, in the constructor, on a square that is 1 wide.
    struct PieceShape {
        QPainterPath body;     // everything inside the piece's outer edge
        QPainterPath outline;  // the lines of a white piece: its edge and details
        QPainterPath solid;    // a black piece, with its details left open
    };
    PieceShape shapes[PIECE_TYPE_NB];
};
