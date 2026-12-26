#include "plan_panel.h"

#include <QHBoxLayout>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include "cards.h"
#include "line_label.h"
#include "notation.h"
#include "purpose.h"

namespace {

// Where these moves go.
Bitboard squares_of(const std::vector<Move>& moves) {
    Bitboard b = 0;
    for (Move m : moves) b |= square_bb(m.to());
    return b;
}

// Every other move, from the first on: one side's.
std::vector<Move> own_moves(const std::vector<Move>& line) {
    std::vector<Move> own;
    for (std::size_t i = 0; i < line.size(); i += 2) own.push_back(line[i]);
    return own;
}

}  // namespace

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
    worths.clear();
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
    show_message("Explains the position for either side: who has what, what the best move is for, why other moves are worse, and what both sides are after.");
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

void PlanPanel::add_card(const GamePlan& plan, int index) {
    const Idea& idea = plan.ideas[index];
    auto* card = new RowCard;
    Bitboard squares = idea.squares;
    for (std::size_t i = 0; i < idea.because.size(); ++i) {
        card->add_row(i == 0 ? "Because" : "and", QString::fromStdString(idea.because[i].text) + (idea.because[i].together ? ". The two matter much more together." : "."), "cardBecause");
        squares |= idea.because[i].squares;
    }
    // Without a proven reason it doesn't make one up.
    card->add_row(idea.because.empty() ? "Aim" : "So", QString::fromStdString(idea.goal) + ".", "cardSo");
    if (!idea.how.empty()) card->add_row("How", QString::fromStdString(idea.how), "cardHow");
    if (idea.weight >= IDEA_LIKELY) worths.push_back({index, card->add_row("Worth", "", "cardWorth")});
    make_clickable(card, card->clicked, squares, idea.moves);
}

void PlanPanel::show_worths(const GamePlan& plan) {
    for (const auto& [index, label] : worths) {
        if (index >= int(plan.ideas.size())) continue;
        const std::string text = worth_text(plan, plan.ideas[index]);
        label->setText(text.empty() ? QString(u"Trying it without\u2026") : QString::fromStdString(text));
    }
    settle();
}

void PlanPanel::show_explaining(double done) {
    if (explaining) explaining->setText(QString("Trying the other moves to see why... %1%").arg(int(done * 100)));
}

void PlanPanel::show_plan(const GamePlan& plan, const Commentary* explanation) {
    using Part = Commentary::Part;
    const Commentary why = explanation ? *explanation : Commentary();
    clear();
    const QString us = plan.side == WHITE ? "White" : "Black", them = plan.side == WHITE ? "Black" : "White";
    add_text(QString::fromStdString(plan_headline(plan)), "planHeadline");
    if (plan.over) { rows->addStretch(); settle(); return; }
    if (!plan.reply.is_null())
        add_text(QString("It's %1's turn, so this is the plan after the best move, %2.").arg(them, QString::fromStdString(plan.replyText)), "muted");

    // Who has what.
    const auto side_of = [](const Part& p) { return p.kind == Part::FOR_WHITE ? QString("White") : QString("Black"); };
    const auto add_sides = [&](const std::vector<Part>& list) {
        for (const Part& p : list) {
            if (p.kind == Part::BALANCE) add_text(QString::fromStdString(p.text), "planBalance");
            else add_row(side_of(p), QString::fromStdString(p.text), p.squares, {}, 58);
        }
    };
    if (!why.position.empty()) add_heading("What each side has");
    add_sides(why.position);

    if (!plan.tactic.empty()) {
        add_heading("There's a tactic now");
        const std::vector<Move> own = own_moves(plan.tacticLine);
        add_part(QString::fromStdString(plan.tactic.sentence(us.toStdString())), squares_of(own), own);
    }
    // What the best move is for. A threat that has a name is told by that.
    const QString move = QString::fromStdString(line_to_san(plan.start, {plan.line[0]}));
    const bool threat = !plan.threat.empty();
    bool first = true;
    for (const Part& p : why.reasons) {
        if (threat && (p.kind == Part::URGENT || p.kind == Part::WANTS)) continue;
        if (first) add_heading(QString("Why %1?").arg(move));
        first = false;
        add_part(QString::fromStdString(p.text), p.squares, p.line);
    }
    if (!explanation) {
        add_heading(QString("Why %1?").arg(move));
        add_text("", "planBalance");
        explaining = qobject_cast<QLabel*>(rows->itemAt(rows->count() - 1)->widget());
        show_explaining(0);
    }
    if (threat) {
        add_heading(QString("Watch out: what %1 would do if you passed").arg(them));
        const std::vector<Move> own = own_moves(plan.threatLine);
        add_part(QString::fromStdString(plan.threat.sentence(them.toStdString())), squares_of(own), own);
    }
    if (!why.instead.empty()) add_heading("Why not something else?");
    for (const Part& p : why.instead) add_part(QString::fromStdString(p.text), p.squares, p.line);

    // The line: all of it to click through, and then move by move.
    add_heading("How it could go");
    std::vector<Move> line = plan.line;
    Board from = plan.start;
    if (!plan.reply.is_null()) {
        line.insert(line.begin(), plan.reply);
        from.undo_move();
    }
    auto* moves = new LineLabel(4);
    moves->setObjectName("line");
    moves->setText(QString::fromStdString(line_to_san(from, line)));
    moves->clicked = [this, line](int count) { Q_EMIT line_clicked(line, count); };
    rows->addWidget(moves);
    moves->show();
    for (const Commentary::Step& s : why.steps)
        if (&s != &why.steps[0] && !s.does.empty())  // (what the first one does was told above)
            add_row(QString::fromStdString(s.name), QString::fromStdString(s.does), square_bb(s.move.to()), {s.move}, 84);
    if (!why.outcome.empty()) add_heading("What has changed by then");
    for (const Part& p : why.outcome) add_part(QString::fromStdString(p.text), p.squares, {});

    if (!why.plans.empty()) add_heading("What both sides are after, whatever comes first");
    for (const Part& p : why.plans) add_part(QString::fromStdString(p.text), p.squares, p.line);

    // The longer plan: first what the best move has to do with, then the
    // others in two groups, as sure as they were measured to be (see choose_ideas).
    if (plan.purpose >= 0) {
        add_heading(QString(plan.purposeNow ? "The bigger idea behind %1" : "What %1 prepares").arg(move));
        add_card(plan, plan.purpose);
    }
    for (const bool likely : {true, false}) {
        first = true;
        for (int i = 0; i < int(plan.ideas.size()); ++i) {
            if (i == plan.purpose || (plan.ideas[i].weight >= IDEA_LIKELY) != likely) continue;
            if (first) add_heading(!likely ? "May come up too" : plan.purpose >= 0 ? "Also part of the plan" : "What to aim for");
            first = false;
            add_card(plan, i);
        }
    }

    // What is weak on the board. The pawns are facts, so also those that
    // nobody goes for are listed, but not too many.
    int quiet = 0;
    first = true;
    for (const Weakness& w : plan.weaknesses) {
        if (w.weight < WEAKNESS_LIKELY && ++quiet > 2) continue;
        if (first) add_heading("Weak points");
        first = false;
        add_part(QString::fromStdString(w.text), square_bb(w.square), {});
    }
    rows->addStretch();
    show_worths(plan);
}
