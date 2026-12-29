#include "looks.h"

#include <QFile>
#include <QFont>
#include <QImage>
#include <QPainter>
#include <QTemporaryDir>
#include <QWidget>

#include <algorithm>

#ifdef Q_OS_WIN
#define NOMINMAX  // or windows.h makes macros out of min and max
#include <windows.h>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")
#endif

namespace {

// The first one is what the app starts with.
const Look LOOKS[] = {
    {
        .id = LookId::HORIZON,
        .name = "Horizon",
        .about = "Dark blue and warm orange, with round corners",
        .colors = {
            .dark = true,
            .window = QColor(0x13, 0x19, 0x28),
            .panel = QColor(0x1a, 0x21, 0x33),
            .sunken = QColor(0x22, 0x2a, 0x3f),
            .raised = QColor(0x2c, 0x35, 0x4d),
            .hover = QColor(0x38, 0x43, 0x5e),
            .border = QColor(0x2f, 0x38, 0x52),
            .text = QColor(0xec, 0xe8, 0xe1),
            .muted = QColor(0x97, 0xa0, 0xb6),
            .accent = QColor(0xe9, 0xae, 0x7c),
            .accentDark = QColor(0xcf, 0x8d, 0x57),
            .current = QColor(0x46, 0x3f, 0x49),
            .evalWhite = QColor(0xec, 0xdc, 0xc6),
            .evalBlack = QColor(0x29, 0x32, 0x4b),
            .buttonText = QColor(0xec, 0xe8, 0xe1),
            .onAccent = QColor(0x24, 0x1a, 0x13),
            .pageText = QColor(0xec, 0xe8, 0xe1),
            .pageMuted = QColor(0x97, 0xa0, 0xb6),
            .good = QColor(0x82, 0xc2, 0xa7),
            .bad = QColor(0xe0, 0x74, 0x68),
        },
        .board = { "Horizon", QColor(0xd8, 0xd7, 0xd8), QColor(0x7b, 0x89, 0xa5) },
        .lastMove = QColor(242, 196, 134, 165),
        .selected = QColor(242, 196, 134, 215),
        .bestArrow = QColor(222, 124, 72, 210),
        .otherArrow = QColor(222, 124, 72, 105),
        .boardCorners = 0.09,
        .goodTag = QColor(0x34, 0x80, 0x6a),
        .badTag = QColor(0xb9, 0x49, 0x3d),
        .corners = 14,
        .boardFont = "Segoe UI Variable Display",
        .pieces = { QColor(0xfd, 0xfb, 0xf7), QColor(0x4d, 0x59, 0x76), QColor(0x85, 0x91, 0xab),
                    QColor(0x25, 0x2d, 0x45), QColor(0x17, 0x1d, 0x2f), QColor(0xa9, 0xb4, 0xcf) },
    },
    {
        .id = LookId::CLASSIC,
        .name = "Classic",
        .about = "The app as it always was, with the board and window colors from this menu",
        .colors = {},
        .board = board_themes()[0],
        .lastMove = QColor(255, 255, 50, 120),
        .selected = QColor(255, 255, 50, 150),
        .bestArrow = QColor(30, 100, 200, 185),
        .otherArrow = QColor(30, 100, 200, 105),
        .boardCorners = 0.05,
        .goodTag = QColor(38, 120, 62),
        .badTag = QColor(176, 48, 40),
        .corners = 8,
        .boardFont = "",
        .pieces = {},
    },
};

const Look* inUse = &LOOKS[0];

// Something flat that lies on the page.
void soft_shadow(QPainter& painter, const QRectF& thing, double size, int alpha, double round) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    constexpr int STEPS = 10;
    for (int i = STEPS; i > 0; --i) {
        const double out = size * i / STEPS;
        painter.setBrush(QColor(0, 0, 0, alpha / STEPS));
        painter.drawRoundedRect(thing.adjusted(-out, -out * 0.6, out, out).translated(0, size * 0.25), out + round, out + round);
    }
    painter.restore();
}

}  // namespace

std::span<const Look> looks() { return LOOKS; }
const Look& look() { return *inUse; }

void use_look(LookId id, bool dark) {
    for (const Look& each : LOOKS)
        if (each.id == id) inUse = &each;
    use_colors(dark);
}

