#pragma once

#include <QColor>
#include <QRectF>
#include <QString>

#include <span>

#include "style.h"
#include "themes.h"

class QPainter;
class QWidget;

// ---------------------------------------------------------------------------
// The looks the app can wear. A look is more than colors: it also says what
// the board is made of, how the pieces are drawn, what the evaluation bar is,
// which fonts there are, and what is behind it all.
//
// HORIZON is the one the app starts with. It has no evaluation bar: behind the
// board it is night above a line and day below it, and the line is the
// evaluation. CLASSIC is the app as it was before, with its dark and light
// colors and the board colors from the menu.
//
// The widgets that draw themselves ask look() for these things. Everything
// that belongs to one look only is in looks.cpp (and its pieces in pieces.cpp),
// so a look can be taken out again without touching the rest.
// ---------------------------------------------------------------------------

enum class LookId { HORIZON, CLASSIC };

struct PieceColors {
    QColor white, whiteEdge, whiteDetails;
    QColor black, blackEdge, blackDetails;
};

// What is behind the board.
struct Sky {
    QColor night, dusk;     // far from the line, and next to it
    QColor glow, day;       // next to the line, and far from it
    QColor line;
    double fade;            // how far the change goes, as a share of the page's height
};

struct Look {
    LookId id;
    const char* name;
    const char* about;  // one line for the menu's tip
    Colors colors;      // (not used by CLASSIC, which has two sets)
    BoardTheme board;   // (nor this)

    QColor lastMove, selected;       // drawn over a square
    QColor bestArrow, otherArrow;
    double boardCorners;             // how round the board's corners are, as a share of a square
    int barWidth;                    // the evaluation bar's
    QColor goodTag, badTag;          // the signs on pieces
    int corners;                     // how round the review's graph is, in pixels
    const char* boardFont;           // for what is written on the board; "" for the same as everything
    PieceColors pieces;
    Sky sky;
};

std::span<const Look> looks();
const Look& look();  // the one in use
inline bool is_look(LookId id) { return look().id == id; }

// Switches the whole app. `dark` only matters for CLASSIC. The widgets that
// keep pictures of themselves must be told to draw them again.
void use_look(LookId id, bool dark);

// The rules this look adds to the style sheet. They come after the normal
// ones, so they win. (style.cpp puts the colors in.)
QString look_rules(LookId id);

// Gives Windows' own title bar the color of the page under it.
void color_title_bar(QWidget* window);

// HORIZON's page, from back to front: the sky, the shadows of what lies on it,
// and the score on the line. All three get the same places, so the number is
// always exactly where the line is.
struct PagePlaces {
    QRectF page, board, panel;
    QRectF score;          // the column next to the board that the number is in
    double line = 0;       // how high up night and day meet
    bool flipped = false;  // White is at the top
};
void paint_sky(QPainter& painter, const PagePlaces& places);
void paint_shadows(QPainter& painter, const PagePlaces& places);
// `light` is the box's color, from 0 (dark, Black is better) to 1 (light, White is).
void paint_score(QPainter& painter, const PagePlaces& places, const QString& score, double light);
