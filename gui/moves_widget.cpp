#include "moves_widget.h"

#include <QAbstractTextDocumentLayout>
#include <QContextMenuEvent>
#include <QFontMetricsF>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlockFormat>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QPainter>
#include <QPaintEvent>
#include <QTextBlock>
#include <QTextOption>
#include <QUrl>

#include <algorithm>
#include <cmath>

#include "game.h"
#include "looks.h"
#include "style.h"

namespace {

const QColor COMMENT(95, 150, 95);  // readable on a light and on a dark background

constexpr int ICON = 16;     // a grade's icon in front of a move, in pixels
constexpr int PADDING = 5;   // room around the text of a row

// How a grade's icon sits in the text: a picture under the grade's name.
QTextImageFormat icon_format(Grade grade) {
    QTextImageFormat icon;
    icon.setName(QString("grade:%1").arg(int(grade)));
    icon.setWidth(ICON);
    icon.setHeight(ICON);
    icon.setVerticalAlignment(QTextCharFormat::AlignMiddle);
    return icon;
}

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
    const auto grade_of = [](const std::unordered_map<int, Grade>& in, int node) {
        const auto found = in.find(node);
        return found == in.end() ? Grade::NONE : found->second;
    };
    // Writing the whole game again takes long for a long game (over 100 ms
    // in a Debug build), and the live engine adds a grade every few moves.
    // So only the icons that changed are swapped, right in the text. An
    // icon is two characters in front of its move: the picture and a space.
    // From the end backwards, so that a change doesn't move the places of
    // the ones still to come.
    QTextCursor cursor(document());
    cursor.beginEditBlock();  // lay the text out once, at the end
    for (int p = int(places.size()) - 1; p >= 0; --p) {
        const Grade before = grade_of(grades, places[p].node), after = grade_of(newGrades, places[p].node);
        if (before == after) continue;
        const int begin = places[p].begin;
        int shift = 0;
        if (before != Grade::NONE) {  // the old icon goes
            cursor.setPosition(begin - 2);
            cursor.setPosition(begin, QTextCursor::KeepAnchor);
            cursor.removeSelectedText();
            shift -= 2;
        }
        if (after != Grade::NONE) {
            cursor.setPosition(begin + shift);
            // The space gets the move's own look (the character after it).
            QTextCursor move = cursor;
            move.movePosition(QTextCursor::NextCharacter);
            const QTextCharFormat format = move.charFormat();
            cursor.insertImage(icon_format(after));
            cursor.insertText(" ", format);
            shift += 2;
        }
        // Everything from this move on is now that much further along.
        for (std::size_t later = p; later < places.size(); ++later) {
            places[later].begin += shift;
            places[later].end += shift;
        }
    }
    cursor.endEditBlock();
    grades = newGrades;
    set_current(current);  // the mark is on the old places
}

