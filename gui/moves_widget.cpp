#include "moves_widget.h"

#include <QAbstractTextDocumentLayout>
#include <QContextMenuEvent>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlockFormat>
#include <QTextCharFormat>
#include <QTextCursor>

#include <algorithm>

#include "game.h"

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
}

void MovesWidget::set_game(const Game& game) {
    places.clear();
    setExtraSelections({});
    clear();

    QTextCharFormat mainMove, move, comment;
    mainMove.setFontWeight(QFont::Bold);
    comment.setForeground(COMMENT);
    QTextBlockFormat mainBlock, variationBlock;
    mainBlock.setBottomMargin(3);
    variationBlock.setBottomMargin(3);
    variationBlock.setLeftMargin(18);

    QTextCursor cursor(document());
    cursor.beginEditBlock();  // lay the text out once, at the end
    cursor.setBlockFormat(mainBlock);
    bool space = false;     // a space is due before the next word
    bool newBlock = false;  // ... or a new paragraph
    const auto write = [&](const QString& text, const QTextCharFormat& format) {
        if (newBlock) cursor.insertBlock(mainBlock);
        else if (space) cursor.insertText(" ", move);
        cursor.insertText(text, format);
        newBlock = false;
        space = true;
    };

    for (const GameText& piece : in_reading_order(game)) {
        switch (piece.kind) {
        case GameText::MOVE: {
            const QTextCharFormat& format = piece.depth == 0 ? mainMove : move;
            if (!piece.number.empty()) {
                write(QString::fromStdString(piece.number), move);
                cursor.insertText(QString(QChar::Nbsp), move);  // a space that never ends a line
                space = false;
            }
            QString text = QString::fromStdString(piece.text);
            for (int nag : game.node(piece.node).nags) text += nag_symbol(nag);
            write(text, format);
            places.push_back({ piece.node, int(cursor.position() - text.size()), cursor.position() });
            break;
        }
        case GameText::COMMENT: {
            // Websites put clock times and the like into comments, as
            // [%clk 0:03:00]. They stay in the game, but aren't shown.
            static const QRegularExpression COMMAND("\\[%[^\\]]*\\]");
            const QString text = QString::fromStdString(piece.text).remove(COMMAND).simplified();
            if (!text.isEmpty()) write(text, comment);
            break;
        }
        case GameText::VARIATION_START:
            // A variation of the main line is a paragraph of its own. One
            // inside another variation goes between brackets in the text.
            if (piece.depth == 1) {
                cursor.insertBlock(variationBlock);
                newBlock = false;
            } else {
                write("(", move);
            }
            space = false;
            break;
        case GameText::VARIATION_END:
            if (piece.depth == 1) newBlock = true;
            else cursor.insertText(")", move);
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
    QTextEdit::ExtraSelection mark;
    mark.cursor = select_move(node);
    mark.format.setBackground(palette().highlight());
    mark.format.setForeground(palette().highlightedText());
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
