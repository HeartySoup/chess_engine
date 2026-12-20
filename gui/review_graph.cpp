#include "review_graph.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QToolTip>

#include <algorithm>
#include <cmath>

namespace {

// The same colors as the evaluation bar.
const QColor WHITE_SIDE(245, 245, 245);
const QColor BLACK_SIDE(55, 55, 55);
const QColor MIDDLE(200, 60, 40);
const QColor CURSOR(0x33, 0x8c, 0xed);
const QColor UNKNOWN(120, 120, 120);

constexpr int MARGIN = 7;  // room at the sides for a dot on the first or last move

double dot_radius(Judgment judgment) {
    return judgment == Judgment::BLUNDER ? 5 : judgment == Judgment::MISTAKE ? 4.5 : 4;
}

}  // namespace

QColor judgment_color(Judgment judgment) {
    switch (judgment) {
    case Judgment::INACCURACY: return QColor(0x33, 0x8c, 0xed);
    case Judgment::MISTAKE: return QColor(0xf2, 0xa6, 0x00);
    case Judgment::BLUNDER: return QColor(0xec, 0x46, 0x47);
    default: return UNKNOWN;
    }
}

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
    painter.fillRect(rect(), UNKNOWN);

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
        painter.fillRect(QRectF(left, 0, right - left, height()), BLACK_SIDE);
        painter.setPen(Qt::NoPen);
        painter.setBrush(WHITE_SIDE);
        painter.drawPolygon(white);
        first = last;
    }
    painter.fillRect(QRectF(0, height() / 2.0 - 0.5, width(), 1), MIDDLE);

    // The move on the board, and the one you point at.
    for (const int index : { hovered, current }) {
        if (index < 0 || index >= int(points.size())) continue;
        painter.fillRect(QRectF(place(index).x() - 1, 0, 2, height()), index == current ? CURSOR : UNKNOWN);
    }

    // Each dot gets a dark ring, to stand out from the white part too.
    for (int i = 0; i < int(points.size()); ++i) {
        if (points[i].judgment == Judgment::FINE) continue;
        const double radius = dot_radius(points[i].judgment);
        QPointF center = place(i);
        center.setY(std::clamp(center.y(), radius + 2, height() - radius - 2));
        painter.setPen(QPen(BLACK_SIDE, 2));
        painter.setBrush(judgment_color(points[i].judgment));
        painter.drawEllipse(center, radius, radius);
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
