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
// HORIZON is the one the app starts with. CLASSIC is the app as it was before,
// with its dark and light colors and the board colors from the menu.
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

struct Look {
    LookId id;
    const char* name;
    const char* about;  // one line for the menu's tip
    Colors colors;      // (not used by CLASSIC, which has two sets)
    BoardTheme board;   // (nor this)

    QColor lastMove, selected;       // drawn over a square
    QColor bestArrow, otherArrow;
    double boardCorners;             // how round the board's corners are, as a share of a square
    QColor goodTag, badTag;          // the signs on pieces
    int corners;                     // how round the review's graph is, in pixels
    const char* boardFont;           // for what is written on the board; "" for the same as everything
    PieceColors pieces;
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

// Under the board and the panel, as if they lay on the page.
void paint_shadows(QPainter& painter, const QRectF& board, const QRectF& panel);
