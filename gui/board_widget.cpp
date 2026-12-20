#include "board_widget.h"

#include <QApplication>
#include <QFont>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QTransform>

#include <algorithm>
#include <cmath>

namespace {

const QColor LIGHT_SQUARE(240, 217, 181);
const QColor DARK_SQUARE(181, 136, 99);
const QColor WHITE_PIECE(255, 255, 255);
const QColor BLACK_PIECE(30, 30, 30);

// These are drawn over a square. The last number is how solid they are, out
// of 255: the square still shows through.
const QColor LAST_MOVE(255, 210, 0, 95);
const QColor SELECTED(70, 140, 60, 140);
const QColor CHECK(220, 30, 30, 150);
const QColor TARGET(30, 60, 20, 90);
const QColor DIMMED(0, 0, 0, 120);
const QColor BEST_ARROW(30, 100, 200, 185);
const QColor OTHER_ARROW(30, 100, 200, 105);

// a1 (file 0, rank 0) is dark, and the colors alternate from there.
bool is_dark(Square s) { return (file_of(s) + rank_of(s)) % 2 == 0; }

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
    legalMoves = {};
    generate_legal_moves(board, legalMoves);
    arrows.clear();
    deselect();  // a half-made move belongs to the old position
}

void BoardWidget::set_arrows(const std::vector<Move>& moves) {
    if (moves == arrows) return;  // nothing to draw again
    arrows = moves;
    update();
}

void BoardWidget::flip() {
    flipped = !flipped;
    update();  // asks Qt to call paintEvent soon
}

// ---------------------------------------------------------------------------
// Where things are
// ---------------------------------------------------------------------------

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
    // Turned around, rank 1 is on top and the h-file is on the left.
    const int column = flipped ? 7 - file_of(s) : file_of(s);
    const int row = flipped ? rank_of(s) : 7 - rank_of(s);
    return QRectF(all.left() + column * size, all.top() + row * size, size, size);
}

Square BoardWidget::square_at(QPointF point) const {
    const QRectF all = board_rect();
    const double size = all.width() / 8;
    // floor, not int(): int() rounds towards 0, so a point just left of the
    // board (-0.5) would count as column 0.
    const int column = int(std::floor((point.x() - all.left()) / size));
    const int row = int(std::floor((point.y() - all.top()) / size));
    if (column < 0 || column > 7 || row < 0 || row > 7) return NO_SQUARE;
    return flipped ? make_square(7 - column, row) : make_square(column, 7 - row);
}

// ---------------------------------------------------------------------------
// Making moves
//
// There are two ways to move, and both start with pressing the button on a
// piece, which selects it:
//   - drag: hold the button, move the mouse, and let go on the target square
//   - click: let go right away, then click the target square
// ---------------------------------------------------------------------------

void BoardWidget::select(Square s) {
    const Piece piece = s == NO_SQUARE ? NO_PIECE : board.piece_on(s);
    const bool canMove = piece != NO_PIECE && color_of(piece) == board.side_to_move();
    selected = canMove ? s : NO_SQUARE;
    buttonDown = dragging = selectedBefore = false;
    promotions.clear();
    update();
}

std::vector<Move> BoardWidget::moves_to(Square to) const {
    std::vector<Move> found;
    if (selected == NO_SQUARE || to == NO_SQUARE) return found;
    for (Move m : legalMoves)
        if (m.from() == selected && m.to() == to) found.push_back(m);
    return found;
}

bool BoardWidget::try_move_to(Square to) {
    const std::vector<Move> moves = moves_to(to);
    if (moves.empty()) return false;

    if (moves.size() > 1) {  // a promotion: ask which piece before playing it
        buttonDown = dragging = false;
        promotions = moves;
        update();
    } else {
        deselect();
        Q_EMIT move_made(moves[0]);  // send the signal
    }
    return true;
}

Square BoardWidget::promotion_square(int i) const {
    const Square to = promotions[0].to();
    return make_square(file_of(to), rank_of(to) == 7 ? 7 - i : i);
}

void BoardWidget::mousePressEvent(QMouseEvent* event) {
    const Square s = square_at(event->position());
    if (event->button() != Qt::LeftButton) {  // any other button: never mind
        deselect();
        return;
    }

    if (!promotions.empty()) {  // choosing a piece; a click anywhere else cancels the move
        for (int i = 0; i < int(promotions.size()); ++i) {
            if (promotion_square(i) == s) {
                const Move chosen = promotions[i];  // a copy: deselect empties the list
                deselect();
                Q_EMIT move_made(chosen);
                return;
            }
        }
        deselect();
        return;
    }

    if (try_move_to(s)) return;  // the second click of a move

    const bool again = s != NO_SQUARE && s == selected;
    select(s);
    if (selected == NO_SQUARE) return;
    selectedBefore = again;
    buttonDown = true;
    pressedAt = mouseAt = event->position();
}

void BoardWidget::mouseMoveEvent(QMouseEvent* event) {
    if (!buttonDown) return;
    mouseAt = event->position();
    // A hand is never quite still, so a click moves the mouse a little too.
    // It only counts as a drag from a certain distance, which Qt knows.
    if ((mouseAt - pressedAt).manhattanLength() >= QApplication::startDragDistance()) dragging = true;
    if (dragging) update();
}

void BoardWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !buttonDown) return;
    if (dragging) {
        if (try_move_to(square_at(event->position()))) return;
    } else if (selectedBefore) {  // a second click on the same piece lets go of it
        deselect();
        return;
    }
    // Not a move (yet): the piece goes back to its square and stays selected.
    buttonDown = dragging = false;
    update();
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

