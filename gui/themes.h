#pragma once

#include <QColor>

#include <span>

// The colors of the board's squares. The first is the one you start with.
struct BoardTheme {
    const char* name;
    QColor light, dark;
};

inline std::span<const BoardTheme> board_themes() {
    static const BoardTheme THEMES[] = {
        { "Green", QColor(235, 236, 208), QColor(115, 149, 82) },  // like chess.com's
        { "Ocean", QColor(234, 239, 244), QColor(75, 115, 153) },  // like chessigma's
        { "Wood", QColor(240, 217, 181), QColor(181, 136, 99) },
        { "Blue", QColor(222, 227, 230), QColor(125, 152, 176) },
        { "Purple", QColor(233, 226, 240), QColor(145, 121, 173) },
        { "Grey", QColor(220, 220, 220), QColor(145, 145, 145) },
    };
    return THEMES;
}
