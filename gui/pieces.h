#pragma once

#include <QPainterPath>
#include <QRectF>

#include "types.h"

class QPainter;

// ---------------------------------------------------------------------------
// The pictures of the chess pieces.
//
// They are stored as outlines ("a curve from here to there"), not as pixels,
// so they're sharp at any size. The outlines are in pieces.cpp, as text.
// ---------------------------------------------------------------------------

// Draws a piece on this square.
void draw_piece(QPainter& painter, Piece piece, const QRectF& square);

// A line around a piece, to be drawn first: so a black one can be seen on
// something dark.
void draw_piece_edge(QPainter& painter, Piece piece, const QRectF& square, const QColor& color);

// Reads an outline written the way SVG pictures write them. Each letter says
// what comes next, and then the numbers for it:
//   M x y            start here
//   L x y            a straight line to here
//   C x y x y x y    a curve to the last point, pulled towards the first two
//   Z                back to the start
//   O x y rx ry      (not in SVG) an ellipse around this point
QPainterPath read_outline(const char* text);
