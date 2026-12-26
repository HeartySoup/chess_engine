#include "plan_panel.h"

#include <QHBoxLayout>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include "cards.h"
#include "line_label.h"
#include "notation.h"
#include "plan_story.h"

PlanPanel::PlanPanel() {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 12, 0, 0);
    column->setSpacing(8);
    auto* buttons = new QHBoxLayout;
    for (int side : {WHITE, BLACK}) {
        sideButtons[side] = new QPushButton(side == WHITE ? "Plan for White" : "Plan for Black");
        sideButtons[side]->setToolTip("What should this side try to do here?");
        connect(sideButtons[side], &QPushButton::clicked, this, [this, side] { Q_EMIT plan_wanted(Color(side)); });
        buttons->addWidget(sideButtons[side]);
    }
    column->addLayout(buttons);

    inside = new QWidget;
    rows = new QVBoxLayout(inside);
    rows->setContentsMargins(0, 0, 6, 0);
    rows->setSpacing(6);
    auto* scroll = new QScrollArea;
    scroll->setWidget(inside);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    column->addWidget(scroll, 1);
    show_hint();
}

void PlanPanel::clear() {
    while (QLayoutItem* item = rows->takeAt(0)) {
        // Later, not now: this can be called from a click on one of them.
        if (QWidget* w = item->widget()) { w->hide(); w->deleteLater(); }
        delete item;
    }
    parts.clear();
    explaining = nullptr;
    if (chosen >= 0) Q_EMIT marks_wanted(0, {});
    chosen = -1;
}

void PlanPanel::settle() { settle_parts(inside); }

void PlanPanel::show_message(const QString& text) {
    clear();
    add_text(text, "hint");
    rows->addStretch();
    settle();
}

void PlanPanel::show_hint() {
    show_message("Is there one strong move to find, or a longer plan? Shows what to aim for, and how the pieces work together for it.");
}

void PlanPanel::show_progress(double done) {
    show_message(QString("Playing the position out... %1%").arg(int(done * 100)));
}

void PlanPanel::add_heading(const QString& text) { add_text(text, "heading"); }

void PlanPanel::add_text(const QString& text, const char* name) {
    auto* label = new QLabel(text);
    label->setObjectName(name);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    rows->addWidget(label);
    label->show();
}

void PlanPanel::make_clickable(QWidget* part, std::function<void()>& clicked, Bitboard squares, const std::vector<Move>& moves) {
    const int index = int(parts.size());
    parts.push_back(part);
    part->setCursor(Qt::PointingHandCursor);
    part->setToolTip("Click to see it on the board");
    clicked = [this, index, squares, moves] {
        const int before = chosen;
        if (before >= 0) set_chosen(parts[before], false);
        chosen = before == index ? -1 : index;  // a second click takes it away again
        if (chosen >= 0) set_chosen(parts[index], true);
        if (chosen >= 0) Q_EMIT marks_wanted(squares, moves);
        else Q_EMIT marks_wanted(0, {});
    };
    rows->addWidget(part);
    part->show();
}

void PlanPanel::add_part(const QString& text, Bitboard squares, const std::vector<Move>& moves) {
    auto* part = new PartLabel(text);
    make_clickable(part, part->clicked, squares, moves);
}

// One row with a short word in front: a side, or a move.
void PlanPanel::add_row(const QString& tag, const QString& text, Bitboard squares, const std::vector<Move>& moves, int tagWidth) {
    auto* card = new RowCard;
    card->set_tag_width(tagWidth);
    card->add_row(tag, text, "cardText");
    make_clickable(card, card->clicked, squares, moves);
}

void PlanPanel::show_explaining(double done) {
    if (explaining) explaining->setText(QString("Trying the other moves... %1%").arg(int(done * 100)));
}

void PlanPanel::show_plan(const GamePlan& plan, const Commentary* why) {
    const PlanStory story = tell_plan(plan, why);
    clear();
    const bool puzzle = story.kind == PlanStory::PUZZLE;
    const QString score = QString::fromStdString(story.score);
    if (story.kind == PlanStory::OVER) { add_text(score, "planHeadline"); rows->addStretch(); settle(); return; }

    // What kind it is, and who is better.
    QString first = QString(puzzle ? "Puzzle" : "Positional plan") + QString::fromUtf8(" \u00b7 ") + score;
    if (!plan.reply.is_null()) first += QString(" After the best move, %1.").arg(QString::fromStdString(plan.replyText));
    add_text(first, "planKind");
    add_text(QString::fromStdString(story.title), "planHeadline");
    if (!story.because.text.empty()) add_part(QString::fromStdString(story.because.text), story.because.squares, story.because.moves);

    for (const PlanStory::Section& section : story.sections) {
        add_heading(QString::fromStdString(section.heading));
        for (const PlanStory::Part& p : section.parts) {
            if (p.tag.empty()) add_part(QString::fromStdString(p.text), p.squares, p.moves);
            else add_row(QString::fromStdString(p.tag), QString::fromStdString(p.text), p.squares, p.moves, 74);
        }
    }
    if (story.waiting) {
        add_text("", "planBalance");
        explaining = qobject_cast<QLabel*>(rows->itemAt(rows->count() - 1)->widget());
        show_explaining(0);
    }

    // The line, to click through.
    std::vector<Move> line = plan.line;
    Board from = plan.start;
    if (!plan.reply.is_null()) {
        line.insert(line.begin(), plan.reply);
        from.undo_move();
    }
    add_heading(puzzle ? "The solution" : "How it could go");
    auto* moves = new LineLabel(3);
    moves->setObjectName("line");
    moves->setText(QString::fromStdString(line_to_san(from, line)));
    moves->clicked = [this, line](int count) { Q_EMIT line_clicked(line, count); };
    rows->addWidget(moves);
    moves->show();
    rows->addStretch();
    settle();
}
