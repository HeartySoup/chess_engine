#include "looks.h"

#include <QFile>
#include <QFont>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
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
        .about = "No evaluation bar: the better White stands, the higher the daylight",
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
        .barWidth = 48,
        .goodTag = QColor(0x34, 0x80, 0x6a),
        .badTag = QColor(0xb9, 0x49, 0x3d),
        .corners = 14,
        .boardFont = "Segoe UI Variable Display",
        .pieces = { QColor(0xfd, 0xfb, 0xf7), QColor(0x4d, 0x59, 0x76), QColor(0x85, 0x91, 0xab),
                    QColor(0x25, 0x2d, 0x45), QColor(0x17, 0x1d, 0x2f), QColor(0xa9, 0xb4, 0xcf) },
        .sky = { QColor(0x11, 0x17, 0x25), QColor(0x2f, 0x37, 0x53), QColor(0xa5, 0x7f, 0x70), QColor(0x7d, 0x77, 0x85), QColor(0xd9, 0xb7, 0x9c), 0.7 },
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
        .barWidth = 26,
        .goodTag = QColor(38, 120, 62),
        .badTag = QColor(176, 48, 40),
        .corners = 8,
        .boardFont = "",
        .pieces = {},
        .sky = {},
    },
};

const Look* inUse = &LOOKS[0];

QColor mix(const QColor& a, const QColor& b, double share) {
    const auto part = [&](int x, int y) { return int(std::lround(x + (y - x) * share)); };
    return QColor(part(a.red(), b.red()), part(a.green(), b.green()), part(a.blue(), b.blue()));
}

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

QFont board_font(double pixels, bool bold = true) {
    QFont font;
    if (*look().boardFont) font.setFamily(look().boardFont);
    font.setPixelSize(std::max(8, int(pixels)));
    font.setBold(bold);
    return font;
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

// ---------------------------------------------------------------------------
// The page
// ---------------------------------------------------------------------------

void paint_sky(QPainter& painter, const PagePlaces& places) {
    const QRectF& page = places.page;
    const Sky& sky = look().sky;
    const double y = places.line, reach = page.height() * sky.fade;
    painter.setRenderHint(QPainter::Antialiasing);
    // Night on Black's side, day on White's.
    const auto half = [&](const QRectF& part, bool isNight, double away) {
        QLinearGradient shade(0, y, 0, y + away);
        if (isNight) shade.setColorAt(0, sky.dusk), shade.setColorAt(0.5, mix(sky.dusk, sky.night, 0.75)), shade.setColorAt(1, sky.night);
        else shade.setColorAt(0, sky.glow), shade.setColorAt(0.35, mix(sky.glow, sky.day, 0.7)), shade.setColorAt(1, sky.day);
        painter.fillRect(part, shade);
    };
    half(QRectF(page.left(), page.top(), page.width(), y - page.top()), !places.flipped, -reach);
    half(QRectF(page.left(), y, page.width(), page.bottom() - y), places.flipped, reach);
    painter.fillRect(QRectF(page.left(), y - 1, page.width(), 2), sky.line);
}

void paint_shadows(QPainter& painter, const PagePlaces& places) {
    // As round as the thing itself, or its corners would stick out.
    soft_shadow(painter, places.board, 10, 70, places.board.width() / 8 * look().boardCorners);
    soft_shadow(painter, places.panel, 10, 70, 18);
}

void paint_score(QPainter& painter, const PagePlaces& places, const QString& score, double light) {
    if (score.isEmpty()) return;  // nothing is known yet
    constexpr double HIGH = 26;
    const Colors& c = colors();
    const QRectF box(places.score.left() + 1, places.line - HIGH / 2, places.score.width() - 4, HIGH);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(mix(c.hover, look().sky.line, light), 1.2));
    painter.setBrush(mix(c.panel, c.evalWhite, light));
    painter.drawRoundedRect(box, HIGH / 2, HIGH / 2);
    // Written as a shape: normal text can only stand on whole pixels, so it
    // would tremble in its box while that glides.
    const QFont font = board_font(13);
    const QFontMetricsF size(font);
    QPainterPath text;
    text.addText(box.center().x() - size.horizontalAdvance(score) / 2, box.center().y() + size.capHeight() / 2, font, score);
    painter.fillPath(text, mix(c.text, c.onAccent, light));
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
