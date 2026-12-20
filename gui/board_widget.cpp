#include "board_widget.h"

#include <QFont>
#include <QPainter>
#include <QTransform>

#include <algorithm>

namespace {

const QColor LIGHT_SQUARE(240, 217, 181);
const QColor DARK_SQUARE(181, 136, 99);
const QColor WHITE_PIECE(255, 255, 255);
const QColor BLACK_PIECE(30, 30, 30);

// The chess symbols, by PieceType. Unicode has two sets: drawn as lines
// (meant for White) and filled in (meant for Black).
constexpr char16_t LINE_SYMBOLS[PIECE_TYPE_NB] = { u'\u2659', u'\u2658', u'\u2657', u'\u2656', u'\u2655', u'\u2654' };
constexpr char16_t SOLID_SYMBOLS[PIECE_TYPE_NB] = { u'\u265F', u'\u265E', u'\u265D', u'\u265C', u'\u265B', u'\u265A' };

// One symbol's shape. The font can be any size: the shape is scaled later.
QPainterPath symbol_path(char16_t symbol) {
    QFont font("Segoe UI Symbol");  // comes with Windows
    font.setPixelSize(200);
    QPainterPath path;
    path.addText(0, 0, font, QString(QChar(symbol)));
    return path;
}

}  // namespace

BoardWidget::BoardWidget(QWidget* parent) : QWidget(parent) {
    for (int pt = 0; pt < PIECE_TYPE_NB; ++pt) {
        const QPainterPath lines = symbol_path(LINE_SYMBOLS[pt]);
        const QPainterPath solid = symbol_path(SOLID_SYMBOLS[pt]);

        // The space between a piece's lines is empty, so the board would show
        // through. The body fills it: a path is made of closed loops, and
        // joining each loop, filled in, covers everything up to the outer edge.
        QPainterPath body;
        for (const QPolygonF& loop : lines.toSubpathPolygons()) {
            QPainterPath filled;
            filled.addPolygon(loop);
            body = body.united(filled);
        }

        // Scale from the font's size to a square 1 wide. Every piece gets the
        // same scale, so a pawn stays smaller than a king. Then move it to
        // the middle of the square, standing on the same line as the others.
        constexpr double SCALE = 0.95 / 200, FLOOR = 0.92;
        const auto fit = [&](const QPainterPath& path) {
            const QRectF box = path.boundingRect();
            QTransform t;
            t.translate(0.5, FLOOR);
            t.scale(SCALE, SCALE);
            t.translate(-box.center().x(), -box.bottom());
            return t.map(path);
        };
        shapes[pt] = { fit(body), fit(lines), fit(solid) };
    }
}

void BoardWidget::set_position(const Board& position) {
    board = position;
    update();  // asks Qt to call paintEvent soon
}

QRectF BoardWidget::board_rect() const {
    // A whole number per square, so that all squares come out the same size.
    const int squareSize = std::min(width(), height()) / 8;
    const int size = squareSize * 8;
    return QRectF((width() - size) / 2, (height() - size) / 2, size, size);
}

QRectF BoardWidget::square_rect(Square s) const {
    const QRectF all = board_rect();
    const double size = all.width() / 8;
    // On screen y grows downwards, but ranks count upwards: rank 8 is on top.
    return QRectF(all.left() + file_of(s) * size, all.top() + (7 - rank_of(s)) * size, size, size);
}

void BoardWidget::paintEvent(QPaintEvent*) {
    QPainter painter(this);

    // Later drawing covers earlier drawing, so this goes from back to front.
    // Smooth edges (antialiasing) are only for the pieces: on the squares they
    // would blend neighbors into a thin line when Windows scales the screen
    // by, say, 125%.
    draw_squares(painter);
    painter.setRenderHint(QPainter::Antialiasing);
    draw_coordinates(painter);
    for (int s = 0; s < SQUARE_NB; ++s) {
        const Piece piece = board.piece_on(Square(s));
        if (piece != NO_PIECE) draw_piece(painter, piece, square_rect(Square(s)));
    }
}

void BoardWidget::draw_squares(QPainter& painter) const {
    for (int s = 0; s < SQUARE_NB; ++s) {
        // a1 (file 0, rank 0) is dark, and the colors alternate from there.
        const bool dark = (file_of(Square(s)) + rank_of(Square(s))) % 2 == 0;
        painter.fillRect(square_rect(Square(s)), dark ? DARK_SQUARE : LIGHT_SQUARE);
    }
}

// The letters along the bottom and the numbers up the left side, small and
// in the corner of the edge squares, in the other square color.
void BoardWidget::draw_coordinates(QPainter& painter) const {
    const double size = board_rect().width() / 8;
    QFont font = painter.font();
    font.setPixelSize(std::max(9, int(size * 0.17)));
    font.setBold(true);
    painter.setFont(font);

    const double margin = size * 0.05;
    for (int i = 0; i < 8; ++i) {
        const QRectF bottom = square_rect(make_square(i, 0)).adjusted(margin, margin, -margin, -margin);
        painter.setPen(i % 2 == 0 ? LIGHT_SQUARE : DARK_SQUARE);
        painter.drawText(bottom, Qt::AlignRight | Qt::AlignBottom, QString(QChar('a' + i)));

        const QRectF left = square_rect(make_square(0, i)).adjusted(margin, margin, -margin, -margin);
        painter.drawText(left, Qt::AlignLeft | Qt::AlignTop, QString(QChar('1' + i)));
    }
}

void BoardWidget::draw_piece(QPainter& painter, Piece piece, const QRectF& square) const {
    const PieceShape& shape = shapes[type_of(piece)];

    // The shapes are drawn for a square 1 wide at (0, 0). Instead of changing
    // them, move and stretch the painter's coordinates onto this square.
    painter.save();
    painter.translate(square.topLeft());
    painter.scale(square.width(), square.height());
    if (color_of(piece) == WHITE) {
        painter.fillPath(shape.body, WHITE_PIECE);
        painter.fillPath(shape.outline, BLACK_PIECE);
    } else {
        painter.fillPath(shape.body, WHITE_PIECE);  // shows through the details
        painter.fillPath(shape.solid, BLACK_PIECE);
    }
    painter.restore();  // back to normal coordinates
}
