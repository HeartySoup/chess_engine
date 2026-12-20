#include "eval_bar.h"

#include <QPainter>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "engine.h"

namespace {

const QColor WHITE_SIDE(245, 245, 245);
const QColor BLACK_SIDE(55, 55, 55);
const QColor INACTIVE(150, 150, 150);
const QColor MIDDLE(200, 60, 40);

}  // namespace

// This is the tuner's formula, with the K it found in our own games
// (tools/tune.cpp). It says more than the score itself: the step from 0 to +2
// decides most games, the step from +8 to +10 changes nothing.
double expected_points(const AnalysisLine& line) {
    if (line.mate) return line.score > 0 ? 1 : 0;
    constexpr double K = 0.794;
    return 1.0 / (1.0 + std::pow(10.0, -K * line.score / 400.0));
}

void EvalBar::show_score(const AnalysisLine& line) {
    const double points = expected_points(line);
    const int size = std::abs(line.score);
    // Which side is better shows in where the text is, so it needs no sign.
    if (line.mate) show_share(points, QString("#%1").arg(size));
    // Never quite full without a mate: there's still something to play for.
    else show_share(std::clamp(points, 0.03, 0.97), QString::number(size / 100.0, 'f', 1));
}

void EvalBar::show_result(double whitePoints) {
    show_share(whitePoints, whitePoints == 1 ? "1-0" : whitePoints == 0 ? "0-1" : QString(u"\u00BD"));
}

void EvalBar::show_share(double whiteShare, const QString& text) {
    share = whiteShare;
    label = text;
    active = true;
    update();
}

void EvalBar::clear() {
    share = 0.5;
    label.clear();
    active = false;
    update();
}

void EvalBar::flip() {
    flipped = !flipped;
    update();
}

void EvalBar::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    if (!active) {
        painter.fillRect(rect(), INACTIVE);
        return;
    }

    // White's part is at the bottom, or at the top if the board is turned around.
    const int whiteHeight = int(std::lround(height() * share));
    painter.fillRect(rect(), BLACK_SIDE);
    painter.fillRect(0, flipped ? 0 : height() - whiteHeight, width(), whiteHeight, WHITE_SIDE);
    painter.fillRect(0, height() / 2 - 1, width(), 2, MIDDLE);

    const bool whiteBetter = share >= 0.5;
    QFont font = painter.font();
    font.setPixelSize(std::max(9, width() * 2 / 5));
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(whiteBetter ? BLACK_SIDE : WHITE_SIDE);
    const bool atBottom = whiteBetter != flipped;
    painter.drawText(rect().adjusted(0, 4, 0, -4), Qt::AlignHCenter | (atBottom ? Qt::AlignBottom : Qt::AlignTop), label);
}
