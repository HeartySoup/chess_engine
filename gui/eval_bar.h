#pragma once

#include <QString>
#include <QWidget>

#include <functional>

struct AnalysisLine;

// How many points White can expect, from 0 (loses) to 1 (wins), by the score
// of this line.
double expected_points(const AnalysisLine& line);

// The bar next to the board that shows who is better: the more of it is
// white, the better for White. Half and half is an even game.
class EvalBar : public QWidget {
    Q_OBJECT

public:
    explicit EvalBar(QWidget* parent = nullptr) : QWidget(parent) {}

    void show_score(const AnalysisLine& line);
    // The game is over: White got 1, 0.5 or 0 points.
    void show_result(double whitePoints);
    // Nothing to show: the engine is off.
    void clear();
    // White's side goes to the top, or back to the bottom, like the board.
    void flip();

    double white_share() const { return share; }
    // Called when it shows something else: in one look this is empty, and the
    // page behind it shows the evaluation.
    std::function<void()> changed;
    QString text() const { return label; }
    bool is_flipped() const { return flipped; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void show_share(double whiteShare, const QString& text);

    double share = 0.5;  // how much of the bar is white, from 0 to 1
    QString label;       // the score, written at the better side's end
    bool active = false;
    bool flipped = false;
};
