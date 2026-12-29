#include "style.h"

#include <QApplication>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPolygonF>
#include <QStyle>
#include <QStyleFactory>
#include <QWidget>

#include <cmath>
#include <numbers>

#include "looks.h"

namespace {

// Warm greys like chess.com's, and its green.
const Colors DARK = {
    .dark = true,
    .window = QColor(0x30, 0x2e, 0x2b),
    .panel = QColor(0x26, 0x25, 0x22),
    .sunken = QColor(0x2b, 0x29, 0x27),
    .raised = QColor(0x3c, 0x3a, 0x37),
    .hover = QColor(0x4a, 0x47, 0x44),
    .border = QColor(0x3f, 0x3c, 0x39),
    .text = QColor(0xf0, 0xef, 0xed),
    .muted = QColor(0x9e, 0x9b, 0x98),
    .accent = QColor(0x81, 0xb6, 0x4c),
    .accentDark = QColor(0x5d, 0x8c, 0x32),
    .current = QColor(0x48, 0x46, 0x44),
    .evalWhite = QColor(0xf5, 0xf5, 0xf5),
    .evalBlack = QColor(0x40, 0x3d, 0x39),
    .buttonText = QColor(0xf0, 0xef, 0xed),
    .onAccent = QColor(0xff, 0xff, 0xff),
    .pageText = QColor(0xf0, 0xef, 0xed),
    .pageMuted = QColor(0x9e, 0x9b, 0x98),
    .good = QColor(0x81, 0xb6, 0x4c),
    .bad = QColor(0xb0, 0x30, 0x28),
};

const Colors LIGHT = {
    .dark = false,
    .window = QColor(0xe9, 0xe7, 0xe4),
    .panel = QColor(0xff, 0xff, 0xff),
    .sunken = QColor(0xf4, 0xf3, 0xf1),
    .raised = QColor(0xe3, 0xe1, 0xde),
    .hover = QColor(0xd6, 0xd3, 0xcf),
    .border = QColor(0xd9, 0xd6, 0xd2),
    .text = QColor(0x26, 0x24, 0x21),
    .muted = QColor(0x76, 0x72, 0x6e),
    .accent = QColor(0x81, 0xb6, 0x4c),
    .accentDark = QColor(0x5d, 0x8c, 0x32),
    .current = QColor(0xdd, 0xe6, 0xd3),
    .evalWhite = QColor(0xff, 0xff, 0xff),
    .evalBlack = QColor(0x40, 0x3d, 0x39),
    .buttonText = QColor(0x26, 0x24, 0x21),
    .onAccent = QColor(0xff, 0xff, 0xff),
    .pageText = QColor(0x26, 0x24, 0x21),
    .pageMuted = QColor(0x76, 0x72, 0x6e),
    .good = QColor(0x81, 0xb6, 0x4c),
    .bad = QColor(0xb0, 0x30, 0x28),
};

const Colors* inUse = &DARK;

// The rules for all widgets. @text, @panel, ... are filled in with the colors.
// A name after # is a widget's objectName: those rules are for that one only.
QString style_sheet(const Colors& c) {
    const QString rules = R"(
* { color: @text; }
QMainWindow, #page { background: @window; }
#panel { background: @panel; border-radius: 8px; }
#title { font-size: 11pt; font-weight: 700; }
#muted, #depth, #opening { color: @muted; }
#hint { color: @muted; padding: 16px 4px; }
#heading { font-weight: 700; }
QPlainTextEdit { background: @sunken; border: 1px solid @border; border-radius: 6px; padding: 4px; selection-background-color: @accent; }
QPlainTextEdit:focus { border-color: @accent; }

QPushButton {
    background: @raised; border: none; border-radius: 6px; padding: 7px 14px; font-weight: 600;
}
QPushButton:hover { background: @hover; }
QPushButton:pressed { background: @sunken; }
QPushButton:disabled { color: @muted; background: @sunken; }
QPushButton:checked { background: @accent; color: @onAccent; }
QPushButton:checked:hover { background: @accentDark; }
QPushButton#primary {
    background: @accent; color: @onAccent; font-size: 11pt; font-weight: 700; padding: 10px;
    border-bottom: 3px solid @accentDark;
}
QPushButton#primary:hover { background: @accentLight; }
QPushButton#primary:disabled { background: @raised; color: @muted; border-bottom-color: @sunken; }
QPushButton#icon { padding: 7px 10px; }

QToolButton#nav { background: @raised; border: none; border-radius: 6px; padding: 6px; }
QToolButton#nav:hover { background: @hover; }
QToolButton#nav:pressed { background: @sunken; }
QToolButton#nav:disabled { background: @sunken; }

QLineEdit, QSpinBox {
    background: @sunken; border: 1px solid @border; border-radius: 5px; padding: 4px 6px;
    selection-background-color: @accent; selection-color: white;
}
QLineEdit:focus, QSpinBox:focus { border-color: @accent; }
QSpinBox { padding-right: 18px; }
QSpinBox::up-button, QSpinBox::down-button { width: 16px; border: none; background: transparent; }
QSpinBox::up-arrow { width: 0; height: 0; border-left: 4px solid transparent; border-right: 4px solid transparent; border-bottom: 5px solid @muted; }
QSpinBox::down-arrow { width: 0; height: 0; border-left: 4px solid transparent; border-right: 4px solid transparent; border-top: 5px solid @muted; }

QTextEdit, QListWidget, QScrollArea { background: transparent; border: none; }
QScrollArea > QWidget > QWidget { background: transparent; }
QListWidget::item { padding: 6px 4px; border-radius: 4px; }
QListWidget::item:hover { background: @sunken; }
QListWidget::item:selected { background: @current; color: @text; }

QTabWidget::pane { border: none; border-top: 1px solid @border; }
QTabBar::tab {
    background: transparent; color: @muted; padding: 9px 13px; font-weight: 700; font-size: 10.5pt;
    border: none; border-bottom: 3px solid transparent;
}
QTabBar::tab:hover { color: @text; }
QTabBar::tab:selected { color: @text; border-bottom: 3px solid @accent; }

QLabel[chip="white"] { background: #ffffff; color: #312e2b; border: 1px solid @border; border-radius: 4px; padding: 2px 6px; font-weight: 700; font-size: 10.5pt; }
QLabel[chip="black"] { background: #403d39; color: #f5f5f5; border: 1px solid #403d39; border-radius: 4px; padding: 2px 6px; font-weight: 700; font-size: 10.5pt; }
QLabel#line { font-size: 10.5pt; }
#card, #engineBox { background: @sunken; border-radius: 8px; }
#verdict { color: @muted; }
#planDot { border-radius: 8px; border: 1px solid #8b8782; }
#planDot[side="white"] { background: #ffffff; }
#planDot[side="black"] { background: #0c0b0a; }
#planSide, #planFind, #labels { font-size: 10pt; }
#planSide { font-weight: 700; }
QPushButton#labels { background: transparent; border: 1px solid @border; color: @muted; padding: 6px 13px; }
QPushButton#labels:hover { background: @hover; }
QPushButton#labels:checked { border-color: @accent; color: @text; }
QPushButton#planFind { background: @accent; color: @onAccent; }
QPushButton#planFind:hover { background: @accentDark; }
#planPart { background: @sunken; border: 1px solid @sunken; border-radius: 6px; }
QLabel#planPart { padding: 4px 9px; }
#planPart:hover { background: @hover; }
#planPart[chosen="true"] { border-color: #e1781a; }
#cardTag { color: @muted; font-weight: 600; }
#cardSo { font-weight: 700; }
#planInside QLabel { font-size: 10pt; }
#planInside QLabel#planHeading { color: @muted; font-weight: 600; padding: 0 8px; }
#planInside QLabel#planHeadline { font-weight: 700; padding: 0 8px; }
#planInside QLabel#planKind, #planInside QLabel#planBalance { padding: 0 8px; }
#planInside QLabel#planBalance { color: @muted; }
#planInside QLabel#planNote { color: #e1781a; padding: 0 8px; }
#planInside QLabel#planPart { background: transparent; border: 1px solid transparent; border-radius: 6px; padding: 1px 7px; }
#planInside QLabel#planLink { background: transparent; border: 1px solid transparent; border-left: 3px solid @bad; border-radius: 0; padding: 1px 7px; margin-left: 8px; }
#planInside QLabel#planLink[good="true"] { border-left-color: @good; }
#planInside QLabel#planPart:hover, #planInside QLabel#planLink:hover { background: @hover; }
#planInside QLabel#planPart[chosen="true"] { border-color: #e1781a; }
#planInside QLabel#planLink[chosen="true"] { background: @hover; }
#planBest { background: @sunken; border: 1px solid @border; border-radius: 8px; }
#habitStatus { color: @muted; }
QLabel#planPart[example="true"] { margin-left: 14px; }
QLabel#accuracy { background: @sunken; border-radius: 6px; font-size: 15pt; font-weight: 700; padding: 6px; }
QLabel#accuracy[side="white"] { background: #f5f5f5; color: #312e2b; }
QLabel#accuracy[side="black"] { background: #403d39; color: #f5f5f5; }

QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
QScrollBar::handle:vertical { background: @raised; border-radius: 3px; min-height: 30px; }
QScrollBar::handle:vertical:hover { background: @hover; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 2px; }
QScrollBar::handle:horizontal { background: @raised; border-radius: 3px; min-width: 30px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }

QMenuBar { background: @window; }
QMenuBar::item { color: @pageText; padding: 5px 10px; background: transparent; border-radius: 4px; }
QMenuBar::item:selected { background: @raised; color: @buttonText; }
QMenu { background: @panel; border: 1px solid @border; padding: 4px; }
QMenu::item { padding: 6px 24px 6px 24px; border-radius: 4px; }
QMenu::item:selected { background: @current; }
QMenu::item:disabled { color: @muted; }
QMenu::separator { height: 1px; background: @border; margin: 4px 6px; }
QStatusBar { background: @window; color: @pageMuted; }
QSplitter::handle { background: @window; }
QToolTip { background: @panel; color: @text; border: 1px solid @border; padding: 4px; }
QDialog, QMessageBox { background: @panel; }
QDialog#setup { background: @window; }
#problem { color: #e5533d; font-weight: 700; }
QComboBox { background: @sunken; border: 1px solid @border; border-radius: 5px; padding: 4px 8px; }
QComboBox QAbstractItemView { background: @panel; border: 1px solid @border; selection-background-color: @current; }
QRadioButton, QCheckBox { spacing: 6px; }
)";
    QString sheet = rules + look_rules(look().id);
    // Longer names first: @accentDark before @accent.
    const std::pair<const char*, QColor> names[] = {
        { "@evalBlack", c.evalBlack }, { "@evalWhite", c.evalWhite }, { "@buttonText", c.buttonText }, { "@onAccent", c.onAccent },
        { "@pageText", c.pageText }, { "@pageMuted", c.pageMuted }, { "@good", c.good }, { "@bad", c.bad },
        { "@accentLight", c.accent.lighter(112) }, { "@accentDark", c.accentDark }, { "@accent", c.accent },
        { "@window", c.window }, { "@panel", c.panel }, { "@sunken", c.sunken }, { "@raised", c.raised },
        { "@hover", c.hover }, { "@border", c.border }, { "@text", c.text }, { "@muted", c.muted }, { "@current", c.current },
    };
    for (const auto& [name, color] : names) sheet.replace(name, color.name());
    return sheet;
}

}  // namespace

