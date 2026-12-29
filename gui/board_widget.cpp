#include "board_widget.h"

#include <QApplication>
#include <QFont>
#include <QFontMetricsF>
#include <QHelpEvent>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QRadialGradient>
#include <QToolTip>
#include <QVariantAnimation>

#include <algorithm>
#include <cmath>

#include "looks.h"
#include "pieces.h"
#include "style.h"
#include "touches.h"

namespace {

// These are drawn over a square. The last number is how solid they are, out
// of 255: the square still shows through.
const QColor CHECK(235, 40, 40, 230);
const QColor TARGET(0, 0, 0, 40);
const QColor HOVER(255, 255, 255, 190);  // the edge of the square under a dragged piece
const QColor DIMMED(0, 0, 0, 120);
const QColor PLAN_ARROW(225, 120, 20, 190);   // what the game plan is about
const QColor PLAN_SQUARE(235, 140, 30, 120);

// a1 (file 0, rank 0) is dark, and the colors alternate from there.
bool is_dark(Square s) { return (file_of(s) + rank_of(s)) % 2 == 0; }

}  // namespace

BoardWidget::BoardWidget(QWidget* parent) : QWidget(parent), theme(board_themes()[0]) {
    setMouseTracking(true);  // mouse moves without a button too: for the hand over a piece
    // An animation is a number that goes from 0 to 1 in this time, and says
    // each time it changed. Slow at the end ("ease out"), like a piece put down.
    slide = new QVariantAnimation(this);
    slide->setStartValue(0.0);
    slide->setEndValue(1.0);
    slide->setDuration(130);
    slide->setEasingCurve(QEasingCurve::OutCubic);
    connect(slide, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        const QRectF before = moving_rect();
        slideAt = value.toDouble();
        update(before.united(moving_rect()).toAlignedRect());
    });
    connect(slide, &QVariantAnimation::finished, this, [this] {
        slideFrom = slideTo = NO_SQUARE;
        redraw();
        ring_if_strong();
    });
    ring = new QVariantAnimation(this);
    ring->setStartValue(0.0);
    ring->setEndValue(1.0);
    connect(ring, &QVariantAnimation::valueChanged, this, [this] {
        const double size = board_rect().width() / 8;
        if (landed != NO_SQUARE) update(square_rect(landed).adjusted(-size, -size, size, size).toAlignedRect());
    });
    connect(ring, &QVariantAnimation::finished, this, [this] { landed = NO_SQUARE; });
}

void BoardWidget::ring_if_strong() {
    const bool strong = badge == Grade::BRILLIANT || badge == Grade::GREAT;
    if (!strong || landed == NO_SQUARE || badgeSquare != landed || is_look(LookId::CLASSIC) || !isVisible()) return;
    if (slideTo != NO_SQUARE || ring->state() == QAbstractAnimation::Running) return;  // it's still on its way, or has its ring
    ringGrade = badge;  // (the engine can change its mind about it on the way)
    ring->setDuration(badge == Grade::BRILLIANT ? 900 : 620);  // that one has two
    ring->start();
}

void BoardWidget::set_position(const Board& position) {
    // One move forward or back? Then that move's piece slides.
    slide->stop();
    ring->stop();
    landed = position.moves_made() == board.moves_made() + 1 ? position.last_move().to() : NO_SQUARE;
    slideFrom = slideTo = NO_SQUARE;
    if (position.moves_made() == board.moves_made() + 1 && position.last_move() != dropped) {
        Board after = board;
        const Move m = position.last_move();
        for (Move legal : legalMoves)
            if (legal == m) {
                after.make_move(m);
                if (after.fen() == position.fen()) slideFrom = m.from(), slideTo = m.to();
                break;
            }
    } else if (position.moves_made() + 1 == board.moves_made()) {
        Board before = board;
        const Move m = board.last_move();
        before.undo_move();
        if (before.fen() == position.fen()) slideFrom = m.to(), slideTo = m.from();
    }
    dropped = Move();

    board = position;
    legalMoves = {};
    generate_legal_moves(board, legalMoves);
    arrows.clear();
    marks = 0;
    markMoves.clear();
    tags.clear();
    badgeSquare = NO_SQUARE;
    badge = Grade::NONE;
    deselect();  // a half-made move belongs to the old position
    if (slideTo != NO_SQUARE && isVisible()) {
        slideAt = 0;
        slide->start();
    } else {
        slideFrom = slideTo = NO_SQUARE;
    }
}

