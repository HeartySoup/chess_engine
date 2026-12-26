#include "plan_panel.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include "board_tags.h"
#include "cards.h"
#include "line_label.h"
#include "notation.h"
#include "plan_story.h"
#include "style.h"

namespace {

// "Pinned: knight on f6". Pointing at it shows it on the board, and what it means.
class LabelChip : public QLabel {
public:
    std::function<void(bool)> pointed;

    explicit LabelChip(const QString& text, bool good) : QLabel(text) {
        setObjectName("planChip");
        setProperty("good", good);
        setTextFormat(Qt::RichText);
        setWordWrap(true);
        setCursor(Qt::WhatsThisCursor);
    }

protected:
    void enterEvent(QEnterEvent*) override { if (pointed) pointed(true); }
    void leaveEvent(QEvent*) override { if (pointed) pointed(false); }
};

}  // namespace

PlanPanel::PlanPanel() {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 8, 0, 0);
    column->setSpacing(8);
    auto* buttons = new QHBoxLayout;
    sideLabel = new QLabel;
    sideLabel->setObjectName("planSide");
    sideLabel->setAlignment(Qt::AlignCenter);
    sideLabel->setToolTip("The plan is always for the side to move.");
    set_side(WHITE);
    buttons->addWidget(sideLabel, 1);
    auto* findButton = new QPushButton("Find the plan");
    findButton->setToolTip("What should the side to move try to do here? (P)");
    connect(findButton, &QPushButton::clicked, this, &PlanPanel::plan_wanted);
    buttons->addWidget(findButton, 1);
    labelsButton = new QPushButton("Labels");
    labelsButton->setObjectName("labels");
    labelsButton->setCheckable(true);
    labelsButton->setChecked(true);
    labelsButton->setToolTip("Signs on the pieces: what's pinned, poisoned, a target... Point at a piece to read what it means.");
    connect(labelsButton, &QPushButton::toggled, this, &PlanPanel::labels_wanted);
    labelsButton->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);  // the plan is the main thing
    buttons->addWidget(labelsButton);
    column->addLayout(buttons);

    inside = new QWidget;
    rows = new QVBoxLayout(inside);
    rows->setContentsMargins(0, 0, 6, 0);
    rows->setSpacing(5);
    scroll = new QScrollArea;
    scroll->setWidget(inside);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    column->addWidget(scroll, 1);
    show_hint();
}

void PlanPanel::set_side(Color side) {
    sideLabel->setText(side == WHITE ? "Plan for White" : "Plan for Black");
    set_chip(sideLabel, side == WHITE ? "white" : "black");
}

