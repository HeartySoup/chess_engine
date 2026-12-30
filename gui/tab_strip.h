#pragma once

#include <QTabBar>
#include <QTabWidget>

// ---------------------------------------------------------------------------
// The panel's tabs as one strip from side to side, all equally wide. The style
// sheet can't say that, so the strip draws itself.
// ---------------------------------------------------------------------------
class TabStrip : public QTabBar {
public:
    TabStrip();
    void measure_again();  // when there is more or less room

protected:
    QSize tabSizeHint(int index) const override;
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    int pointed = -1;  // the tab under the mouse
};

// Qt's widget with tabs, with that strip in it.
class Tabs : public QTabWidget {
public:
    Tabs() { setTabBar(strip = new TabStrip); }

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    TabStrip* strip;
};