void BoardWidget::set_arrows(const std::vector<Move>& moves) {
    if (moves == arrows) return;  // nothing to draw again
    arrows = moves;
    redraw();
}

void BoardWidget::set_marks(Bitboard squares, const std::vector<Move>& moves) {
    if (squares == marks && moves == markMoves) return;
    marks = squares;
    markMoves = moves;
    redraw();
}

void BoardWidget::set_tags(const std::vector<BoardTag>& newTags) {
    if (newTags == tags) return;
    tags = newTags;
    redraw();
}

QString BoardWidget::tip_at(QPointF point) const {
    const Square s = square_at(point);
    QStringList all;
    for (const BoardTag& t : tags) if (t.square == s && s != NO_SQUARE) all << t.tip;
    return all.join("<hr>");
}

bool BoardWidget::event(QEvent* event) {
    if (event->type() != QEvent::ToolTip) return QWidget::event(event);
    auto* help = static_cast<QHelpEvent*>(event);
    const QString tip = buttonDown ? QString() : tip_at(help->pos());
    // The tip stays while the mouse is on that square.
    if (tip.isEmpty()) QToolTip::hideText();
    else QToolTip::showText(help->globalPos(), tip, this, square_rect(square_at(help->pos())).toAlignedRect());
    return true;
}

void BoardWidget::flip() {
    flipped = !flipped;
    redraw();
}

void BoardWidget::set_theme(const BoardTheme& newTheme) {
    theme = newTheme;
    pieceImagesSize = 0;  // another look has other pieces
    redraw();
}

void BoardWidget::redraw() {
    stillReady = false;
    update();  // asks Qt to call paintEvent soon
}

void BoardWidget::set_badge(Square square, Grade grade) {
    if (square == badgeSquare && grade == badge) return;
    badgeSquare = grade == Grade::NONE ? NO_SQUARE : square;
    badge = grade;
    redraw();
    ring_if_strong();
}

void BoardWidget::set_locked(bool nowLocked) {
    locked = nowLocked;
    if (locked) deselect();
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

double BoardWidget::corner_radius() const {
    return std::max(3.0, board_rect().width() / 8 * look().boardCorners);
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
    const bool canMove = !locked && piece != NO_PIECE && color_of(piece) == board.side_to_move();
    selected = canMove ? s : NO_SQUARE;
    buttonDown = dragging = selectedBefore = false;
    hovered = NO_SQUARE;
    promotions.clear();
    unsetCursor();
    redraw();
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
        hovered = NO_SQUARE;
        promotions = moves;
        redraw();
    } else {
        if (dragging) dropped = moves[0];  // it's there already: no need to slide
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
    if (slideTo != NO_SQUARE) {  // a piece still on its way is there now
        slide->stop();
        slideFrom = slideTo = NO_SQUARE;
        redraw();
    }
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
    // The piece jumps to the mouse at once, like on the websites: it's in
    // your hand from the moment you press.
    selectedBefore = again;
    buttonDown = true;
    hovered = s;
    pressedAt = mouseAt = event->position();
    setCursor(Qt::ClosedHandCursor);
}

void BoardWidget::mouseMoveEvent(QMouseEvent* event) {
    if (!buttonDown) {  // just passing over: a hand on the pieces that can move
        const Square s = square_at(event->position());
        const Piece piece = s == NO_SQUARE ? NO_PIECE : board.piece_on(s);
        const bool canMove = !locked && promotions.empty() && piece != NO_PIECE && color_of(piece) == board.side_to_move();
        if (canMove) setCursor(Qt::OpenHandCursor);
        else unsetCursor();
        return;
    }
    // Only the piece's old and new place, and the squares it leaves and
    // enters, are drawn again. The rest of the window stays as it is.
    const QRectF before = moving_rect();
    const Square hoveredBefore = hovered;
    mouseAt = event->position();
    hovered = square_at(mouseAt);
    // A hand is never quite still, so a click moves the mouse a little too.
    // It only counts as a drag from a certain distance, which Qt knows.
    if ((mouseAt - pressedAt).manhattanLength() >= QApplication::startDragDistance()) dragging = true;
    QRectF changed = before.united(moving_rect());
    for (Square s : { hoveredBefore, hovered })
        if (s != NO_SQUARE) changed = changed.united(square_rect(s));
    update(changed.toAlignedRect().adjusted(-1, -1, 1, 1));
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
    hovered = NO_SQUARE;
    setCursor(Qt::OpenHandCursor);
    redraw();
}

void BoardWidget::leaveEvent(QEvent*) {
    if (!buttonDown) unsetCursor();
}

void BoardWidget::resizeEvent(QResizeEvent*) { stillReady = false; }

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

const QPixmap& BoardWidget::piece_image(Piece piece) {
    // Sharp on screens that Windows scales (by 125%, say): the picture gets
    // the screen's real pixels, and Qt knows it's meant to look smaller.
    const double ratio = devicePixelRatioF();
    const int size = int(std::round(board_rect().width() / 8 * ratio));
    if (size != pieceImagesSize) {
        pieceImagesSize = size;
        for (int p = 0; p < PIECE_NB; ++p) {
            QPixmap image(size, size);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing);
            draw_piece(painter, Piece(p), QRectF(0, 0, size, size));
            painter.end();
            image.setDevicePixelRatio(ratio);
            pieceImages[p] = image;
        }
    }
    return pieceImages[piece];
}