const Colors& colors() { return *inUse; }

void use_colors(bool dark) {
    inUse = !is_look(LookId::CLASSIC) ? &look().colors : dark ? &DARK : &LIGHT;
    const Colors& c = *inUse;

    // Qt's "Fusion" style draws the same on every system, and follows the
    // style sheet best. The palette is for what the style sheet doesn't say.
    QApplication::setStyle(QStyleFactory::create("Fusion"));
    QPalette palette;
    palette.setColor(QPalette::Window, c.window);
    palette.setColor(QPalette::WindowText, c.text);
    palette.setColor(QPalette::Base, c.sunken);
    palette.setColor(QPalette::AlternateBase, c.panel);
    palette.setColor(QPalette::Text, c.text);
    palette.setColor(QPalette::Button, c.raised);
    palette.setColor(QPalette::ButtonText, c.buttonText);
    palette.setColor(QPalette::Highlight, c.accent);
    palette.setColor(QPalette::HighlightedText, c.onAccent);
    palette.setColor(QPalette::ToolTipBase, c.panel);
    palette.setColor(QPalette::ToolTipText, c.text);
    palette.setColor(QPalette::PlaceholderText, c.muted);
    palette.setColor(QPalette::Link, c.accent);
    for (const auto role : { QPalette::WindowText, QPalette::Text, QPalette::ButtonText })
        palette.setColor(QPalette::Disabled, role, c.muted);
    QApplication::setPalette(palette);
    qApp->setStyleSheet(style_sheet(c));
}

