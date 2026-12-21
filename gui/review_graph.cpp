#include "review_graph.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QToolTip>

#include <algorithm>
#include <cmath>

#include "style.h"

namespace {

const QColor UNKNOWN(120, 120, 120);

constexpr int MARGIN = 8;  // room at the sides for an icon on the first or last move

// Only the moves worth finding get a mark on the graph, like on chessigma:
// the brilliant and great ones, and the mistakes and blunders. (Inaccuracies
// would crowd it.) All marks are the same size.
double icon_radius(Grade grade) {
    switch (grade) {
    case Grade::BRILLIANT:
    case Grade::GREAT:
    case Grade::MISTAKE:
    case Grade::BLUNDER: return 6;
    default: return 0;
    }
}

}  // namespace

ReviewGraph::ReviewGraph(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);  // tell us about the mouse also when no button is down
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setCursor(Qt::PointingHandCursor);
}

void ReviewGraph::set_points(std::vector<Point> newPoints) {
    points = std::move(newPoints);
    if (hovered >= int(points.size())) hovered = -1;
    update();
}

void ReviewGraph::set_current(int index) {
    current = index;
    update();
}

QPointF ReviewGraph::place(int index) const {
    const double step = points.size() > 1 ? double(width() - 2 * MARGIN) / double(points.size() - 1) : 0;
    return { MARGIN + step * index, height() * (1 - points[index].points.value_or(0.5)) };
}

int ReviewGraph::index_at(double x) const {
    if (points.empty()) return -1;
    const double share = (x - MARGIN) / std::max(1, width() - 2 * MARGIN);
    return std::clamp(int(std::lround(share * double(points.size() - 1))), 0, int(points.size()) - 1);
}

void ReviewGraph::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath outline;  // round corners
    outline.addRoundedRect(QRectF(rect()), 8, 8);
    painter.setClipPath(outline);
    const Colors& c = colors();
    painter.fillRect(rect(), c.raised);

    // Each stretch of positions that are known: black, with White's part on it.
    const int count = int(points.size());
    for (int first = 0; first < count; ++first) {
        if (!points[first].points) continue;
        int last = first;
        while (last + 1 < count && points[last + 1].points) ++last;

        // At both ends of the game it goes on to the edge of the widget.
        const double left = first == 0 ? 0 : place(first).x();
        const double right = last == count - 1 ? width() : place(last).x();
        QPolygonF white;
        white << QPointF(left, height()) << QPointF(left, place(first).y());
        for (int i = first; i <= last; ++i) white << place(i);
        white << QPointF(right, place(last).y()) << QPointF(right, height());
        painter.fillRect(QRectF(left, 0, right - left, height()), c.evalBlack);
        painter.setPen(Qt::NoPen);
        painter.setBrush(c.evalWhite);
        painter.drawPolygon(white);
        first = last;
    }
    painter.fillRect(QRectF(0, height() / 2.0 - 0.5, width(), 1), QColor(128, 128, 128, 140));

    // Where the mouse points: a faint line. The move on the board: a line in
    // the accent color.
    const auto inside = [&](int index) { return index >= 0 && index < int(points.size()); };
    if (inside(hovered) && hovered != current) painter.fillRect(QRectF(place(hovered).x() - 0.5, 0, 1, height()), QColor(128, 128, 128, 160));
    if (inside(current)) painter.fillRect(QRectF(place(current).x() - 1, 0, 2, height()), c.accent);

    // A mark sits right on the curve, at the score after the move, with a
    // soft shadow under it instead of an edge.
    const auto mark_at = [&](int i, double radius) {
        QPointF center = place(i);
        center.setY(std::clamp(center.y(), radius + 1, height() - radius - 1));
        return center;
    };
    for (int i = 0; i < int(points.size()); ++i) {
        const double radius = icon_radius(points[i].grade);
        if (radius == 0 || i == current) continue;
        const QPointF center = mark_at(i, radius);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0, 0, 0, 70));
        painter.drawEllipse(center + QPointF(0, 1), radius + 0.8, radius + 0.8);
        draw_grade(painter, points[i].grade, QRectF(center.x() - radius, center.y() - radius, 2 * radius, 2 * radius));
    }
    // The move on the board last, on top: its mark a little bigger with a
    // white ring, or if it has none, a dot on the curve.
    if (inside(current) && points[current].points) {
        const double radius = icon_radius(points[current].grade);
        if (radius > 0) {
            const QPointF center = mark_at(current, radius + 1.5);
            painter.setPen(Qt::NoPen);
            painter.setBrush(Qt::white);
            painter.drawEllipse(center, radius + 3, radius + 3);
            draw_grade(painter, points[current].grade, QRectF(center.x() - radius - 1.5, center.y() - radius - 1.5, 2 * radius + 3, 2 * radius + 3));
        } else {
            const QPointF center = mark_at(current, 5);
            painter.setPen(QPen(Qt::white, 1.5));
            painter.setBrush(c.accent);
            painter.drawEllipse(center, 4, 4);
        }
    }
}

void ReviewGraph::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && !points.empty()) Q_EMIT point_clicked(index_at(event->position().x()));
}

void ReviewGraph::mouseMoveEvent(QMouseEvent* event) {
    const int index = index_at(event->position().x());
    if (index < 0) return;
    // With the button held down, the board follows the mouse.
    if ((event->buttons() & Qt::LeftButton) && index != current) Q_EMIT point_clicked(index);
    if (index == hovered) return;
    hovered = index;
    QToolTip::showText(event->globalPosition().toPoint(), points[index].tip, this);
    update();
}

void ReviewGraph::leaveEvent(QEvent*) {
    hovered = -1;
    update();
}