Square BoardWidget::moving_square() const {
    if (slideTo != NO_SQUARE) return slideTo;
    return buttonDown ? selected : NO_SQUARE;
}

QRectF BoardWidget::moving_rect() const {
    if (slideTo != NO_SQUARE) {
        const QRectF from = square_rect(slideFrom), to = square_rect(slideTo);
        return from.translated((to.topLeft() - from.topLeft()) * slideAt);
    }
    if (!buttonDown) return {};
    QRectF square = square_rect(selected);
    square.moveCenter(mouseAt);
    return square;
}

void BoardWidget::paintEvent(QPaintEvent*) {
    const double ratio = devicePixelRatioF();
    if (!stillReady || still.size() != size() * ratio) draw_still();

    QPainter painter(this);
    painter.drawPixmap(0, 0, still);
    if (buttonDown && hovered != NO_SQUARE) {  // a frame around the square the piece would go to
        const QRectF square = square_rect(hovered);
        const double thickness = std::max(2.0, square.width() * 0.05);
        painter.setPen(QPen(HOVER, thickness));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(square.adjusted(thickness / 2, thickness / 2, -thickness / 2, -thickness / 2));
    }
    if (landed != NO_SQUARE && ring->state() == QAbstractAnimation::Running) {
        QPainterPath inside;  // not over the board's round corners
        inside.addRoundedRect(board_rect(), corner_radius(), corner_radius());
        painter.save();
        painter.setClipPath(inside);
        paint_rings(painter, square_rect(landed).center(), board_rect().width() / 8, ring->currentValue().toDouble(), grade_color(ringGrade), ringGrade == Grade::BRILLIANT);
        painter.restore();
    }
    // Last, so that it passes over the other pieces.
    if (const Square s = moving_square(); s != NO_SQUARE) painter.drawPixmap(moving_rect().topLeft(), piece_image(board.piece_on(s)));
    if (!promotions.empty()) {
        painter.setRenderHint(QPainter::Antialiasing);
        draw_promotion_choice(painter);
    }
}