// ---------------------------------------------------------------------------
// The review's icons
// ---------------------------------------------------------------------------

QColor grade_color(Grade grade) {
    switch (grade) {
    case Grade::BOOK: return QColor(0xa8, 0x88, 0x65);
    case Grade::BRILLIANT: return QColor(0x1b, 0xac, 0xa6);
    case Grade::GREAT: return QColor(0x5c, 0x8b, 0xb0);
    case Grade::BEST: return QColor(0x81, 0xb6, 0x4c);
    case Grade::EXCELLENT: return QColor(0x96, 0xbc, 0x4b);
    case Grade::GOOD: return QColor(0x95, 0xaf, 0x8a);
    case Grade::INACCURACY: return QColor(0xf0, 0xb4, 0x2a);
    case Grade::MISTAKE: return QColor(0xe5, 0x8f, 0x2a);
    case Grade::BLUNDER: return QColor(0xca, 0x34, 0x31);
    case Grade::NONE: break;
    }
    return QColor(0x80, 0x80, 0x80);
}

QColor grade_text_color(Grade grade) {
    QColor color = grade_color(grade);
    if (is_look(LookId::CLASSIC)) return color;
    // How bright a color looks, and the contrast between two, as the rules for
    // readable web pages work it out. 4.5 is what those ask for.
    const auto brightness = [](const QColor& c) {
        const auto part = [](double x) { return x <= 0.04045 ? x / 12.92 : std::pow((x + 0.055) / 1.055, 2.4); };
        return 0.2126 * part(c.redF()) + 0.7152 * part(c.greenF()) + 0.0722 * part(c.blueF());
    };
    const double behind = brightness(colors().sunken);
    for (int i = 0; i < 20; ++i) {
        const double own = brightness(color);
        if ((std::max(own, behind) + 0.05) / (std::min(own, behind) + 0.05) >= 4.5) break;
        color = behind > 0.18 ? color.darker(110) : color.lighter(110);
    }
    return color;
}

