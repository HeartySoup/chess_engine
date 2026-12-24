#include "plan_panel.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QVBoxLayout>

#include "line_label.h"
#include "notation.h"
#include "purpose.h"

namespace {

// A text that can be clicked. The style sheet (#planPart) gives it a
// background, and another one while it's the chosen one.
class PartLabel : public QLabel {
public:
    std::function<void()> clicked;

    explicit PartLabel(const QString& text) : QLabel(text) {
        setObjectName("planPart");
        setWordWrap(true);
        setTextFormat(Qt::PlainText);
    }

protected:
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && clicked) clicked();
    }
};

// An idea, in a few rows with a small word in front of each. Clicks on
// the labels inside come through to the card, as labels don't use them.
class IdeaCard : public QFrame {
public:
    std::function<void()> clicked;

    IdeaCard() {
        setObjectName("planPart");
        rows = new QGridLayout(this);
        rows->setContentsMargins(9, 7, 9, 7);
        rows->setHorizontalSpacing(8);
        rows->setVerticalSpacing(4);
        rows->setColumnStretch(1, 1);
        rows->setColumnMinimumWidth(0, 58);  // so that the texts of all cards line up
    }
    QLabel* add_row(const char* word, const QString& text, const char* name) {
        auto* tag = new QLabel(word);
        tag->setObjectName("cardTag");
        auto* label = new QLabel(text);
        label->setObjectName(name);
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
        const int row = rows->rowCount();
        rows->addWidget(tag, row, 0, Qt::AlignTop);
        rows->addWidget(label, row, 1);
        return label;
    }

protected:
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && clicked) clicked();
    }

private:
    QGridLayout* rows;
};

void set_chosen(QWidget* part, bool chosen) {
    part->setProperty("chosen", chosen);
    part->style()->unpolish(part);  // the style sheet looks at it again
    part->style()->polish(part);
}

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

    auto* inside = new QWidget;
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
    if (chosen >= 0) Q_EMIT marks_wanted(0, {});
    chosen = -1;
}

void PlanPanel::show_message(const QString& text) {
    clear();
    add_text(text, "hint");
    rows->addStretch();
}

void PlanPanel::show_hint() {
    show_message("What to aim for in this position, for either side: the tactics, the threats, and the ideas behind the best moves.");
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
}

void PlanPanel::add_part(const QString& text, Bitboard squares, const std::vector<Move>& moves) {
    auto* part = new PartLabel(text);
    make_clickable(part, part->clicked, squares, moves);
}

void PlanPanel::add_card(const GamePlan& plan, int index) {
    const Idea& idea = plan.ideas[index];
    auto* card = new IdeaCard;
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
}

void PlanPanel::show_plan(const GamePlan& plan) {
    clear();
    const QString us = plan.side == WHITE ? "White" : "Black", them = plan.side == WHITE ? "Black" : "White";
    add_text(QString::fromStdString(plan_headline(plan)), "planHeadline");
    if (plan.over) { rows->addStretch(); return; }
    if (!plan.reply.is_null())
        add_text(QString("It's %1's turn, so this is the plan after the best move, %2.").arg(them, QString::fromStdString(plan.replyText)), "muted");

    if (!plan.tactic.empty()) {
        add_heading("There's a tactic now");
        const std::vector<Move> own = own_moves(plan.tacticLine);
        add_part(QString::fromStdString(plan.tactic.sentence(us.toStdString())), squares_of(own), own);
    }
    if (!plan.threat.empty()) {
        add_heading(QString("Watch out: what %1 would do if you passed").arg(them));
        const std::vector<Move> own = own_moves(plan.threatLine);
        add_part(QString::fromStdString(plan.threat.sentence(them.toStdString())), squares_of(own), own);
    }
    // What the best move is for.
    if (plan.purpose >= 0) {
        const QString move = QString::fromStdString(line_to_san(plan.start, {plan.line[0]}));
        add_heading(QString(plan.purposeNow ? "The point of %1" : "What %1 prepares").arg(move));
        add_card(plan, plan.purpose);
    }
    // Two groups, as sure as they were measured to be (see choose_ideas).
    for (const bool likely : {true, false}) {
        bool first = true;
        for (int i = 0; i < int(plan.ideas.size()); ++i) {
            if (i == plan.purpose || (plan.ideas[i].weight >= IDEA_LIKELY) != likely) continue;
            if (first) add_heading(!likely ? "May come up too" : plan.purpose >= 0 ? "Also part of the plan" : "What to aim for");
            first = false;
            add_card(plan, i);
        }
    }
    if (plan.ideas.empty() && plan.tactic.empty())
        add_text("No idea stands out: the good moves lead to different kinds of games. The best line is below.", "muted");

    // What is weak on the board. The pawns are facts, so also those that
    // nobody goes for are listed, but not too many.
    int quiet = 0;
    bool first = true;
    for (const Weakness& w : plan.weaknesses) {
        if (w.weight < WEAKNESS_LIKELY && ++quiet > 2) continue;
        if (first) add_heading("Weak points");
        first = false;
        add_part(QString::fromStdString(w.text), square_bb(w.square), {});
    }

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

    QStringList gains;
    for (const auto& [name, cp] : plan.gains)
        if (cp >= 15 && gains.size() < 3) gains << QString("%1 +%2").arg(QString::fromStdString(name).toLower()).arg(cp / 100.0, 0, 'f', 2);
    if (!gains.isEmpty()) add_text(QString("What %1 gains by then, in pawns: %2.").arg(us, gains.join(", ")), "muted");
    rows->addStretch();
    show_worths(plan);
}