void PlanPanel::clear() {
    while (QLayoutItem* item = rows->takeAt(0)) {
        // Later, not now: this can be called from a click on one of them.
        if (QWidget* w = item->widget()) { w->hide(); w->deleteLater(); }
        delete item;
    }
    parts.clear();
    partMarks.clear();
    shownLabels.clear();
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
    show_message("Is there one strong move to find, or a longer plan? Shows what to aim for, and how the pieces work together for it.\n\nThe signs on the board say what stands out already. Point at any piece to see what's known about it.");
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

void PlanPanel::set_labels_on(bool on) {
    const QSignalBlocker quiet(labelsButton);
    labelsButton->setChecked(on);
}

void PlanPanel::mark_chosen() {
    if (chosen >= 0) Q_EMIT marks_wanted(partMarks[chosen].squares, partMarks[chosen].moves);
    else Q_EMIT marks_wanted(0, {});
}

// What stands on the board, one under the other, each with its answer.
void PlanPanel::add_labels(const GamePlan& plan, const PlanStory& story) {
    auto* box = new QWidget;
    auto* list = new QVBoxLayout(box);
    list->setContentsMargins(0, 0, 0, 0);
    list->setSpacing(3);
    // First what makes one side better, then what else stands out.
    for (const PlanStory::Asset& a : story.assets) {
        const auto text = [](const std::string& s) { return QString::fromStdString(s).toHtmlEscaped(); };
        auto* chip = new LabelChip("<b>" + text(a.name) + "</b>" + (a.answer ? QString::fromUtf8(" \u2192 ") : QString(": ")) + text(a.text), a.good);
        chip->setObjectName("planAsset");
        chip->setToolTip("<table width=\"330\"><tr><td><b>" + text(a.name) + "</b>" + (a.seen.empty() ? QString() : ": " + text(a.seen) + ".") +
            "<p style=\"margin-top:6px; margin-bottom:0\"><i>" + text(a.advice) + "</i></p></td></tr></table>");
        chip->pointed = [this, squares = a.squares, moves = a.moves](bool on) {
            if (on) Q_EMIT marks_wanted(squares, moves);
            else mark_chosen();
        };
        list->addWidget(chip);
    }
    for (std::size_t i = 0; i < story.labels.size(); ++i) {
        const BoardLabel& l = story.labels[i];
        const LabelLink& link = story.links[i];
        // The cause, an arrow, and what the plan does about it.
        const QString what = QString("<b>%1</b> %2").arg(label_name(l.kind), QString::fromStdString(label_piece(plan.start, l)));
        const QString then = link.text.empty() ? ": " + QString::fromStdString(l.here).toHtmlEscaped() : QString::fromUtf8(" \u2192 ") + QString::fromStdString(link.text).toHtmlEscaped();
        auto* chip = new LabelChip(what + then, l.good == plan.side);
        chip->setToolTip(label_tip(plan.start, l, link.text));
        // Pointing at it shows both: the squares, and the moves of the plan.
        std::vector<Move> moves = link.moves;
        if (moves.empty() && !l.moves.empty()) moves = {l.moves[0]};
        chip->pointed = [this, l, moves](bool on) {
            if (on) Q_EMIT marks_wanted(l.squares, moves);
            else mark_chosen();
        };
        list->addWidget(chip);
    }
    rows->addWidget(box);
    box->show();
}

void PlanPanel::make_clickable(QWidget* part, std::function<void()>& clicked, Bitboard squares, const std::vector<Move>& moves) {
    const int index = int(parts.size());
    parts.push_back(part);
    partMarks.push_back({squares, moves});
    part->setCursor(Qt::PointingHandCursor);
    part->setToolTip("Click to see it on the board");
    clicked = [this, index] {
        const int before = chosen;
        if (before >= 0) set_chosen(parts[before], false);
        chosen = before == index ? -1 : index;  // a second click takes it away again
        if (chosen >= 0) set_chosen(parts[index], true);
        mark_chosen();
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

void PlanPanel::show_plan(const GamePlan& plan, const Commentary* why, const BoardStudy* study, const BalanceStory* balance) {
    PlanStory story = tell_plan(plan, why, study, balance);
    fill(plan, story);
    // Too long? Then without what matters least, as long as there is such a thing.
    while (isVisible() && !fits() && shorten(story)) fill(plan, story);
}

bool PlanPanel::fits() const {
    const int width = inside->width();
    const int needs = rows->hasHeightForWidth() ? rows->heightForWidth(width) : rows->sizeHint().height();
    return needs <= scroll->viewport()->height();
}

void PlanPanel::fill(const GamePlan& plan, const PlanStory& story) {
    clear();
    shownLabels = story.labels;
    const bool puzzle = story.kind == PlanStory::PUZZLE;
    const QString score = QString::fromStdString(story.score);
    if (story.kind == PlanStory::OVER) { add_text(score, "planHeadline"); rows->addStretch(); settle(); return; }

    // What kind it is, and who is better.
    const QString first = QString(puzzle ? "Puzzle" : "Positional plan") + QString::fromUtf8(" \u00b7 ") + score;
    add_text(first, "planKind");
    if (!story.counted.empty()) rows->itemAt(rows->count() - 1)->widget()->setToolTip("Counted " + QString::fromStdString(story.counted) + ", when the exchange is over.");
    add_text(QString::fromStdString(story.title), "planHeadline");
    if (!story.meaning.empty()) {  // for whoever points at the title
        QWidget* title = rows->itemAt(rows->count() - 1)->widget();
        title->setToolTip("<table width=\"330\"><tr><td>" + QString::fromStdString(story.meaning).toHtmlEscaped().replace("\n", "<br><br>") + "</td></tr></table>");
        title->setCursor(Qt::WhatsThisCursor);
    }
    if (!story.because.text.empty()) add_part(QString::fromStdString(story.because.text), story.because.squares, story.because.moves);

    // What stands on the board already: in a puzzle that's part of what to notice.
    const auto add_board = [&] {
        add_labels(plan, story);
        if (!story.hidden.text.empty()) add_part(QString::fromStdString(story.hidden.text), story.hidden.squares, story.hidden.moves);
    };
    const bool together = puzzle && !story.sections.empty() && story.sections[0].heading == "What to notice";
    if ((!story.labels.empty() || !story.assets.empty()) && !together) {
        add_heading("What's on the board, and what to do about it");
        add_board();
    }
    for (const PlanStory::Section& section : story.sections) {
        add_heading(QString::fromStdString(section.heading));
        for (const PlanStory::Part& p : section.parts) {
            if (p.tag.empty()) add_part(QString::fromStdString(p.text), p.squares, p.moves);
            else add_row(QString::fromStdString(p.tag), QString::fromStdString(p.text), p.squares, p.moves, 74);
        }
        if (together && !story.labels.empty() && &section == &story.sections[0]) add_board();
    }
    if (story.waiting) {
        add_text("", "planBalance");
        explaining = qobject_cast<QLabel*>(rows->itemAt(rows->count() - 1)->widget());
        show_explaining(0);
    }

    // The line, to click through.
    const std::vector<Move> line = plan.line;
    add_heading(puzzle ? "The solution" : "How it could go");
    auto* moves = new LineLabel(3);
    moves->setObjectName("line");
    moves->setText(QString::fromStdString(line_to_san(plan.start, line)));
    moves->clicked = [this, line](int count) { Q_EMIT line_clicked(line, count); };
    rows->addWidget(moves);
    moves->show();
    rows->addStretch();
    settle();
}