QString grade_name(Grade grade) {
    switch (grade) {
    case Grade::BOOK: return "Book";
    case Grade::BRILLIANT: return "Brilliant";
    case Grade::GREAT: return "Great";
    case Grade::BEST: return "Best";
    case Grade::EXCELLENT: return "Excellent";
    case Grade::GOOD: return "Good";
    case Grade::INACCURACY: return "Inaccuracy";
    case Grade::MISTAKE: return "Mistake";
    case Grade::BLUNDER: return "Blunder";
    case Grade::NONE: break;
    }
    return QString();
}

void draw_grade(QPainter& painter, Grade grade, const QRectF& circle) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(grade_color(grade));
    painter.drawEllipse(circle);

    painter.setPen(Qt::NoPen);

    // The symbol inside, drawn on a circle of 100 by 100 and scaled to fit.
    painter.translate(circle.topLeft());
    painter.scale(circle.width() / 100, circle.height() / 100);
    painter.setBrush(Qt::white);
    QPainterPath shape;
    switch (grade) {
    case Grade::BEST: {  // a star: points on two circles, one big and one small
        QPolygonF star;
        for (int i = 0; i < 10; ++i) {
            const double angle = -std::numbers::pi / 2 + i * std::numbers::pi / 5, r = i % 2 ? 15 : 34;
            star << QPointF(50 + r * std::cos(angle), 53 + r * std::sin(angle));
        }
        shape.addPolygon(star);
        break;
    }
    case Grade::BOOK:  // an open book: two pages
        shape.moveTo(22, 30); shape.lineTo(47, 36); shape.lineTo(47, 74); shape.lineTo(22, 68); shape.closeSubpath();
        shape.moveTo(78, 30); shape.lineTo(53, 36); shape.lineTo(53, 74); shape.lineTo(78, 68); shape.closeSubpath();
        break;
    case Grade::EXCELLENT:  // a thumb up: the wrist, then the hand with the thumb
        shape.addRoundedRect(QRectF(24, 46, 10, 30), 3, 3);
        shape.moveTo(38, 47); shape.lineTo(47, 31);
        shape.cubicTo(49, 27, 50, 23, 50, 20); shape.cubicTo(50, 16, 55, 15, 57, 18);
        shape.cubicTo(60, 22, 59, 29, 57, 35); shape.lineTo(56, 41); shape.lineTo(71, 41);
        shape.cubicTo(75, 41, 77, 44, 76, 48); shape.lineTo(72, 71); shape.cubicTo(71, 74, 69, 76, 66, 76);
        shape.lineTo(38, 76); shape.closeSubpath();
        break;
    case Grade::GOOD: {  // a tick
        QPainterPath tick;
        tick.moveTo(28, 52); tick.lineTo(43, 66); tick.lineTo(72, 36);
        painter.strokePath(tick, QPen(Qt::white, 11, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        break;
    }
    default: {  // the symbols chess books use: !! ! ?! ? ??
        const QString text = grade == Grade::BLUNDER ? "??" : grade == Grade::MISTAKE ? "?" : grade == Grade::INACCURACY ? "?!"
                           : grade == Grade::BRILLIANT ? "!!" : grade == Grade::GREAT ? "!" : "";
        QFont font("Segoe UI");
        font.setPixelSize(text.size() > 1 ? 54 : 66);
        font.setWeight(QFont::Black);
        font.setLetterSpacing(QFont::PercentageSpacing, 88);
        shape.addText(0, 0, font, text);
        shape.translate(QPointF(50, 50) - shape.boundingRect().center());
        break;
    }
    }
    painter.drawPath(shape);
    painter.restore();
}

QPixmap grade_pixmap(Grade grade, int size, const QWidget* forScreen) {
    const qreal scale = forScreen ? forScreen->devicePixelRatioF() : qApp->devicePixelRatio();
    QPixmap pixmap(int(std::ceil(size * scale)), int(std::ceil(size * scale)));
    pixmap.setDevicePixelRatio(scale);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    draw_grade(painter, grade, QRectF(0.5, 0.5, size - 1, size - 1));
    return pixmap;
}

// ---------------------------------------------------------------------------
// The pictures on the buttons
// ---------------------------------------------------------------------------

QIcon button_icon(ButtonIcon kind) {
    QIcon icon;
    for (const int size : { 20, 40 }) {  // the second for screens that scale by 200%
        QPixmap pixmap(size, size);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.scale(size / 20.0, size / 20.0);
        const QPen pen(colors().buttonText, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter.setPen(pen);
        QPainterPath path;
        switch (kind) {
        case ButtonIcon::BACK: path.moveTo(12.5, 4.5); path.lineTo(7, 10); path.lineTo(12.5, 15.5); break;
        case ButtonIcon::FORWARD: path.moveTo(7.5, 4.5); path.lineTo(13, 10); path.lineTo(7.5, 15.5); break;
        case ButtonIcon::FIRST:
            path.moveTo(14, 4.5); path.lineTo(8.5, 10); path.lineTo(14, 15.5);
            path.moveTo(5, 4.5); path.lineTo(5, 15.5);
            break;
        case ButtonIcon::LAST:
            path.moveTo(6, 4.5); path.lineTo(11.5, 10); path.lineTo(6, 15.5);
            path.moveTo(15, 4.5); path.lineTo(15, 15.5);
            break;
        case ButtonIcon::FLIP:  // two arrows, up and down
            path.moveTo(6.5, 16); path.lineTo(6.5, 4); path.moveTo(3, 7.5); path.lineTo(6.5, 4); path.lineTo(10, 7.5);
            path.moveTo(13.5, 4); path.lineTo(13.5, 16); path.moveTo(10, 12.5); path.lineTo(13.5, 16); path.lineTo(17, 12.5);
            break;
        }
        painter.drawPath(path);
        painter.end();
        icon.addPixmap(pixmap);
        // A button that can't be used shows the same, but faint.
        QPixmap faint(size, size);
        faint.fill(Qt::transparent);
        QPainter fade(&faint);
        fade.setOpacity(0.3);
        fade.drawPixmap(0, 0, pixmap);
        fade.end();
        icon.addPixmap(faint, QIcon::Disabled);
    }
    return icon;
}

void set_chip(QWidget* label, const char* kind) {
    if (label->property("chip").toString() == kind) return;
    label->setProperty("chip", kind);
    // The style sheet only looks at properties again when asked to.
    label->style()->unpolish(label);
    label->style()->polish(label);
    if (!is_look(LookId::CLASSIC)) label->updateGeometry();  // other fonts, another height
}
