#pragma once

#include <QColor>

#include <span>

// The colors of the board's squares.
struct BoardTheme {
    const char* name;
    QColor light, dark;
};

inline std::span<const BoardTheme> board_themes() {
    static const BoardTheme THEMES[] = {
        { "Wood", QColor(240, 217, 181), QColor(181, 136, 99) },
        { "Green", QColor(236, 238, 212), QColor(118, 150, 86) },
        { "Blue", QColor(222, 227, 230), QColor(125, 152, 176) },
        { "Purple", QColor(233, 226, 240), QColor(145, 121, 173) },
        { "Grey", QColor(220, 220, 220), QColor(145, 145, 145) },
    };
    return THEMES;
}
