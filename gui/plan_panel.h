#pragma once

#include <QWidget>

#include <functional>
#include <vector>

#include "board.h"
#include "recap.h"

class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

// ---------------------------------------------------------------------------
// The Plan tab: whose plan it is (always the side to move), a button that has
// it made, and under them the position as a recap (recap.h), in the order in
// which to think: what's on the board, what they want, and then the best move.
// Pointing at one shows on the board what it's about, and a
// click keeps it there. The last line can be clicked through move by move.
//
// The text is as big as there is room for. If the window is too low even for
// small text, what matters least is left out.
//
// It only shows. MainWindow has the recap made, and draws on the board.
// ---------------------------------------------------------------------------
class PlanPanel : public QWidget {
    Q_OBJECT

public:
    PlanPanel();

    void set_side(Color side);         // who is to move, so whose plan it is
    void show_hint();                  // there's nothing yet
    void show_progress(double done);   // 0 to 1: it's being made
    void show_message(const QString& text);
    // `planning`: the longer plan will still come (see show_planning).
    // `note`: a line above it all.
    void show_recap(const Recap& recap, bool planning = false, const QString& note = {});
    void show_planning(double done);   // 0 to 1: how far that is
    void set_labels_on(bool on);
    // The letters have another size now: does it still fit?
    void refit() { if (filled) fit(); }       // the button for the signs on the board

Q_SIGNALS:
    void plan_wanted();
    // Mark this on the board (nothing: take the marks away).
    void marks_wanted(Bitboard squares, const std::vector<Move>& moves);
    void labels_wanted(bool on);
    // A move in the line was clicked: play the first `count` of these.
    void line_clicked(const std::vector<Move>& moves, int count);

protected:
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void clear();
    void add_text(const QString& text, const char* name);
    void add_part(const Recap::Part& part);
    void fill(const Recap& recap);
    void fit();          // fills it in again, with as much as there is room for
    bool fits() const;   // without scrolling
    void mark_chosen();  // on the board: the chosen part, or nothing

    QLabel *sideDot, *sideLabel;  // "Plan for White", with a dot in the color of the side
    QPushButton* labelsButton;
    QScrollArea* scroll;
    QWidget* inside;    // what scrolls ...
    QVBoxLayout* rows;  // ... and its parts, one below the other
    QVBoxLayout* into = nullptr;  // where the next part goes: there, or into the card of the best move
    Recap shown;        // all of it, also what there's no room for
    QString note;       // above it
    bool filled = false, waiting = false;
    std::vector<QWidget*> parts;       // the ones that can be clicked ...
    std::vector<Recap::Part> content;  // ... and what each of them says
    QLabel* planningLabel = nullptr;
    int chosen = -1;                   // the one that is kept on the board
};
