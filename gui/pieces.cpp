#include "pieces.h"

#include <QColor>
#include <QLinearGradient>
#include <QPainter>
#include <QPen>
#include <QPointF>

#include <array>
#include <sstream>
#include <string>

#include "looks.h"

namespace {

// Every piece is drawn on a square of 100 by 100, with (0, 0) at the top
// left. The shape is filled in and gets a dark edge. The details are lines
// on top of it.
struct Outline {
    const char* shape;
    const char* details;
};

// By PieceType: pawn, knight, bishop, rook, queen, king.
constexpr Outline OUTLINES[PIECE_TYPE_NB] = {
    { // Pawn
      "M 50 21 C 58.5 21 65 27.5 65 35.5 C 65 40.5 62.5 44.5 59 47.5 L 66 50 C 67.5 50.8 67.5 54 66 54.8 L 58.5 56"
      " C 59.5 65 64 70 70 75 C 73 77.5 74.5 80 75 83 L 75 89 L 25 89 L 25 83 C 25.5 80 27 77.5 30 75 C 36 70 40.5 65 41.5 56"
      " L 34 54.8 C 32.5 54 32.5 50.8 34 50 L 41 47.5 C 37.5 44.5 35 40.5 35 35.5 C 35 27.5 41.5 21 50 21 Z",
      "M 42 55.5 L 58 55.5 M 28 80.5 L 72 80.5" },
    { // Knight
      "M 30 89 L 30 83 C 30 72 36 66 42 59 C 45.5 55 47 52 46.5 48.5 C 42 52.5 37 53.5 33.5 57 C 31 59.5 29.5 62.5 26.5 62.5"
      " C 22 62.5 18.5 58.5 19 54 C 19.5 49 25 42 28 35.5 C 29.5 31.5 31 28 34.5 25 L 33.5 14 L 43 20 C 45 19.3 47 19 49 19"
      " L 54 11.5 L 58 20.5 C 73 25 81.5 41 81.5 62 C 81.5 72 80 81 79 89 Z",
      "M 58 20.5 C 68 31 73 46 72 66 M 46.5 48.5 C 49.5 46 51.5 43 52 39 M 33 80.5 L 79 80.5 M 25.5 54.5 L 27 53" },
    { // Bishop
      "M 50 10 C 53.5 10 56 12.5 56 15.8 C 56 18 55 19.8 53.5 21 C 63 27 69 35.5 69 44 C 69 50 66 54.5 61.5 57.5"
      " L 64.5 60 C 66 61 66 64 64.5 65 L 59.5 66 C 60.5 71 64.5 74 70 76 C 74.5 77.6 77 80 77 83 L 77 89 L 23 89 L 23 83"
      " C 23 80 25.5 77.6 30 76 C 35.5 74 39.5 71 40.5 66 L 35.5 65 C 34 64 34 61 35.5 60 L 38.5 57.5 C 34 54.5 31 50 31 44"
      " C 31 35.5 37 27 46.5 21 C 45 19.8 44 18 44 15.8 C 44 12.5 46.5 10 50 10 Z",
      "M 50 33 L 50 49 M 42.5 40.5 L 57.5 40.5 M 38.5 57.8 L 61.5 57.8 M 40.5 65.8 L 59.5 65.8 M 26 81.5 L 74 81.5" },
    { // Rook
      "M 26 17 L 36.5 17 L 36.5 23.5 L 44.5 23.5 L 44.5 17 L 55.5 17 L 55.5 23.5 L 63.5 23.5 L 63.5 17 L 74 17 L 74 32"
      " L 66 39.5 C 66 52 67.5 61 70 69 L 75.5 74 L 75.5 78.5 L 79 80.5 L 79 89 L 21 89 L 21 80.5 L 24.5 78.5 L 24.5 74 L 30 69"
      " C 32.5 61 34 52 34 39.5 L 26 32 Z",
      "M 28 31.8 L 72 31.8 M 34 39.8 L 66 39.8 M 30 69 L 70 69 M 25 78.8 L 75 78.8" },
    { // Queen
      "M 50 8.5 C 53 8.5 55.5 11 55.5 14 C 55.5 16 54.5 17.6 53 18.6 L 59.5 42 L 70.5 22.8 C 69 21.8 68 20 68 18.2"
      " C 68 15.2 70.5 12.7 73.5 12.7 C 76.5 12.7 79 15.2 79 18.2 C 79 21 77 23.2 74.3 23.6 L 75 44.5 L 86.5 33"
      " C 86 32.2 85.7 31.3 85.7 30.3 C 85.7 27.3 88 25 91 25 C 94 25 96.3 27.3 96.3 30.3 C 96.3 33.3 94 35.6 91 35.6 L 90.4 35.6"
      " L 78.5 63 C 76 68 76 71 78 75 C 79.5 78 80 80.5 80 83 L 80 89 L 20 89 L 20 83 C 20 80.5 20.5 78 22 75 C 24 71 24 68 21.5 63"
      " L 9.6 35.6 L 9 35.6 C 6 35.6 3.7 33.3 3.7 30.3 C 3.7 27.3 6 25 9 25 C 12 25 14.3 27.3 14.3 30.3 C 14.3 31.3 14 32.2 13.5 33"
      " L 25 44.5 L 25.7 23.6 C 23 23.2 21 21 21 18.2 C 21 15.2 23.5 12.7 26.5 12.7 C 29.5 12.7 32 15.2 32 18.2 C 32 20 31 21.8 29.5 22.8"
      " L 40.5 42 L 47 18.6 C 45.5 17.6 44.5 16 44.5 14 C 44.5 11 47 8.5 50 8.5 Z",
      "M 22 63.5 C 38 57.5 62 57.5 78 63.5 M 23.5 73 C 40 68 60 68 76.5 73 M 21 82 C 40 78 60 78 79 82" },
    { // King
      "M 46.5 6 L 53.5 6 L 53.5 12.5 L 60 12.5 L 60 19.5 L 53.5 19.5 L 53.5 27 C 57 28.5 59.5 32 60 36.5 C 66 31.5 73 29.5 79 31.5"
      " C 87.5 34.3 91 43 87.5 51.5 C 85 57.5 80 62 76.5 66 L 76.5 75 C 78.5 77.5 79 80 79 83 L 79 89 L 21 89 L 21 83"
      " C 21 80 21.5 77.5 23.5 75 L 23.5 66 C 20 62 15 57.5 12.5 51.5 C 9 43 12.5 34.3 21 31.5 C 27 29.5 34 31.5 40 36.5"
      " C 40.5 32 43 28.5 46.5 27 L 46.5 19.5 L 40 19.5 L 40 12.5 L 46.5 12.5 Z",
      "M 50 60 C 50 50 46 42 40 36.5 M 50 60 C 50 50 54 42 60 36.5 M 23.5 66 C 40 59.5 60 59.5 76.5 66"
      " M 23.5 75 C 40 69.5 60 69.5 76.5 75 M 22 83 C 40 79 60 79 78 83" },
};

// The knight's eye, the only thing that is filled in on top of a shape.
constexpr char KNIGHT_EYE[] = "O 38.5 33.5 2.6 2.6";

struct Picture {
    QPainterPath shape, details;
};

// Reading the outlines once is enough.
const Picture& picture_of(PieceType type) {
    static const auto PICTURES = [] {
        std::array<Picture, PIECE_TYPE_NB> all;
        for (int i = 0; i < PIECE_TYPE_NB; ++i) all[i] = { read_outline(OUTLINES[i].shape), read_outline(OUTLINES[i].details) };
        return all;
    }();
    return PICTURES[type];
}

// How all looks but CLASSIC draw their pieces: quiet and flat, in their own colors.
void draw_in_look(QPainter& painter, PieceType type, bool white) {
    const Picture& picture = picture_of(type);
    const PieceColors& c = look().pieces;
    const QColor details = white ? c.whiteDetails : c.blackDetails;
    const auto pen = [](const QColor& color, double width) { return QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin); };
    painter.fillPath(picture.shape.translated(0, 2.6), QColor(0, 0, 0, white ? 45 : 60));
    painter.setBrush(white ? c.white : c.black);
    painter.setPen(pen(white ? c.whiteEdge : c.blackEdge, 2.7));
    painter.drawPath(picture.shape);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(pen(details, 2));
    painter.drawPath(picture.details);
    static const QPainterPath eye = read_outline(KNIGHT_EYE);
    if (type == KNIGHT) painter.fillPath(eye, details);
}

}  // namespace

