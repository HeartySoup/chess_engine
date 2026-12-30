#include "touches.h"

#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>

#include "style.h"

namespace {

QColor faded(QColor color, double alpha) {
    color.setAlphaF(float(std::clamp(alpha, 0.0, 1.0)));
    return color;
}

QColor between(const QColor& a, const QColor& b, double share) {
    const auto mix = [&](int from, int to) { return int(std::lround(from + (to - from) * share)); };
    return QColor(mix(a.red(), b.red()), mix(a.green(), b.green()), mix(a.blue(), b.blue()));
}

// Light that gets weaker the way real light does: slowly at first, then
// quickly, and so gently at the end that nobody sees where it stops. (With just
// a few colors in the gradient, the eye finds a stripe at each of them.) It
// changes from the first color to the second on the way.
void fade_out(QGradient& gradient, const QColor& near, const QColor& far, double strength) {
    constexpr int STEPS = 24;
    const auto bell = [](double x) { return std::exp(-5.0 * x * x); };
    for (int i = 0; i <= STEPS; ++i) {
        const double x = double(i) / STEPS;
        gradient.setColorAt(x, faded(between(near, far, std::sqrt(x)), strength * (bell(x) - bell(1)) / (1 - bell(1))));
    }
}

// The title bar above the page and the status line under it have the plain color.
// So the page gets back to it at those edges, or there would be a hard line.
void soften_edges(QPainter& painter, const QRectF& page) {
    constexpr double HIGH = 34;
    const QColor plain = colors().window;
    QLinearGradient top(0, page.top(), 0, page.top() + HIGH), bottom(0, page.bottom(), 0, page.bottom() - HIGH);
    for (QLinearGradient* each : { &top, &bottom }) each->setColorAt(0, plain), each->setColorAt(1, faded(plain, 0));
    painter.fillRect(QRectF(page.left(), page.top(), page.width(), HIGH), top);
    painter.fillRect(QRectF(page.left(), page.bottom() - HIGH, page.width(), HIGH), bottom);
}

}  // namespace

void paint_echoes(QPainter& painter, const QRectF& page, const QRectF& board) {
    const double size = board.width() / 8;
    constexpr int FAR = 5;  // squares, until nothing is left of them
    painter.setRenderHint(QPainter::Antialiasing, false);
    for (int row = -FAR; row < 8 + FAR; ++row)
        for (int column = -FAR; column < 8 + FAR; ++column) {
            const QRectF square(board.left() + column * size, board.top() + row * size, size, size);
            const int away = std::max({ -column, column - 7, -row, row - 7 });
            if (away <= 0 || (row + column) % 2 != 0 || !square.intersects(page)) continue;
            painter.fillRect(square, QColor(150, 170, 220, int(20 * (1 - double(away - 1) / FAR))));
        }
    soften_edges(painter, page);
}

void paint_ember(QPainter& painter, const QRectF& bar, double meet, bool whiteBelow) {
    // It dies down towards the ends of the bar, instead of going out at once
    // when one color has it all.
    const double room = std::clamp(std::min(meet - bar.top(), bar.bottom() - meet) / 36, 0.0, 1.0);
    const double strength = room * room * (3 - 2 * room);  // starts and ends gently
    if (strength <= 0) return;

    const double wide = bar.width(), dark = whiteBelow ? -1 : 1;  // which way black's part is
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.translate(bar.center().x(), meet);

    // On black's part it's like the sky just after sunset: the farther from
    // white's, the redder. A round light, stretched, so the sides are a bit darker.
    painter.save();
    painter.setClipRect(QRectF(-wide / 2, dark < 0 ? -bar.height() : 0, wide, bar.height()), Qt::IntersectClip);
    painter.scale(wide * 1.7, 64);
    QRadialGradient glow(0, 0, 1);
    fade_out(glow, QColor(244, 158, 104), QColor(150, 62, 72), 0.62 * strength);
    painter.fillRect(QRectF(-1, -1, 2, 2), glow);
    painter.restore();

    // On white's part it's only a warm tint.
    QLinearGradient tint(0, 0, 0, -dark * 54);
    fade_out(tint, QColor(255, 190, 132), QColor(250, 208, 166), 0.62 * strength);
    painter.fillRect(QRectF(-wide / 2, dark < 0 ? 0 : -54, wide, 54), tint);

    // The hottest part is where they meet: bright in the middle, and weaker at the sides.
    painter.scale(wide * 0.8, 3.5);
    QRadialGradient core(0, 0, 1);
    fade_out(core, QColor(255, 240, 218), QColor(255, 210, 160), 0.85 * strength);
    painter.fillRect(QRectF(-1, -1, 2, 2), core);
    painter.restore();
}

void paint_rings(QPainter& painter, const QPointF& center, double size, double at, const QColor& color, bool two) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(Qt::NoBrush);
    constexpr double SECOND = 0.3;  // when that one starts
    const double lasts = two ? 1 - SECOND : 1;
    for (const double start : { 0.0, SECOND }) {
        const double t = (at - start) / lasts;
        if (t <= 0 || t >= 1 || (start > 0 && !two)) continue;
        const double away = 1 - (1 - t) * (1 - t);  // fast at first
        const double radius = size * (0.42 + 0.72 * away);
        painter.setPen(QPen(faded(between(color, Qt::white, 0.35), 0.8 * (1 - t)), size * (0.07 - 0.05 * t)));
        painter.drawEllipse(center, radius, radius);
    }
    painter.restore();
}
