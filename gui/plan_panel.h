#pragma once

#include <QLabel>
#include <QWidget>

#include <functional>
#include <vector>

#include "commentary.h"
#include "plan.h"

class LineLabel;
class QPushButton;
class QVBoxLayout;

// ---------------------------------------------------------------------------
// The Plan tab: two buttons, "Plan for White" and "Plan for Black", and under
// them the plan (plan.h) as a list. A click on one of its parts shows on the
// board what it's about. An idea is a card: Because (the reasons, reasons.h),
// So (the idea), How (the moves), Worth (what happens without it). The first
// card is the main purpose: what the best move is for.
//
// It only shows. MainWindow has the plan made, and draws on the board.
// ---------------------------------------------------------------------------
class PlanPanel : public QWidget {
    Q_OBJECT

public:
    PlanPanel();

    void show_hint();                  // there's no plan yet
    void show_progress(double done);   // 0 to 1: one is being made
    void show_message(const QString& text);
    // `why`: the explanation, or nothing while it's being worked out.
    void show_plan(const GamePlan& plan, const Commentary* why);
    void show_explaining(double done);  // 0 to 1: how far that is
    // The plan that is shown knows more about what its ideas are worth.
    void show_worths(const GamePlan& plan);

Q_SIGNALS:
    void plan_wanted(Color side);
    // Mark this on the board (nothing: take the marks away).
    void marks_wanted(Bitboard squares, const std::vector<Move>& moves);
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
    void add_card(const GamePlan& plan, int index);
    // Shows `squares` and `moves` on the board while this part is chosen.
    void make_clickable(QWidget* part, std::function<void()>& clicked, Bitboard squares, const std::vector<Move>& moves);

    QPushButton* sideButtons[2];
    QWidget* inside;  // what scrolls ...
    QVBoxLayout* rows;  // ... and its parts, one below the other
    std::vector<QWidget*> parts;  // the ones that can be clicked
    QLabel* explaining = nullptr;
    int chosen = -1;              // ... and the one shown on the board
    std::vector<std::pair<int, QLabel*>> worths;  // of which idea, and where it's shown
};
