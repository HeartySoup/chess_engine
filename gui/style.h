#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QRectF>
#include <QString>

#include "review.h"

class QPainter;
class QWidget;

// ---------------------------------------------------------------------------
// How the app looks: its colors, dark or light, and the small pictures it
// draws itself (the review's icons, the arrows on the buttons).
//
// Most of the look comes from a "style sheet": rules like CSS on a web page,
// "every button has round corners and this color". Qt applies them to all
// widgets. The widgets that draw themselves (the board, the bars, the graph)
// ask colors() instead.
// ---------------------------------------------------------------------------

struct Colors {
    bool dark;
    QColor window;    // behind everything
    QColor panel;     // the panel on the right
    QColor sunken;    // text boxes, every other row of moves
    QColor raised;    // buttons
    QColor hover;     // a button under the mouse
    QColor border;
    QColor text;
    QColor muted;     // less important text
    QColor accent;    // the green of the main buttons
    QColor accentDark;
    QColor current;   // the move on the board, in the list of moves
    QColor evalWhite, evalBlack;  // the two sides of the evaluation bar and the graph
    QColor buttonText;    // on `raised`
    QColor onAccent;      // text on `accent`
    QColor pageText, pageMuted;   // text on `window`: the menus and the players' names
    QColor good, bad;     // the marks in the plan
};

// The colors in use now.
const Colors& colors();

// Puts on the colors and the style sheet of the look in use (looks.h). `dark`
// chooses between the two sets that the classic look has.
void use_colors(bool dark);

// What a grade looks like: its color, its name ("Best"), and a round icon
// with a symbol in it ("??" for a blunder).
QColor grade_color(Grade grade);
// ... for words in that color: darker, if it couldn't be read on this look's panel.
QColor grade_text_color(Grade grade);
QString grade_name(Grade grade);
void draw_grade(QPainter& painter, Grade grade, const QRectF& circle);
// The icon as a picture this many pixels wide, sharp on screens that scale.
QPixmap grade_pixmap(Grade grade, int size, const QWidget* forScreen = nullptr);

// The pictures on the buttons, in the text color.
enum class ButtonIcon { FIRST, BACK, FORWARD, LAST, FLIP };
QIcon button_icon(ButtonIcon kind);

// Gives a label the look of a "chip" with a score on it: "white" (light, for
// a score where White is better) or "black", or "" for a plain label again.
// The style sheet has the colors.
void set_chip(QWidget* label, const char* kind);
