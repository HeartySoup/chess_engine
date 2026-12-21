#pragma once

#include <QString>
#include <QWidget>

#include <array>

#include "board.h"

// ---------------------------------------------------------------------------
// One player, above or below the board, like on the chess websites: a square
// with the first letter of the name, the name and the rating, and the pieces
// this player has taken, with how far ahead in material that puts them.
//
// The square has a green edge while it's this player's turn.
// ---------------------------------------------------------------------------
class PlayerBar : public QWidget {
    Q_OBJECT

public:
    explicit PlayerBar(Color side, QWidget* parent = nullptr);

    Color side() const { return color; }
    void set_side(Color newSide);
    // The name, and the rating if it's known ("" if not).
    void set_player(const QString& newName, const QString& newRating);
    // Works out what was taken from the pieces still on the board.
    void set_position(const Board& board);

    QSize sizeHint() const override { return { 300, 36 }; }
    QSize minimumSizeHint() const override { return { 100, 36 }; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Color color;
    QString name, rating;
    bool toMove = false;
    // How many of the opponent's pieces of each type are gone: pawn, knight,
    // bishop, rook, queen.
    std::array<int, 5> taken{};
    int ahead = 0;  // pawns' worth of material more than the opponent, if more
};
