#pragma once

#include <QString>
#include <QWidget>

struct Analysis;

// The bar next to the board that shows who is better: the more of it is
// white, the better for White. Half and half is an even game.
class EvalBar : public QWidget {
    Q_OBJECT

public:
    explicit EvalBar(QWidget* parent = nullptr) : QWidget(parent) {}

    void show_analysis(const Analysis& analysis);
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

    double share = 0.5;  // how much of the bar is white, from 0 to 1
    QString label;       // the score, written at the better side's end
    bool active = false;
    bool flipped = false;
};
