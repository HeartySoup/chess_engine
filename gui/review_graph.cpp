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

// Only the moves worth finding get an icon on the graph: the bad ones (a
// blunder's is the biggest), and the brilliant and great ones.
double icon_radius(Grade grade) {
    switch (grade) {
    case Grade::BRILLIANT: return 7.5;
    case Grade::GREAT: return 6.5;
    case Grade::BLUNDER: return 7.5;
    case Grade::MISTAKE: return 6.5;
    case Grade::INACCURACY: return 6;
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
    outline.addRoundedRect(QRectF(rect()), 6, 6);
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

    // The move on the board, and the one you point at.
    for (const int index : { hovered, current }) {
        if (index < 0 || index >= int(points.size())) continue;
        painter.fillRect(QRectF(place(index).x() - 1, 0, 2, height()), index == current ? c.accent : UNKNOWN);
    }

    // Each icon gets a dark ring, to stand out from the white part too.
    for (int i = 0; i < int(points.size()); ++i) {
        const double radius = icon_radius(points[i].grade);
        if (radius == 0) continue;
        QPointF center = place(i);
        center.setY(std::clamp(center.y(), radius + 2, height() - radius - 2));
        painter.setPen(Qt::NoPen);
        painter.setBrush(c.evalBlack);
        painter.drawEllipse(center, radius + 1.5, radius + 1.5);
        draw_grade(painter, points[i].grade, QRectF(center.x() - radius, center.y() - radius, 2 * radius, 2 * radius));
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