void color_title_bar([[maybe_unused]] QWidget* window) {
#ifdef Q_OS_WIN
    // Windows 11 can do this. Older ones say no, and nothing happens.
    constexpr DWORD CAPTION = 35, TEXT_COLOR = 36;
    const auto number = [](const QColor& c) { return COLORREF(RGB(c.red(), c.green(), c.blue())); };
    const bool own = !is_look(LookId::CLASSIC);
    const COLORREF back = own ? number(colors().window) : 0xFFFFFFFF;  // all ones: Windows' own choice
    const COLORREF text = own ? number(colors().pageText) : 0xFFFFFFFF;
    const HWND handle = HWND(window->winId());
    DwmSetWindowAttribute(handle, CAPTION, &back, sizeof(back));
    DwmSetWindowAttribute(handle, TEXT_COLOR, &text, sizeof(text));
#endif
}

void paint_shadows(QPainter& painter, const QRectF& board, const QRectF& panel) {
    // As round as the thing itself, or its corners would stick out.
    soft_shadow(painter, board, 10, 70, board.width() / 8 * look().boardCorners);
    soft_shadow(painter, panel, 10, 70, 18);
}

// ---------------------------------------------------------------------------
// The style sheets
// ---------------------------------------------------------------------------

namespace {

// Style sheets can't draw an arrow, only show a picture of one. So the little
// arrows of the number boxes and lists are drawn here, once per color, and kept
// in a folder that goes away with the app. Returns the file's name.
QString arrow_picture(bool up, const QColor& color) {
    static const QTemporaryDir folder;
    const QString name = QString("%1/%2_%3").arg(folder.path(), up ? "up" : "down", color.name().mid(1));
    for (const int scale : { 1, 2 }) {  // Qt takes the second one on screens with smaller pixels
        const QString file = name + (scale == 2 ? "@2x.png" : ".png");
        if (QFile::exists(file)) continue;
        QImage image(10 * scale, 6 * scale, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.scale(scale, scale);
        painter.setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const double tip = up ? 1.4 : 4.6, ends = up ? 4.6 : 1.4;
        painter.drawPolyline(QPolygonF{ QPointF(1.6, ends), QPointF(5, tip), QPointF(8.4, ends) });
        painter.end();
        image.save(file);
    }
    return name + ".png";
}

}  // namespace

QString look_rules(LookId id) {
    if (id == LookId::CLASSIC) return QString();
    QString rules = R"(
#page { background: transparent; }
QDialog#setup { background: @panel; }
* { font-family: "Segoe UI Variable Text", "Segoe UI", sans-serif; }
#panel { border: 1px solid @border; border-radius: 18px; }
#title { font-family: "Segoe UI Variable Display"; font-size: 13pt; }
QPushButton, QToolButton#nav { border-radius: 12px; }
QPushButton:checked { background: @current; color: @accent; }
QPushButton:checked:hover { background: @hover; }
QPushButton#primary { border: none; border-radius: 14px; padding: 11px; }
QPushButton#planFind { color: @onAccent; }
#engineBox, #card { border-radius: 14px; }
#planBest { border-radius: 14px; border: none; }
QLineEdit, QSpinBox, QComboBox, QPlainTextEdit { border-radius: 10px; }
QTabWidget::pane { border: none; }
QTabBar::tab { border: none; border-radius: 12px; padding: 6px 14px; margin: 3px 3px 5px 0; }
QTabBar::tab:hover { background: @sunken; }
QTabBar::tab:selected { background: @current; color: @accent; border: none; }
QLabel[chip="white"] { background: @evalWhite; color: @onAccent; border: none; border-radius: 8px; }
QLabel[chip="black"] { background: @hover; color: @text; border: none; border-radius: 8px; }
QLabel#accuracy { border-radius: 14px; }
QLabel#accuracy[side="white"] { background: @evalWhite; color: @onAccent; }
QLabel#accuracy[side="black"] { background: @raised; color: @text; }
QScrollBar::handle:vertical { background: @hover; }
QSpinBox::up-button { subcontrol-position: top right; width: 18px; margin: 3px 4px 0 0; }
QSpinBox::down-button { subcontrol-position: bottom right; width: 18px; margin: 0 4px 3px 0; }
QSpinBox::up-arrow { image: url(UP); width: 10px; height: 6px; border: none; }
QSpinBox::down-arrow { image: url(DOWN); width: 10px; height: 6px; border: none; }
QComboBox::drop-down { border: none; width: 26px; }
QComboBox::down-arrow { image: url(DOWN); width: 10px; height: 6px; }
)";
    const QColor& muted = std::ranges::find(LOOKS, id, &Look::id)->colors.muted;
    return rules.replace("UP", arrow_picture(true, muted)).replace("DOWN", arrow_picture(false, muted));
}
