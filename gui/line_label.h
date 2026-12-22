#pragma once

#include <QFontMetrics>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>

#include <functional>
#include <vector>

#include "style.h"

// One of the engine's lines: "12... Nf6 13. Bxf6 gxf6 ...". Each move in it
// can be clicked: that plays the line up to there. The words are laid out by
// hand, so that it knows where each move is.
class LineLabel : public QLabel {
public:
    // Called with how many moves of the line to play: 1 for the first.
    std::function<void(int)> clicked;

    LineLabel() {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setMouseTracking(true);  // to know the move under the mouse
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QFontMetrics metrics = fontMetrics();
        const QString more = QString(u"\u2026");  // "..." as one sign
        const int space = metrics.horizontalAdvance(' ');
        places.clear();
        double x = 0;
        int moves = 0;
        const QStringList words = text().split(' ', Qt::SkipEmptyParts);
        for (int w = 0; w < words.size(); ++w) {
            const int wide = metrics.horizontalAdvance(words[w]);
            // Not enough room for this word and the "..." after it: stop here.
            const bool last = w == words.size() - 1;
            if (x + wide > width() - (last ? 0 : metrics.horizontalAdvance(more) + space)) {
                painter.setPen(palette().color(QPalette::WindowText));
                painter.drawText(QPointF(x, (height() + metrics.ascent() - metrics.descent()) / 2.0), more);
                break;
            }
            const bool isMove = !words[w].endsWith('.');  // "12." and "12..." are numbers
            const QRectF box(x - 3, (height() - metrics.height()) / 2.0 - 1, wide + 6, metrics.height() + 2);
            if (isMove) {
                if (moves == hovered) {  // the move under the mouse gets a background
                    painter.setPen(Qt::NoPen);
                    painter.setBrush(colors().hover);
                    painter.drawRoundedRect(box, 4, 4);
                }
                places.push_back(box);
                ++moves;
            }
            painter.setPen(isMove ? palette().color(QPalette::WindowText) : colors().muted);
            painter.drawText(QPointF(x, (height() + metrics.ascent() - metrics.descent()) / 2.0), words[w]);
            x += wide + space;
        }
    }
    // Which move is at this point, counted from 0; -1 for none.
    int move_at(QPointF point) const {
        for (int i = 0; i < int(places.size()); ++i)
            if (places[i].contains(point)) return i;
        return -1;
    }
    void mouseMoveEvent(QMouseEvent* event) override {
        const int found = move_at(event->position());
        setCursor(found >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        if (found != hovered) {
            hovered = found;
            update();
        }
    }
    void leaveEvent(QEvent*) override {
        hovered = -1;
        update();
    }
    void mousePressEvent(QMouseEvent* event) override {
        const int found = move_at(event->position());
        if (event->button() == Qt::LeftButton && found >= 0 && clicked) clicked(found + 1);
    }

private:
    std::vector<QRectF> places;  // where each move is, from the last time it was drawn
    int hovered = -1;            // the move under the mouse, counted from 0
};
