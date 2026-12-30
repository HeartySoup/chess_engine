#include "tab_strip.h"

#include <QMouseEvent>
#include <QPainter>

#include <algorithm>

#include "style.h"

TabStrip::TabStrip() {
    setMouseTracking(true);
    setDrawBase(false);  // no line under the tabs: Qt only leaves it out in its own bar
}

// All are equally wide, and together as wide as the panel. The pixels that are
// left over go to the first ones, one each.
QSize TabStrip::tabSizeHint(int index) const {
    QSize size = QTabBar::tabSizeHint(index);
    const int room = parentWidget()->width(), tabs = std::max(1, count());
    size.setWidth(std::max(size.width(), room / tabs + (index < room % tabs)));
    return size;
}

void TabStrip::measure_again() {
    QEvent event(QEvent::FontChange);  // what makes Qt ask for the sizes again
    changeEvent(&event);
}

void TabStrip::mouseMoveEvent(QMouseEvent* event) {
    QTabBar::mouseMoveEvent(event);
    if (const int now = tabAt(event->position().toPoint()); now != pointed) pointed = now, update();
}

void TabStrip::leaveEvent(QEvent* event) {
    QTabBar::leaveEvent(event);
    pointed = -1;
    update();
}

void TabStrip::paintEvent(QPaintEvent*) {
    const Colors& c = colors();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    constexpr double UNDER = 6;  // the room under the strip, as in looks.cpp
    const auto place = [&](int i) { return QRectF(tabRect(i)).adjusted(0, 0, 0, -UNDER); };
    painter.setBrush(c.sunken);
    painter.drawRoundedRect(place(0).united(place(count() - 1)), 13, 13);

    QFont words = font();
    words.setPointSizeF(10.5);
    words.setWeight(QFont::DemiBold);
    painter.setFont(words);
    for (int i = 0; i < count(); ++i) {
        const bool chosen = i == currentIndex();
        if (chosen) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(c.current);
            painter.drawRoundedRect(place(i).adjusted(3, 3, -3, -3), 10, 10);
        }
        painter.setPen(chosen ? c.accent : i == pointed ? c.text : c.muted);
        painter.drawText(place(i), Qt::AlignCenter, tabText(i));
    }
}

void Tabs::resizeEvent(QResizeEvent* event) {
    strip->measure_again();
    QTabWidget::resizeEvent(event);
}
