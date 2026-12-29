#include "eval_bar.h"

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "engine.h"
#include "looks.h"
#include "review.h"
#include "style.h"
#include "touches.h"

double expected_points(const AnalysisLine& line) {
    if (line.mate) return line.score > 0 ? 1 : 0;
    return points_for_score(line.score);
}

EvalBar::EvalBar(QWidget* parent) : QWidget(parent) {
    shown.moved = [this] { update(); };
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
    if (isVisible()) shown.go_to(share);
    else shown.jump_to(share);
    update();
}

void EvalBar::clear() {
    show_share(0.5, QString());
    active = false;
}

void EvalBar::flip() {
    flipped = !flipped;
    update();
}

void EvalBar::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    // Everything is drawn inside a rectangle with round corners.
    QPainterPath outline;
    const double round = is_look(LookId::CLASSIC) ? 4 : 12;
    outline.addRoundedRect(QRectF(rect()), round, round);
    painter.setClipPath(outline);

    const Colors& c = colors();
    if (!active) {
        painter.fillRect(rect(), c.raised);
        return;
    }

    // White's part is at the bottom, or at the top if the board is turned around.
    const double whiteHeight = height() * shown.value();
    painter.fillRect(rect(), c.evalBlack);
    painter.fillRect(QRectF(0, flipped ? 0 : height() - whiteHeight, width(), whiteHeight), c.evalWhite);
    if (!is_look(LookId::CLASSIC)) paint_ember(painter, rect(), flipped ? whiteHeight : height() - whiteHeight, !flipped);

    const bool whiteBetter = shown.value() >= 0.5;
    QFont font = painter.font();
    font.setPixelSize(std::max(9, std::min(12, width() * 2 / 5)));
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(whiteBetter ? c.evalBlack : c.evalWhite);
    const bool atBottom = whiteBetter != flipped;
    painter.drawText(rect().adjusted(0, 6, 0, -6), Qt::AlignHCenter | (atBottom ? Qt::AlignBottom : Qt::AlignTop), label);
}
