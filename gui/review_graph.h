#pragma once

#include <QColor>
#include <QPixmap>
#include <QString>
#include <QWidget>

#include <optional>
#include <vector>

#include "review.h"

// ---------------------------------------------------------------------------
// A graph of the whole game: how many points White could expect after each
// move. It's the evaluation bar, once for every move, side by side: the more
// is white, the better for White. The review's icons mark the bad moves.
//
// Point at it to read about a move, click to go there.
// ---------------------------------------------------------------------------
class ReviewGraph : public QWidget {
    Q_OBJECT

public:
    struct Point {
        std::optional<double> points;  // from 0 to 1, or nothing if it isn't known yet
        Grade grade = Grade::NONE;
        QString tip;                   // what to say about it
    };

    explicit ReviewGraph(QWidget* parent = nullptr);

    void set_points(std::vector<Point> newPoints);
    // The move on the board, or -1 if it isn't in the graph.
    void set_current(int index);

    QSize sizeHint() const override { return { 280, 110 }; }
    // Where a point is drawn. The test clicks there.
    QPointF place(int index) const;

Q_SIGNALS:
    void point_clicked(int index);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    int index_at(double x) const;  // the nearest point
    // Where the mark of this move goes, if it is this big.
    QPointF mark_at(int index, double radius) const;
    // Draws the curve into `drawn` and the marks into `marks`.
    void draw_pictures();

    std::vector<Point> points;
    int current = -1;
    int hovered = -1;  // the one under the mouse
    QPixmap drawn, marks;  // the curve, and the marks on it, as last drawn
    QRgb drawnColors = 0;  // ... in these colors (two of them added up, enough to notice a change)
};
