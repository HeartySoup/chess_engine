#pragma once

#include <QLabel>
#include <QWidget>

#include <functional>
#include <vector>

#include "balance_story.h"
#include "board_study.h"
#include "commentary.h"
#include "plan.h"

class LineLabel;
class QGridLayout;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

// ---------------------------------------------------------------------------
// The Plan tab: whose plan it is (always the side to move), a button that has
// it made, and under them the plan as a short story (plan_story.h): what kind it is, one title,
// what on the board leads to it, a few sections, and the line. A click on a
// part shows on the board what it's about, and so does pointing at one of the
// labels ("Pinned: knight on f6").
//
// It only shows. MainWindow has the plan made, and draws on the board.
// ---------------------------------------------------------------------------
struct PlanStory;
class PlanPanel : public QWidget {
    Q_OBJECT

public:
    PlanPanel();

    void set_side(Color side);         // who is to move, so whose plan it is
    void show_hint();                  // there's no plan yet
    void show_progress(double done);   // 0 to 1: one is being made
    void show_message(const QString& text);
    // `why`: the explanation, or nothing while it's being worked out.
    // `study`: what's on the board, the same.
    void show_plan(const GamePlan& plan, const Commentary* why, const BoardStudy* study = nullptr, const BalanceStory* balance = nullptr);
    // The labels that the plan starts from: these get a sign on the board.
    const std::vector<BoardLabel>& labels() const { return shownLabels; }
    void set_labels_on(bool on);       // the button for them
    void show_explaining(double done);  // 0 to 1: how far that is

Q_SIGNALS:
    void plan_wanted();
    // Mark this on the board (nothing: take the marks away).
    void marks_wanted(Bitboard squares, const std::vector<Move>& moves);
    void labels_wanted(bool on);
    // A move in the line was clicked: play the first `count` of these.
    void line_clicked(const std::vector<Move>& moves, int count);

private:
    void clear();
    void settle();  // gives what was added its place (settle_parts)
    void add_heading(const QString& text);
    void add_text(const QString& text, const char* name);
    // A part of the plan that can be clicked.
    void add_part(const QString& text, Bitboard squares, const std::vector<Move>& moves);
    void add_row(const QString& tag, const QString& text, Bitboard squares, const std::vector<Move>& moves, int tagWidth);
    void fill(const GamePlan& plan, const PlanStory& story);
    bool fits() const;  // without scrolling
    void add_labels(const GamePlan& plan, const PlanStory& story);
    void mark_chosen();  // on the board: the chosen part, or nothing
    // Shows `squares` and `moves` on the board while this part is chosen.
    void make_clickable(QWidget* part, std::function<void()>& clicked, Bitboard squares, const std::vector<Move>& moves);

    QLabel* sideLabel;  // "Plan for White", in the color of the side
    QPushButton* labelsButton;
    QScrollArea* scroll;
    QWidget* inside;  // what scrolls ...
    QVBoxLayout* rows;  // ... and its parts, one below the other
    std::vector<QWidget*> parts;  // the ones that can be clicked
    struct Marks { Bitboard squares; std::vector<Move> moves; };
    std::vector<Marks> partMarks;  // what each of them shows
    std::vector<BoardLabel> shownLabels;
    QLabel* explaining = nullptr;
    int chosen = -1;              // ... and the one shown on the board
};
