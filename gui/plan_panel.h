#pragma once

#include <QWidget>

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "board.h"
#include "recap.h"

class QHBoxLayout;
class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

// ---------------------------------------------------------------------------
// The Plan tab: whose plan it is (always the side to move), a button that has
// it made, and under them the position as a recap (recap.h), in the order in
// which to think: what's on the board, what they want, and then the best move.
// Pointing at one shows on the board what it's about, and a
// click keeps it there. A click on a move in the text plays up to it.
//
// The plan stays while the moves after its position are tried out: then there's
// a button that goes back there, and the text shows which of its moves the board
// has got to.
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
    void set_labels_on(bool on);      // the button for the signs on the board
    // Which moves have been played since the position the plan is for. `back`:
    // what the button to go back there says; empty: the board shows that position.
    void set_place(const std::vector<Move>& played, const QString& back);

Q_SIGNALS:
    void plan_wanted();
    // Mark this on the board (nothing: take the marks away).
    void marks_wanted(Bitboard squares, const std::vector<Move>& moves);
    void labels_wanted(bool on);
    void back_wanted();  // to the position of the plan
    // A move was clicked: play the first `count` of these, from the plan's position.
    void line_clicked(const std::vector<Move>& moves, int count);

protected:
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void clear();
    void add_text(const QString& text, const char* name);
    void add_part(const Recap::Part& part);
    void add_columns(const Recap& recap);  // who has what: "You have" next to "White has"
    void fill(const Recap& recap);
    void fit();          // fills it in again, with as much as there is room for
    bool fits() const;
    int needs() const;                      // the height of what is there
    int about(const Recap& recap);          // ... and about that of this one, without building it   // without scrolling
    void mark_chosen();  // on the board: the chosen part, or nothing

    QLabel *sideDot, *sideLabel;  // "Plan for White", with a dot in the color of the side
    QPushButton *labelsButton, *backButton;
    QScrollArea* scroll;
    QWidget* inside;    // what scrolls ...
    QVBoxLayout* rows;  // ... and its parts, one below the other
    QVBoxLayout* into = nullptr;  // where the next part goes: there, or into the card of the best move
    QHBoxLayout* beside = nullptr;  // a line with one short row so far: there's room for another
    std::map<std::string, std::pair<int, bool>> sizes;  // of the rows measured so far: height, and is it narrow?
    int sizesWidth = 0;
    Recap shown;        // all of it, also what there's no room for
    QString note;       // above it
    bool filled = false, waiting = false;
    std::vector<QWidget*> parts;       // the ones that can be clicked ...
    std::vector<Recap::Part> content;  // ... and what each of them says
    std::vector<Move> place;           // what has been played since the plan's position
    std::vector<QWidget*> told;        // every row that names moves
    QLabel* planningLabel = nullptr;
    int chosen = -1;                   // the one that is kept on the board
};
