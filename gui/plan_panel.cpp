#include "plan_panel.h"

#include <algorithm>

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

#include "cards.h"
#include "line_label.h"
#include "notation.h"
#include "style.h"

namespace {

// A paragraph, or a row: what is on the board, an arrow, and what to do about it.
class RecapPart : public PartLabel {
public:
    std::function<void(bool)> pointed;

    RecapPart(const Recap::Part& part, double points) : PartLabel("") {
        const bool row = !part.name.empty();
        if (row) setObjectName("planLink"), setProperty("good", part.good);
        setTextFormat(Qt::RichText);
        QFont big = font();
        big.setPointSizeF(points);
        setFont(big);
        setStyleSheet(QString("font-size: %1pt;").arg(points));  // (a style sheet goes before the font)
        setText((row ? "<b>" + QString::fromStdString(part.name).toHtmlEscaped().replace(" (", "</b> (") + (part.name.find(" (") == std::string::npos ? "</b>" : "") + (part.text.empty() ? QString() : QString::fromUtf8(" \u2192 ")) : QString()) + moves_in_bold(part.text));
    }

    // "**19... Nxe3** trades": what stands between two stars becomes bold, and
    // isn't broken in the middle.
    static QString moves_in_bold(const std::string& text) {
        QString html;
        const QStringList pieces = QString::fromStdString(text).split("**");
        for (int i = 0; i < pieces.size(); ++i) {
            const QString piece = pieces[i].toHtmlEscaped();
            html += i % 2 ? "<b>" + QString(piece).replace(" ", "&nbsp;") + "</b>" : piece;
        }
        return html;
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
    findButton->setToolTip("What should the side to move do here, and why? (P)");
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
    rows->setSpacing(4);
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
    content.clear();
    planningLabel = nullptr;
    filled = false;
    if (chosen >= 0) Q_EMIT marks_wanted(0, {});
    chosen = -1;
}

void PlanPanel::show_message(const QString& text) {
    clear();
    add_text(text, "hint");
    rows->addStretch();
    settle_parts(inside);
}

void PlanPanel::show_hint() {
    show_message("What is going on here? Explains the position like a recap: step by step, in the order to think in a game. First look at what's on the board, then ask what the other side wants, and only then choose a move.\n\nThe signs on the board say what stands out already. Point at any piece to see what's known about it.");
}

void PlanPanel::show_progress(double done) {
    show_message(QString("Thinking it through... %1%").arg(int(done * 100)));
}

void PlanPanel::show_planning(double done) {
    if (planningLabel) planningLabel->setText(QString("Working out the longer plan... %1%").arg(int(done * 100)));
}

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
    if (chosen >= 0) Q_EMIT marks_wanted(content[chosen].squares, content[chosen].moves);
    else Q_EMIT marks_wanted(0, {});
}

void PlanPanel::add_part(const Recap::Part& part) {
    auto* label = new RecapPart(part, textSize);
    if (part.squares || !part.moves.empty()) {
        const int index = int(parts.size());
        parts.push_back(label);
        content.push_back(part);
        label->setCursor(Qt::PointingHandCursor);
        label->pointed = [this, part](bool on) {
            if (on) Q_EMIT marks_wanted(part.squares, part.moves);
            else mark_chosen();
        };
        label->clicked = [this, index] {
            const int before = chosen;
            if (before >= 0) set_chosen(parts[before], false);
            chosen = before == index ? -1 : index;  // a second click takes it away again
            if (chosen >= 0) set_chosen(parts[index], true);
            mark_chosen();
        };
    }
    rows->addWidget(label);
    label->show();
}

void PlanPanel::show_recap(const Recap& recap, bool planning, const QString& above) {
    // The same again (something else got ready): leave what is chosen alone.
    const auto text = [](const Recap& r) { std::string all = r.title; for (const Recap::Part& p : r.parts) all += "|" + p.name + p.text; return all; };
    if (filled && waiting == planning && note == above && text(shown) == text(recap)) return;
    shown = recap;
    waiting = planning;
    note = above;
    fit();
}

bool PlanPanel::fits() const {
    const int width = inside->width();
    const int needs = rows->hasHeightForWidth() ? rows->heightForWidth(width) : rows->sizeHint().height();
    return needs <= scroll->viewport()->height();
}

void PlanPanel::fit() {
    if (layout()) layout()->activate();  // the room there is now, and not the one before a tab was changed
    Recap recap = shown;
    // As big as there's room for, before anything is left out.
    for (const double size : {12.0, 11.0, 10.0}) {
        textSize = size;
        fill(recap);
        if (!isVisible() || fits()) break;
    }
    while (isVisible() && !fits() && shorten(recap)) fill(recap);
    filled = true;
}

void PlanPanel::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (filled && event->size() != event->oldSize()) fit();
}
void PlanPanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (filled) fit();
    // What's around it may still move when a tab is changed.
    QTimer::singleShot(0, this, [this] { if (filled && isVisible() && !fits()) fit(); });
}

void PlanPanel::fill(const Recap& recap) {
    clear();
    // In the order in which to think: look at the board, ask what they want, and
    // only then choose a move. So these three have a number, and the move isn't
    // given away before its turn.
    const auto& all = recap.parts;
    const QString line = QString::fromStdString(Recap::GOES_ON);
    QString above;
    int step = 0;
    const auto steps = [&](const QString& heading) { return QString("Step %1 \u00B7 %2").arg(++step).arg(heading); };
    const auto head = [&](const Recap::Part& part) {
        const QString heading = QString::fromStdString(part.heading);
        if (heading == above) return;
        above = heading;
        using P = Recap::Part;
        if (part.kind == P::MOVE) add_text(steps(QString::fromStdString(recap.title)), "planHeadline");
        else if (part.kind == P::STAND || part.kind == P::NOTICE || part.kind == P::LINK || part.kind == P::THREAT || part.kind == P::WISH) add_text(steps(heading), "heading");
        else add_text(heading, "heading");
    };
    if (!note.isEmpty()) add_text(note, "planNote");
    // Nothing but a title: the game is over.
    if (std::none_of(all.begin(), all.end(), [](const Recap::Part& p) { return p.kind == Recap::Part::MOVE; })) add_text(QString::fromStdString(recap.title), "planHeadline");
    // The next moves come last, together with the line to click through.
    const Recap::Part* next = nullptr;
    for (const Recap::Part& part : all) {
        if (part.kind == Recap::Part::NEXT) { next = &part; continue; }
        head(part);
        if (part.kind == Recap::Part::STAND) add_text(QString::fromStdString(part.text), "planKind");
        else add_part(part);
    }
    if (waiting) {
        add_text("", "planBalance");
        planningLabel = qobject_cast<QLabel*>(rows->itemAt(rows->count() - 1)->widget());
        show_planning(0);
    }
    if (next || !recap.line.empty()) add_text(line, "heading");
    if (next) add_part(*next);
    if (!recap.line.empty()) {
        auto* moves = new LineLabel(2);
        moves->setObjectName("line");
        // (Five moves of each side: nobody sees further than that anyway.)
        const std::vector<Move> soon(recap.line.begin(), recap.line.begin() + std::min<std::size_t>(recap.line.size(), 10));
        moves->setText(QString::fromStdString(line_to_san(recap.start, soon)));
        moves->setToolTip("The engine's line. Click a move to play up to it.");
        moves->clicked = [this, line = recap.line](int count) { Q_EMIT line_clicked(line, count); };
        rows->addWidget(moves);
        moves->show();
    }
    rows->addStretch();
    settle_parts(inside);
}
