#include "moves_widget.h"

#include <QAbstractTextDocumentLayout>
#include <QContextMenuEvent>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlockFormat>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextTable>
#include <QUrl>

#include <algorithm>

#include "game.h"
#include "style.h"

namespace {

const QColor COMMENT(95, 150, 95);  // readable on a light and on a dark background

// PGN stores symbols as numbers. These are the ones people use.
QString nag_symbol(int nag) {
    switch (nag) {
    case 1: return "!";
    case 2: return "?";
    case 3: return "!!";
    case 4: return "??";
    case 5: return "!?";
    case 6: return "?!";
    case 10: return " =";              // even
    case 13: return QString(u" \u221E");        // unclear
    case 14: return QString(u" \u2A72");        // White is slightly better
    case 15: return QString(u" \u2A71");        // Black is
    case 16: return QString(u" \u00B1");        // White is better
    case 17: return QString(u" \u2213");
    case 18: return QString(u" +\u2212");       // White is winning
    case 19: return QString(u" \u2212+");
    default: return QString(" $%1").arg(nag);
    }
}

}  // namespace

MovesWidget::MovesWidget(QWidget* parent) : QTextEdit(parent) {
    setReadOnly(true);
    setTextInteractionFlags(Qt::NoTextInteraction);  // no selecting: a click means "go to this move"
    setFocusPolicy(Qt::NoFocus);                     // so the arrow keys keep working
    setUndoRedoEnabled(false);
    document()->setDocumentMargin(0);
}

void MovesWidget::set_game(const Game& newGame) {
    game = newGame;
    write();
}

void MovesWidget::set_grades(const std::unordered_map<int, Grade>& newGrades) {
    if (newGrades == grades) return;
    grades = newGrades;
    write();
    set_current(current);
}

void MovesWidget::write() {
    places.clear();
    setExtraSelections({});
    clear();
    plain.clear();

    const Colors& c = colors();
    QFont font = this->font();
    font.setPointSizeF(10.5);
    document()->setDefaultFont(font);
    // The review's icons are pictures in the text. The document keeps them
    // under a name, like a web page keeps its images under their address.
    constexpr int ICON = 16;
    for (const Grade grade : { Grade::BRILLIANT, Grade::GREAT, Grade::BEST, Grade::EXCELLENT, Grade::GOOD, Grade::BOOK,
                               Grade::INACCURACY, Grade::MISTAKE, Grade::BLUNDER })
        document()->addResource(QTextDocument::ImageResource, QUrl(QString("grade:%1").arg(int(grade))),
                                grade_pixmap(grade, ICON, this).toImage());

    QTextCharFormat numberFormat, mainMove, move, comment;
    numberFormat.setForeground(c.muted);
    mainMove.setForeground(c.text);
    mainMove.setFontWeight(QFont::DemiBold);
    move.setForeground(c.muted);
    comment.setForeground(COMMENT);
    comment.setFontItalic(true);

    // A table of three columns: the number, White's move, Black's move.
    QTextTableFormat tableFormat;
    tableFormat.setBorderStyle(QTextFrameFormat::BorderStyle_None);
    tableFormat.setBorder(0);
    tableFormat.setCellSpacing(0);
    tableFormat.setCellPadding(5);
    tableFormat.setWidth(QTextLength(QTextLength::PercentageLength, 100));
    tableFormat.setColumnWidthConstraints({ QTextLength(QTextLength::PercentageLength, 16), QTextLength(QTextLength::PercentageLength, 42),
                                            QTextLength(QTextLength::PercentageLength, 42) });

    QTextCursor cursor(document());
    cursor.beginEditBlock();  // lay the text out once, at the end
    QTextTable* table = nullptr;
    int row = -1, mainRows = 0;
    bool blackFree = false;  // the last row has White's move, and room for Black's
    QTextCursor inside;      // where a variation or a comment goes on, in its row
    bool insideSpace = false;

    // A new row at the end. A row for moves is shaded every other time; a
    // variation or a comment fills the whole row.
    const auto newRow = [&](bool whole) {
        if (!table) table = cursor.insertTable(1, 3, tableFormat);
        else table->appendRows(1);
        row = table->rows() - 1;
        blackFree = false;
        if (whole) {
            table->mergeCells(row, 0, 1, 3);
            inside = table->cellAt(row, 0).firstCursorPosition();
            QTextBlockFormat indent;
            indent.setLeftMargin(14);
            inside.setBlockFormat(indent);
            insideSpace = false;
        } else if (mainRows++ % 2 == 1) {
            QTextTableCellFormat shaded;
            shaded.setBackground(c.sunken);
            for (int column = 0; column < 3; ++column) table->cellAt(row, column).setFormat(shaded);
        }
    };
    // Writes a move at this place, with its icon in front, and remembers where it is.
    const auto writeMove = [&](QTextCursor& at, int node, const QString& text, const QTextCharFormat& format) {
        const auto grade = grades.find(node);
        if (grade != grades.end() && grade->second != Grade::NONE) {
            QTextImageFormat icon;
            icon.setName(QString("grade:%1").arg(int(grade->second)));
            icon.setWidth(ICON);
            icon.setHeight(ICON);
            icon.setVerticalAlignment(QTextCharFormat::AlignMiddle);
            at.insertImage(icon);
            at.insertText(" ", format);
        }
        const int begin = at.position();
        at.insertText(text, format);
        places.push_back({ node, begin, at.position() });
    };
    // In a variation or a comment: words with spaces between them.
    const auto writeInside = [&](const QString& text, const QTextCharFormat& format) {
        if (insideSpace) inside.insertText(" ", format);
        inside.insertText(text, format);
        insideSpace = true;
    };

    // The plain text, the way the box showed the moves before it had a table.
    bool space = false, newParagraph = false;
    const auto writePlain = [&](const QString& text) {
        if (newParagraph) plain += '\n';
        else if (space) plain += ' ';
        plain += text;
        newParagraph = false;
        space = true;
    };

    for (const GameText& piece : in_reading_order(game)) {
        const QString number = QString::fromStdString(piece.number);
        switch (piece.kind) {
        case GameText::MOVE: {
            QString text = QString::fromStdString(piece.text);
            for (int nag : game.node(piece.node).nags) text += nag_symbol(nag);
            if (!number.isEmpty()) {
                writePlain(number);
                space = false;
                plain += ' ';
            }
            writePlain(text);

            if (piece.depth > 0) {  // in a variation's row
                if (!number.isEmpty()) {
                    writeInside(number, move);
                    inside.insertText(QString(QChar::Nbsp), move);  // a space that never ends a line
                    insideSpace = false;
                }
                if (insideSpace) inside.insertText(" ", move);
                writeMove(inside, piece.node, text, move);
                insideSpace = true;
            } else if (!number.endsWith("...") && !number.isEmpty()) {  // White's move starts a row
                newRow(false);
                QTextCursor at = table->cellAt(row, 0).firstCursorPosition();
                at.insertText(number, numberFormat);
                at = table->cellAt(row, 1).firstCursorPosition();
                writeMove(at, piece.node, text, mainMove);
                blackFree = true;
            } else {  // Black's: next to White's, or in a row of its own
                if (!blackFree) {
                    newRow(false);
                    QTextCursor at = table->cellAt(row, 0).firstCursorPosition();
                    at.insertText(number.isEmpty() ? QString() : number.left(number.indexOf('.')) + ".", numberFormat);
                    at = table->cellAt(row, 1).firstCursorPosition();
                    at.insertText("...", numberFormat);
                }
                QTextCursor at = table->cellAt(row, 2).firstCursorPosition();
                writeMove(at, piece.node, text, mainMove);
                blackFree = false;
            }
            break;
        }
        case GameText::COMMENT: {
            // Websites put clock times and the like into comments, as
            // [%clk 0:03:00]. They stay in the game, but aren't shown.
            static const QRegularExpression COMMAND("\\[%[^\\]]*\\]");
            const QString text = QString::fromStdString(piece.text).remove(COMMAND).simplified();
            if (text.isEmpty()) break;
            writePlain(text);
            if (piece.depth == 0) newRow(true);
            writeInside(text, comment);
            break;
        }
        case GameText::VARIATION_START:
            // A variation of the main line gets a row of its own. One inside
            // another variation goes between brackets.
            if (piece.depth == 1) {
                plain += '\n';
                newParagraph = false;
                newRow(true);
            } else {
                writePlain("(");
                writeInside("(", move);
                insideSpace = false;
            }
            space = false;
            break;
        case GameText::VARIATION_END:
            if (piece.depth == 1) {
                newParagraph = true;
            } else {
                plain += ')';
                inside.insertText(")", move);
            }
            break;
        }
    }
    cursor.endEditBlock();
}