// The moves look like a table: a row for each move number, with columns for
// the number, White's move and Black's move. But it isn't one: Qt works out
// the whole of a table again whenever anything in it changes, which takes
// about 100 ms for a long game in a Debug build. So each row is a paragraph of
// its own, with tab stops for the columns ("12.<tab>Nf3<tab>Nc6"), and the
// shading of every other row is painted by paintEvent.
void MovesWidget::write() {
    places.clear();
    shadedRows.clear();
    setExtraSelections({});
    clear();
    plain.clear();

    const Colors& c = colors();
    QFont font = this->font();
    font.setPointSizeF(10.5);
    document()->setDefaultFont(font);
    columns = column_tabs();
    // The review's icons are pictures in the text. The document keeps them
    // under a name, like a web page keeps its images under their address.
    for (const Grade grade : { Grade::BRILLIANT, Grade::GREAT, Grade::BEST, Grade::EXCELLENT, Grade::GOOD, Grade::BOOK,
                               Grade::INACCURACY, Grade::MISTAKE, Grade::BLUNDER })
        document()->addResource(QTextDocument::ImageResource, QUrl(QString("grade:%1").arg(int(grade))),
                                grade_pixmap(grade, ICON, this).toImage());

    QTextCharFormat numberFormat, mainMove, move, comment;
    numberFormat.setForeground(c.muted);
    mainMove.setForeground(c.text);
    mainMove.setFontWeight(QFont::DemiBold);
    move.setForeground(c.muted);
    comment.setForeground(is_look(LookId::CLASSIC) ? COMMENT : c.good);
    comment.setFontItalic(true);

    // Room above and below each row, and on the left of a row of moves. A
    // variation or a comment is moved in a bit further. (Between two rows,
    // Qt only keeps the bigger of the room below the first and above the
    // second. So it's all above, twice as much, except for the first row.)
    QTextBlockFormat moveRow, wholeRow;
    for (QTextBlockFormat* row : { &moveRow, &wholeRow }) row->setTopMargin(2 * PADDING);
    moveRow.setLeftMargin(PADDING);
    moveRow.setTabPositions(columns);
    moveRow.setNonBreakableLines(true);  // a row of moves is never cut in two lines
    wholeRow.setLeftMargin(PADDING + 14);
    wholeRow.setRightMargin(PADDING);

    QTextCursor at(document());  // everything is written at the end
    at.beginEditBlock();         // lay the text out once, at the end
    bool firstRow = true;
    int mainRows = 0;
    bool blackFree = false;  // the last row has White's move, and room for Black's
    bool insideSpace = false;

    // A new row at the end: a paragraph. A row for moves is shaded every
    // other time; a variation or a comment fills the whole row.
    const auto newRow = [&](bool whole) {
        QTextBlockFormat format = whole ? wholeRow : moveRow;
        if (firstRow) {  // the document starts with an empty paragraph
            format.setTopMargin(PADDING);
            at.setBlockFormat(format);
        } else {
            at.insertBlock(format);
        }
        firstRow = false;
        blackFree = false;
        if (whole) insideSpace = false;
        else if (mainRows++ % 2 == 1) shadedRows.push_back(at.block().blockNumber());
    };
    // Writes a move here, with its icon in front, and remembers where it is.
    const auto writeMove = [&](int node, const QString& text, const QTextCharFormat& format) {
        const auto grade = grades.find(node);
        if (grade != grades.end() && grade->second != Grade::NONE) {
            at.insertImage(icon_format(grade->second));
            at.insertText(" ", format);
        }
        const int begin = at.position();
        at.insertText(text, format);
        places.push_back({ node, begin, at.position() });
    };
    // In a variation or a comment: words with spaces between them.
    const auto writeInside = [&](const QString& text, const QTextCharFormat& format) {
        if (insideSpace) at.insertText(" ", format);
        at.insertText(text, format);
        insideSpace = true;
    };

    // The plain text, the way the box showed the moves before it had columns.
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
                    at.insertText(QString(QChar::Nbsp), move);  // a space that never ends a line
                    insideSpace = false;
                }
                if (insideSpace) at.insertText(" ", move);
                writeMove(piece.node, text, move);
                insideSpace = true;
            } else if (!number.endsWith("...") && !number.isEmpty()) {  // White's move starts a row
                newRow(false);
                at.insertText(number + '\t', numberFormat);
                writeMove(piece.node, text, mainMove);
                blackFree = true;
            } else {  // Black's: next to White's, or in a row of its own
                if (!blackFree) {
                    newRow(false);
                    at.insertText(number.isEmpty() ? QString() : number.left(number.indexOf('.')) + ".", numberFormat);
                    at.insertText("\t...", numberFormat);
                }
                at.insertText("\t", numberFormat);
                writeMove(piece.node, text, mainMove);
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
                at.insertText(")", move);
            }
            break;
        }
    }
    // The last row gets room below it too.
    QTextBlockFormat last = at.blockFormat();
    last.setBottomMargin(PADDING);
    at.setBlockFormat(last);
    at.endEditBlock();
}

QList<QTextOption::Tab> MovesWidget::column_tabs() const {
    // Where the columns begin, counted from the left edge of the text (after
    // the row's margin): at 16% and 58% of the width, like the table had.
    const double width = viewport()->width();
    const double numbers = std::max(width * 0.16, QFontMetricsF(document()->defaultFont()).horizontalAdvance("000.") + 6);
    return { QTextOption::Tab(numbers, QTextOption::LeftTab), QTextOption::Tab(std::max(width * 0.58, numbers + 60), QTextOption::LeftTab) };
}

void MovesWidget::resizeEvent(QResizeEvent* event) {
    QTextEdit::resizeEvent(event);
    // Wider or narrower: the columns move along, in each row of moves (the
    // ones with tab stops).
    const QList<QTextOption::Tab> now = column_tabs();
    if (now == columns) return;
    columns = now;
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    for (QTextBlock row = document()->begin(); row.isValid(); row = row.next()) {
        QTextBlockFormat format = row.blockFormat();
        if (!format.hasProperty(QTextFormat::TabPositions)) continue;
        format.setTabPositions(columns);
        cursor.setPosition(row.position());
        cursor.setBlockFormat(format);
    }
    cursor.endEditBlock();
}

void MovesWidget::paintEvent(QPaintEvent* event) {
    // The shading of every other row, under the text.
    {
        QPainter painter(viewport());
        const QAbstractTextDocumentLayout* layout = document()->documentLayout();
        const int scrolled = verticalScrollBar()->value();
        const QRect visible = event->rect();
        const double round = is_look(LookId::CLASSIC) ? 0 : 8;
        painter.setRenderHint(QPainter::Antialiasing, round > 0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(colors().sunken);
        for (const int number : shadedRows) {
            const QTextBlock row = document()->findBlockByNumber(number);
            if (!row.isValid()) continue;
            // The block's rectangle leaves out the room above and below.
            const QRectF r = layout->blockBoundingRect(row);
            const QRect band(0, int(std::floor(r.top() - PADDING)) - scrolled, viewport()->width(), int(std::ceil(r.height() + 2 * PADDING)));
            if (band.top() > visible.bottom()) break;  // the rows come in order
            if (!band.intersects(visible)) continue;
            if (round > 0) painter.drawRoundedRect(QRectF(band), round, round);
            else painter.fillRect(band, colors().sunken);
        }
    }
    QTextEdit::paintEvent(event);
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