QPainterPath read_outline(const char* text) {
    QPainterPath path;
    std::istringstream in(text);
    const auto point = [&] {
        double x = 0, y = 0;
        in >> x >> y;
        return QPointF(x, y);
    };
    for (char letter; in >> letter;) {
        switch (letter) {
        case 'M': path.moveTo(point()); break;
        case 'L': path.lineTo(point()); break;
        case 'C': {
            const QPointF first = point(), second = point();  // one by one: they must be read in this order
            path.cubicTo(first, second, point());
            break;
        }
        case 'O': {
            const QPointF center = point(), radius = point();
            path.addEllipse(center, radius.x(), radius.y());
            break;
        }
        case 'Z': path.closeSubpath(); break;
        }
    }
    return path;
}

void draw_piece_edge(QPainter& painter, Piece piece, const QRectF& square, const QColor& color) {
    painter.save();
    painter.translate(square.topLeft());
    painter.scale(square.width() / 100, square.height() / 100);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(color, 16, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPath(picture_of(type_of(piece)).shape);
    painter.restore();
}

void draw_piece(QPainter& painter, Piece piece, const QRectF& square) {
    const PieceType type = type_of(piece);
    const Picture& picture = picture_of(type);
    const bool white = color_of(piece) == WHITE;

    // Instead of stretching the outlines, move and stretch the painter's
    // coordinates, so that 100 by 100 is exactly this square.
    painter.save();
    painter.translate(square.topLeft());
    painter.scale(square.width() / 100, square.height() / 100);

    if (!is_look(LookId::CLASSIC)) {
        draw_in_look(painter, type, white);
        painter.restore();
        return;
    }

    // A soft shadow first, a little to the right and down, so the piece
    // seems to stand on the board instead of being printed on it.
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, white ? 40 : 55));
    painter.drawPath(picture.shape.translated(1.2, 2.2));

    // Shaded from left to right, as if the light came from the left: that
    // makes the flat shape look round. A gradient is a fill whose color
    // changes along a line, here from x = 20 to x = 80.
    QLinearGradient shading(20, 0, 80, 0);
    if (white) {
        shading.setColorAt(0, QColor(255, 255, 255));
        shading.setColorAt(0.55, QColor(244, 242, 239));
        shading.setColorAt(1, QColor(208, 204, 199));
    } else {
        shading.setColorAt(0, QColor(110, 106, 102));
        shading.setColorAt(0.45, QColor(72, 69, 66));
        shading.setColorAt(1, QColor(40, 38, 36));
    }
    const QColor edge = white ? QColor(60, 57, 54) : QColor(22, 21, 20);
    painter.setBrush(shading);
    painter.setPen(QPen(edge, 3.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPath(picture.shape);

    // The details: dark lines on a white piece, light ones on a black piece.
    const QColor detail = white ? edge : QColor(222, 218, 212, 230);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(detail, white ? 2.8 : 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPath(picture.details);
    static const QPainterPath knightEye = read_outline(KNIGHT_EYE);  // read once, the first time
    if (type == KNIGHT) painter.fillPath(knightEye, detail);
    painter.restore();
}