void BoardWidget::paintEvent(QPaintEvent*) {
    QPainter painter(this);

    // Later drawing covers earlier drawing, so this goes from back to front.
    // Smooth edges (antialiasing) are only for the round things: on the
    // squares they would blend neighbors into a thin line when Windows scales
    // the screen by, say, 125%.
    draw_squares(painter);
    draw_highlights(painter);
    painter.setRenderHint(QPainter::Antialiasing);
    draw_coordinates(painter);
    draw_targets(painter);

    for (int s = 0; s < SQUARE_NB; ++s) {
        const Piece piece = board.piece_on(Square(s));
        if (piece == NO_PIECE) continue;
        // The piece being dragged leaves a faint copy where it came from.
        painter.setOpacity(dragging && s == selected ? 0.3 : 1.0);
        draw_piece(painter, piece, square_rect(Square(s)));
    }
    painter.setOpacity(1.0);
    // The most important arrow last, so it lies on top where they cross.
    for (int i = int(arrows.size()) - 1; i >= 0; --i) draw_arrow(painter, i);

    if (dragging) {  // last, so it passes over the other pieces
        QRectF square = square_rect(selected);
        square.moveCenter(mouseAt);
        draw_piece(painter, board.piece_on(selected), square);
    }
    if (!promotions.empty()) draw_promotion_choice(painter);
}

void BoardWidget::draw_squares(QPainter& painter) const {
    for (int s = 0; s < SQUARE_NB; ++s)
        painter.fillRect(square_rect(Square(s)), is_dark(Square(s)) ? DARK_SQUARE : LIGHT_SQUARE);
}

// Colors on squares that matter now: the last move, a king in check, and the
// selected piece.
void BoardWidget::draw_highlights(QPainter& painter) const {
    if (board.moves_made() > 0) {
        painter.fillRect(square_rect(board.last_move().from()), LAST_MOVE);
        painter.fillRect(square_rect(board.last_move().to()), LAST_MOVE);
    }
    if (board.in_check()) painter.fillRect(square_rect(board.king_square(board.side_to_move())), CHECK);
    if (selected != NO_SQUARE) painter.fillRect(square_rect(selected), SELECTED);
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
    const int bottomRank = flipped ? 7 : 0, leftFile = flipped ? 7 : 0;
    for (int i = 0; i < 8; ++i) {
        const Square bottom = make_square(i, bottomRank);
        painter.setPen(is_dark(bottom) ? LIGHT_SQUARE : DARK_SQUARE);
        painter.drawText(square_rect(bottom).adjusted(margin, margin, -margin, -margin),
                         Qt::AlignRight | Qt::AlignBottom, QString(QChar('a' + i)));

        const Square left = make_square(leftFile, i);
        painter.setPen(is_dark(left) ? LIGHT_SQUARE : DARK_SQUARE);
        painter.drawText(square_rect(left).adjusted(margin, margin, -margin, -margin),
                         Qt::AlignLeft | Qt::AlignTop, QString(QChar('1' + i)));
    }
}

// Where the selected piece can go: a dot on an empty square, a ring around a
// piece it can take.
void BoardWidget::draw_targets(QPainter& painter) const {
    if (selected == NO_SQUARE) return;
    for (Move m : legalMoves) {
        if (m.from() != selected) continue;
        // A promotion is four moves to one square. Draw it once, or the
        // see-through dots would add up to a darker one.
        if (m.is_promotion() && m.promotion_type() != QUEEN) continue;

        const QRectF square = square_rect(m.to());
        const double size = square.width();
        if (m.is_capture()) {
            const double thickness = size * 0.08;
            painter.setPen(QPen(TARGET, thickness));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(square.center(), (size - thickness) / 2, (size - thickness) / 2);
        } else {
            painter.setPen(Qt::NoPen);
            painter.setBrush(TARGET);
            painter.drawEllipse(square.center(), size * 0.16, size * 0.16);
        }
    }
}

// From the middle of one square to the middle of another. It's one shape, not
// a line and a triangle: where two see-through shapes overlap, it gets darker.
void BoardWidget::draw_arrow(QPainter& painter, int i) const {
    const QPointF from = square_rect(arrows[i].from()).center(), to = square_rect(arrows[i].to()).center();
    const double size = board_rect().width() / 8;
    const QLineF line(from, to);
    const double length = line.length(), neck = length - size * 0.38;  // where the head begins
    const double start = size * 0.1, half = size * (i == 0 ? 0.08 : 0.045), headHalf = size * (i == 0 ? 0.2 : 0.15);

    // Draw it as if it pointed to the right from (0, 0), and let the painter
    // turn it. (Qt counts a line's angle the other way around.)
    painter.save();
    painter.translate(from);
    painter.rotate(-line.angle());
    painter.setPen(Qt::NoPen);
    painter.setBrush(i == 0 ? BEST_ARROW : OTHER_ARROW);
    painter.drawPolygon(QPolygonF({ { start, -half }, { neck, -half }, { neck, -headHalf }, { length, 0 },
                                    { neck, headHalf }, { neck, half }, { start, half } }));
    painter.restore();
}

// Darkens the board and shows the four pieces a pawn can become.
void BoardWidget::draw_promotion_choice(QPainter& painter) const {
    painter.fillRect(board_rect(), DIMMED);
    for (int i = 0; i < int(promotions.size()); ++i) {
        const QRectF square = square_rect(promotion_square(i));
        painter.fillRect(square, LIGHT_SQUARE);
        draw_piece(painter, make_piece(board.side_to_move(), promotions[i].promotion_type()), square);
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
