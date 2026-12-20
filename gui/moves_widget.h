#pragma once

#include <QTextEdit>

#include <vector>

class Game;
class QTextBlockFormat;
class QTextCharFormat;

// ---------------------------------------------------------------------------
// The moves of a game as text: the main line in bold, variations indented
// under the move they replace. Clicking a move reports it with a signal.
//
// It's a text box that can't be typed in. While writing a game into it, it
// remembers where in the text each move stands. That works both ways: which
// move is at this place (for clicks), and where is this move (to mark it).
// ---------------------------------------------------------------------------
class MovesWidget : public QTextEdit {
    Q_OBJECT

public:
    explicit MovesWidget(QWidget* parent = nullptr);

    // Writes out this game, instead of any earlier one.
    void set_game(const Game& game);
    // Marks this move and scrolls to it. The root has nothing to mark.
    void set_current(int node);

    // Where this move is drawn, in this widget. Empty if it isn't in the text.
    QRect move_rect(int node) const;

    QSize sizeHint() const override { return { 280, 300 }; }
    QSize minimumSizeHint() const override { return { 160, 80 }; }

Q_SIGNALS:
    void move_clicked(int node);
    // The right mouse button, on a move (after move_clicked for it).
    void menu_wanted(const QPoint& globalPosition);

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    // The move at this point, or -1.
    int node_at(const QPoint& point) const;
    QTextCursor select_move(int node) const;

    struct Place {
        int node;
        int begin, end;  // counted in characters from the start of the text
    };
    std::vector<Place> places;  // in the order of the text
};
