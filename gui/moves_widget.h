#pragma once

#include <QTextEdit>
#include <QTextOption>

#include <unordered_map>
#include <vector>

#include "game.h"
#include "review.h"

// ---------------------------------------------------------------------------
// The moves of a game, like the chess websites show them: a table with a row
// for each move number, White's move and Black's side by side. A variation
// gets a row of its own, under the move it replaces. Clicking a move reports
// it with a signal.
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
    void set_game(const Game& newGame);
    // The review's icons, by node. Writes the game out again if they changed.
    void set_grades(const std::unordered_map<int, Grade>& newGrades);
    // Marks this move and scrolls to it. The root has nothing to mark.
    void set_current(int node);

    // The moves as plain text, in one paragraph with the variations in
    // paragraphs of their own: "1. e4 e5 2. Nf3\n2. f4 exf4\n2... Nc6".
    const QString& text() const { return plain; }

    // Where this move is drawn, in this widget. Empty if it isn't in the text.
    QRect move_rect(int node) const;

    QSize sizeHint() const override { return { 300, 300 }; }
    QSize minimumSizeHint() const override { return { 160, 80 }; }

Q_SIGNALS:
    void move_clicked(int node);
    // The right mouse button, on a move (after move_clicked for it).
    void menu_wanted(const QPoint& globalPosition);

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    // Writes `game` into the box.
    void write();
    // Where the columns begin for the box's width: two tab stops.
    QList<QTextOption::Tab> column_tabs() const;
    // The move at this point, or -1.
    int node_at(const QPoint& point) const;
    QTextCursor select_move(int node) const;

    struct Place {
        int node;
        int begin, end;  // counted in characters from the start of the text
    };
    std::vector<Place> places;  // in the order of the text
    std::vector<int> shadedRows;  // the paragraphs (rows) with a shaded background, in order
    QList<QTextOption::Tab> columns;  // the tab stops in the rows of moves
    Game game;
    std::unordered_map<int, Grade> grades;
    int current = Game::ROOT;
    QString plain;
};
