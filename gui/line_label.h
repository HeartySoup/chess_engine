#pragma once

#include <QFontMetrics>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>
#include <functional>
#include <vector>

#include "looks.h"
#include "style.h"

// One of the engine's lines: "12... Nf6 13. Bxf6 gxf6 ...". Each move in it
// can be clicked: that plays the line up to there. The words are laid out by
// hand, so that it knows where each move is.
class LineLabel : public QLabel {
public:
    // Called with how many moves of the line to play: 1 for the first.
    std::function<void(int)> clicked;

    // A line too long for `maxRows` rows ends in "...".
    explicit LineLabel(int maxRows = 1) : rowLimit(maxRows) {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        setMouseTracking(true);        // to know the move under the mouse
        setWordWrap(maxRows > 1);      // layouts then ask how high it is at their width
    }
    int heightForWidth(int width) const override {
        if (rowLimit == 1) return QLabel::heightForWidth(width);
        ensurePolished();  // the style sheet's font, also before it's first shown
        const std::vector<Word> words = arrange(width);
        return words.empty() ? 0 : (words.back().row + 1) * row_height();
    }
    QSize sizeHint() const override {
        return rowLimit == 1 ? QLabel::sizeHint() : QSize(200, heightForWidth(std::max(width(), 200)));
    }
    QSize minimumSizeHint() const override {
        if (rowLimit == 1) return QLabel::minimumSizeHint();
        ensurePolished();
        return { 0, row_height() };
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QFontMetrics metrics = fontMetrics();
        const std::vector<Word> words = arrange(width());
        places.clear();
        if (words.empty()) return;
        const double top = (height() - (words.back().row + 1) * row_height()) / 2.0;
        int moves = 0;
        // In some looks this can be on a light and on a dark box: the other
        // colors are made from the text's own.
        const QColor ink = palette().color(QPalette::WindowText);
        QColor number = colors().muted, under = colors().hover;
        if (!is_look(LookId::CLASSIC)) number = under = ink, number.setAlpha(165), under.setAlpha(45);
        for (const Word& word : words) {
            const double y = top + word.row * row_height();
            const QRectF box(word.x - 3, y + 1, metrics.horizontalAdvance(word.text) + 6, row_height() - 2);
            if (word.isMove) {
                if (moves == hovered) {  // the move under the mouse gets a background
                    painter.setPen(Qt::NoPen);
                    painter.setBrush(under);
                    painter.drawRoundedRect(box, 4, 4);
                }
                places.push_back(box);
                ++moves;
            }
            painter.setPen(word.isNumber ? number : ink);
            painter.drawText(QPointF(word.x, y + (row_height() + metrics.ascent() - metrics.descent()) / 2.0), word.text);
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
    struct Word {
        QString text;
        int x, row;
        bool isMove, isNumber;  // neither: the "..." at the end
    };
    int row_height() const { return fontMetrics().height() + 4; }
    // Where each word goes when there is this much width.
    std::vector<Word> arrange(int width) const {
        const QFontMetrics metrics = fontMetrics();
        const QString more = QString(u"\u2026");  // "..." as one sign
        const int space = metrics.horizontalAdvance(' ');
        const QStringList words = text().split(' ', Qt::SkipEmptyParts);
        std::vector<Word> placed;
        int x = 0, row = 0;
        for (int w = 0; w < words.size(); ++w) {
            const int wide = metrics.horizontalAdvance(words[w]);
            const bool last = w == words.size() - 1;
            const bool isNumber = words[w].endsWith('.');  // "12." and "12..."
            // A number stays with its move: they go to the next row together.
            const int together = isNumber && !last ? wide + space + metrics.horizontalAdvance(words[w + 1]) : wide;
            if (x > 0 && x + together > width && row + 1 < rowLimit) {
                x = 0;
                ++row;
            }
            // In the last row, not enough room for this word and the "..." after it: stop here.
            if (row + 1 == rowLimit && x + wide > width - (last ? 0 : metrics.horizontalAdvance(more) + space)) {
                placed.push_back({ more, x, row, false, false });
                break;
            }
            placed.push_back({ words[w], x, row, !isNumber, isNumber });
            x += wide + space;
        }
        return placed;
    }

    int rowLimit;
    std::vector<QRectF> places;  // where each move is, from the last time it was drawn
    int hovered = -1;            // the move under the mouse, counted from 0
};
