#pragma once

#include <QStringList>
#include <QWidget>

#include "habits.h"

class QComboBox;
class QLabel;
class QPushButton;
class QVBoxLayout;

// ---------------------------------------------------------------------------
// The Habits tab: what keeps going wrong in a player's games (habits.h). At
// the top who it's about, and a button to study the games in the list. Under
// them a card for each habit, with moves from the games to look at.
//
// It only shows. MainWindow has the games studied, and opens them.
// ---------------------------------------------------------------------------
class HabitPanel : public QWidget {
    Q_OBJECT

public:
    HabitPanel();

    // Who can be chosen, the likeliest first. Keeps the one that is chosen if
    // it's still there.
    void set_players(const QStringList& players);
    QString player() const;
    // The button: how many games there are to study, or that it's at work.
    void show_waiting(int games);
    void show_working(int done, int of, int minutesLeft);
    void show_status(const QString& text);
    void show_report(const HabitReport& report);

Q_SIGNALS:
    void player_changed();
    void study_wanted();  // the button: also to stop
    // An example was clicked: this game (of the report's), after so many moves.
    void example_clicked(int game, int ply);

private:
    void clear();
    void add_text(const QString& text, const char* name);
    void add_card(const HabitReport::Card& card);

    QComboBox* playerBox;
    QPushButton* studyButton;
    QLabel* status;
    QWidget* inside;    // what scrolls ...
    QVBoxLayout* rows;  // ... and its parts, one below the other
    QWidget* chosen = nullptr;  // the example that was clicked last
};