void BoardWidget::draw_still() {
    const double ratio = devicePixelRatioF();
    if (still.size() != size() * ratio) {
        still = QPixmap(size() * ratio);
        still.setDevicePixelRatio(ratio);
    }
    still.fill(Qt::transparent);
    // The squares and the letters at the edge are the same after every move:
    // they are drawn once into pictures of their own, and copied from there.
    // (Drawing them is more than half the work, in a Debug build.)
    const QString key = QString("%1 %2 %3 %4 %5 %6").arg(int(look().id)).arg(width()).arg(height()).arg(ratio)
                            .arg(theme.light.rgba() ^ (quint64(theme.dark.rgba()) << 1)).arg(flipped);
    if (key != picturesKey) draw_pictures(key);
    QPainter painter(&still);

    // Later drawing covers earlier drawing, so this goes from back to front.
    // Smooth edges (antialiasing) are only for the round things: on the
    // squares they would blend neighbors into a thin line when Windows scales
    // the screen by, say, 125%.
    painter.drawPixmap(0, 0, squaresPicture);
    draw_highlights(painter);
    painter.setRenderHint(QPainter::Antialiasing);
    // Round corners: everything outside a rounded rectangle is cut away
    // again. "DestinationOut" paints holes instead of color.
    const QRectF all = board_rect();
    const double radius = corner_radius();
    QPainterPath corners;
    corners.addRect(all);
    QPainterPath inside;
    inside.addRoundedRect(all, radius, radius);
    painter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    painter.fillPath(corners.subtracted(inside), Qt::black);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    // The letters: only the bottom row and the left column have any.
    const QRectF all8 = board_rect();
    const double square = all8.width() / 8;
    for (const QRectF strip : { QRectF(all8.left(), all8.bottom() - square, all8.width(), square),
                                QRectF(all8.left(), all8.top(), square, all8.height()) })
        painter.drawPixmap(strip, lettersPicture, QRectF(strip.topLeft() * ratio, strip.size() * ratio));
    draw_targets(painter);

    const Square moving = moving_square();
    for (int s = 0; s < SQUARE_NB; ++s) {
        const Piece piece = board.piece_on(Square(s));
        if (piece == NO_PIECE || s == moving) continue;
        painter.drawPixmap(square_rect(Square(s)).topLeft(), piece_image(piece));
    }
    // The most important arrow last, so it lies on top where they cross.
    if (marks || !markMoves.empty()) {
        for (Move m : markMoves) draw_arrow(painter, m, PLAN_ARROW, false);
    } else {
        for (int i = int(arrows.size()) - 1; i >= 0; --i) draw_arrow(painter, arrows[i], i == 0 ? look().bestArrow : look().otherArrow, i == 0);
    }
    if (slideTo == NO_SQUARE) draw_tags(painter), draw_badge(painter);  // after the piece has arrived
    stillReady = true;
}

void BoardWidget::draw_pictures(const QString& key) {
    picturesKey = key;
    const double ratio = devicePixelRatioF();
    squaresPicture = QPixmap(size() * ratio);
    squaresPicture.setDevicePixelRatio(ratio);
    squaresPicture.fill(Qt::transparent);
    QPainter onSquares(&squaresPicture);
    draw_squares(onSquares);
    onSquares.end();

    lettersPicture = QPixmap(size() * ratio);
    lettersPicture.setDevicePixelRatio(ratio);
    lettersPicture.fill(Qt::transparent);
    QPainter onLetters(&lettersPicture);
    onLetters.setRenderHint(QPainter::Antialiasing);
    draw_coordinates(onLetters);
}

void BoardWidget::draw_squares(QPainter& painter) const {
    for (int s = 0; s < SQUARE_NB; ++s) painter.fillRect(square_rect(Square(s)), is_dark(Square(s)) ? theme.dark : theme.light);
}

// Colors on squares that matter now: the last move, a king in check, and the
// selected piece.
void BoardWidget::draw_highlights(QPainter& painter) const {
    if (board.moves_made() > 0) {
        painter.fillRect(square_rect(board.last_move().from()), look().lastMove);
        painter.fillRect(square_rect(board.last_move().to()), look().lastMove);
    }
    if (board.in_check()) {  // a red glow around the king, strongest in the middle
        const QRectF square = square_rect(board.king_square(board.side_to_move()));
        QRadialGradient glow(square.center(), square.width() * 0.7);
        glow.setColorAt(0, CHECK);
        glow.setColorAt(0.45, QColor(CHECK.red(), CHECK.green(), CHECK.blue(), 150));
        glow.setColorAt(1, Qt::transparent);
        painter.fillRect(square, glow);
    }
    for (Bitboard b = marks; b;) painter.fillRect(square_rect(pop_lsb(b)), PLAN_SQUARE);
    if (selected != NO_SQUARE) painter.fillRect(square_rect(selected), look().selected);
}

