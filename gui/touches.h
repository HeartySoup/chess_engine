#pragma once

#include <QColor>
#include <QPointF>
#include <QRectF>

class QPainter;

// ---------------------------------------------------------------------------
// The small things that make HORIZON a bit more interesting without standing
// out. (CLASSIC has none of them.) Each is one function that draws it.
// ---------------------------------------------------------------------------

// The board's squares go on over the page around it, very faintly.
void paint_echoes(QPainter& painter, const QRectF& page, const QRectF& board);

// The evaluation bar glows where white and black meet, at the height `meet`.
// Is white's part the one below it?
void paint_ember(QPainter& painter, const QRectF& bar, double meet, bool whiteBelow);

// A ring in this color spreads from the middle of a square that is `size` wide,
// or two, one after the other. `at` goes from 0 (it begins) to 1 (it's over).
void paint_rings(QPainter& painter, const QPointF& center, double size, double at, const QColor& color, bool two);
