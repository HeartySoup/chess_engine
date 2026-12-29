#pragma once

#include <QString>
#include <QWidget>

#include "glide.h"

struct AnalysisLine;

// How many points White can expect, from 0 (loses) to 1 (wins), by the score
// of this line.
double expected_points(const AnalysisLine& line);

// The bar next to the board that shows who is better: the more of it is
// white, the better for White. Half and half is an even game.
class EvalBar : public QWidget {
    Q_OBJECT

public:
    explicit EvalBar(QWidget* parent = nullptr);

    void show_score(const AnalysisLine& line);
    // The game is over: White got 1, 0.5 or 0 points.
    void show_result(double whitePoints);
    // Nothing to show: the engine is off.
    void clear();
    // White's side goes to the top, or back to the bottom, like the board.
    void flip();

    double white_share() const { return share; }
    QString text() const { return label; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void show_share(double whiteShare, const QString& text);

    double share = 0.5;      // how much of the bar should be white, from 0 to 1
    Glide shown{ 0.5, 11 };  // ... and how much is by now: it glides there
    QString label;           // the score, written at the better side's end
    bool active = false;
    bool flipped = false;
};