// The letters along the bottom and the numbers up the left side, small and
// in the corner of the edge squares, in the other square color.
void BoardWidget::draw_coordinates(QPainter& painter) const {
    const double size = board_rect().width() / 8;
    QFont font = painter.font();
    if (*look().boardFont) font.setFamily(look().boardFont);
    font.setPixelSize(std::max(9, int(size * 0.17)));
    font.setBold(true);
    painter.setFont(font);

    const double margin = size * 0.05;
    const int bottomRank = flipped ? 7 : 0, leftFile = flipped ? 7 : 0;
    for (int i = 0; i < 8; ++i) {
        const Square bottom = make_square(i, bottomRank);
        painter.setPen(is_dark(bottom) ? theme.light : theme.dark);
        painter.drawText(square_rect(bottom).adjusted(margin, margin, -margin, -margin),
                         Qt::AlignRight | Qt::AlignBottom, QString(QChar('a' + i)));

        const Square left = make_square(leftFile, i);
        painter.setPen(is_dark(left) ? theme.light : theme.dark);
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
            const double thickness = size * 0.09;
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
void BoardWidget::draw_arrow(QPainter& painter, Move move, const QColor& color, bool thick) const {
    const QPointF from = square_rect(move.from()).center(), to = square_rect(move.to()).center();
    const double size = board_rect().width() / 8;
    const QLineF line(from, to);
    const double length = line.length(), neck = length - size * 0.38;  // where the head begins
    const double start = size * 0.1, half = size * (thick ? 0.08 : 0.045), headHalf = size * (thick ? 0.2 : 0.15);

    // Draw it as if it pointed to the right from (0, 0), and let the painter
    // turn it. (Qt counts a line's angle the other way around.)
    painter.save();
    painter.translate(from);
    painter.rotate(-line.angle());
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawPolygon(QPolygonF({ { start, -half }, { neck, -half }, { neck, -headHalf }, { length, 0 },
                                    { neck, headHalf }, { neck, half }, { start, half } }));
    painter.restore();
}

// The icon sits in the top right corner of the square, with a soft shadow.
void BoardWidget::draw_badge(QPainter& painter) const {
    if (badgeSquare == NO_SQUARE) return;
    const QRectF square = square_rect(badgeSquare);
    const double size = square.width() * 0.36;
    const QRectF circle(square.right() - size - square.width() * 0.02, square.top() + square.width() * 0.02, size, size);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 70));
    painter.drawEllipse(circle.translated(0, size * 0.06));
    draw_grade(painter, badge, circle);
}

// A small sign with the word at the lower edge of the square.
void BoardWidget::draw_tags(QPainter& painter) const {
    QFont font = painter.font();
    font.setBold(true);
    // All in one size, so that no word looks more important than another: as large
    // as the longest of them allows.
    const double width = square_rect(Square(0)).width(), padding = width * 0.035;
    font.setPixelSize(100);
    const double longest = QFontMetricsF(font).horizontalAdvance("Badly guarded") / 100;
    font.setPixelSize(std::max(7, int((width - 2 * padding) / longest)));
    for (const BoardTag& t : tags) {
        if (!t.drawn) continue;
        const QRectF square = square_rect(t.square);
        const double wide = QFontMetricsF(font).horizontalAdvance(t.word) + 2 * padding;
        const double high = QFontMetricsF(font).height() * 1.02;
        const QRectF sign(square.center().x() - wide / 2, square.bottom() - high - square.height() * 0.02, wide, high);
        painter.setPen(QPen(QColor(255, 255, 255, 170), 1));
        painter.setBrush(t.good ? look().goodTag : look().badTag);
        painter.drawRoundedRect(sign, high * 0.3, high * 0.3);
        painter.setPen(Qt::white);
        painter.setFont(font);
        painter.drawText(sign, Qt::AlignCenter, t.word);
    }
}

// Darkens the board and shows the four pieces a pawn can become.
void BoardWidget::draw_promotion_choice(QPainter& painter) const {
    painter.fillRect(board_rect(), DIMMED);
    for (int i = 0; i < int(promotions.size()); ++i) {
        const QRectF square = square_rect(promotion_square(i));
        painter.fillRect(square, theme.light);
        draw_piece(painter, make_piece(board.side_to_move(), promotions[i].promotion_type()), square);
    }
}
