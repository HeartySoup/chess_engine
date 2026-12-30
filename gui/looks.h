#pragma once

#include <QColor>
#include <QRectF>
#include <QString>

#include "style.h"

class QPainter;
class QWidget;

// ---------------------------------------------------------------------------
// The look of the app: Horizon. It is more than colors: also how the board and
// the pieces are drawn, and what is behind it all.
//
// The widgets that draw themselves ask look() for these things.
// ---------------------------------------------------------------------------

struct PieceColors {
    QColor white, whiteEdge, whiteDetails;
    QColor black, blackEdge, blackDetails;
};

struct Look {
    Colors colors;
    QColor lightSquare, darkSquare;

    QColor lastMove, selected;       // drawn over a square
    double boardCorners;             // how round the board's corners are, as a share of a square
    QColor goodTag, badTag;          // the signs on pieces
    int corners;                     // how round the review's graph is, in pixels
    const char* boardFont;           // for what is written on the board
    PieceColors pieces;
};

const Look& look();

// The rules it adds to the style sheet. They come after those in style.cpp, so
// they win. (style.cpp puts the colors in.)
QString look_rules();

// Gives Windows' own title bar the color of the page under it.
void color_title_bar(QWidget* window);

// Under the board and the panel, as if they lay on the page.
void paint_shadows(QPainter& painter, const QRectF& board, const QRectF& panel);