QTextCursor MovesWidget::select_move(int node) const {
    QTextCursor cursor(document());
    const auto place = std::find_if(places.begin(), places.end(), [&](const Place& p) { return p.node == node; });
    if (place != places.end()) {
        cursor.setPosition(place->begin);
        cursor.setPosition(place->end, QTextCursor::KeepAnchor);
    }
    return cursor;
}

void MovesWidget::set_current(int node) {
    current = node;
    QTextEdit::ExtraSelection mark;
    mark.cursor = select_move(node);
    mark.format.setBackground(colors().current);
    mark.format.setForeground(colors().text);
    mark.format.setFontWeight(QFont::Bold);
    setExtraSelections({ mark });

    QTextCursor place = mark.cursor;
    place.clearSelection();
    setTextCursor(place);  // it's invisible here, but the text scrolls to it
    ensureCursorVisible();
}

QRect MovesWidget::move_rect(int node) const {
    const QTextCursor selected = select_move(node);
    if (!selected.hasSelection()) return QRect();
    QTextCursor begin = selected, end = selected;
    begin.setPosition(selected.selectionStart());
    end.setPosition(selected.selectionEnd());
    return cursorRect(begin).united(cursorRect(end));
}

int MovesWidget::node_at(const QPoint& point) const {
    // The layout counts from the top of the text, which may be scrolled out of sight.
    const QPointF inText(point.x() + horizontalScrollBar()->value(), point.y() + verticalScrollBar()->value());
    const int position = document()->documentLayout()->hitTest(inText, Qt::ExactHit);
    if (position < 0) return -1;  // not on any text
    for (const Place& place : places)
        if (position >= place.begin && position <= place.end) return place.node;
    return -1;
}

void MovesWidget::mousePressEvent(QMouseEvent* event) {
    const int node = node_at(event->position().toPoint());
    if (event->button() == Qt::LeftButton && node >= 0) Q_EMIT move_clicked(node);
}

void MovesWidget::contextMenuEvent(QContextMenuEvent* event) {
    const int node = node_at(event->pos());
    if (node < 0) return;
    Q_EMIT move_clicked(node);
    Q_EMIT menu_wanted(event->globalPos());
}
