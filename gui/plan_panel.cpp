#include "plan_panel.h"

#include <algorithm>
#include <cmath>

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QTextDocument>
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

    explicit RecapPart(const Recap::Part& part) : PartLabel("") {
        const bool row = !part.name.empty();
        if (row) setObjectName("planLink"), setProperty("good", part.good);
        setTextFormat(Qt::RichText);
        setIndent(0);  // or Qt adds one, because of the border
        setText((row ? "<b>" + QString::fromStdString(part.name).toHtmlEscaped().replace(" (", "</b> (") + (part.name.find(" (") == std::string::npos ? "</b>" : "") + (part.text.empty() ? QString() : part.leads ? QString::fromUtf8(" \u2192 ") : QString(": ")) : QString()) + moves_in_bold(part.text));
    }

    // Qt takes the room at the sides off twice, and then leaves an empty row.
    int heightForWidth(int width) const override {
        ensurePolished();
        QTextDocument words;
        words.setDefaultFont(font());
        words.setDocumentMargin(0);
        words.setHtml(text());
        const QSize sides = size() - contentsRect().size();
        words.setTextWidth(std::max(1, width - sides.width()));
        return int(std::ceil(words.size().height())) + sides.height();
    }

    // "**19... Nxe3** trades": what stands between two stars becomes bold. A
    // number stays with its move, also at the end of a row.
    static QString moves_in_bold(const std::string& text) {
        QString html;
        const QStringList pieces = QString::fromStdString(text).split("**");
        for (int i = 0; i < pieces.size(); ++i) {
            const QString piece = pieces[i].toHtmlEscaped();
            html += i % 2 ? "<b>" + QString(piece).replace(". ", ".&nbsp;") + "</b>" : piece;
        }
        return html;
    }

protected:
    void enterEvent(QEnterEvent*) override { if (pointed) pointed(true); }
    void leaveEvent(QEvent*) override { if (pointed) pointed(false); }
};

// Holds a few rows: the best move, or anything that needs room at its sides.
QVBoxLayout* rows_in(QWidget* box, int side, int above) {
    auto* rows = new QVBoxLayout(box);
    rows->setContentsMargins(side, above, side, above);
    rows->setSpacing(2);
    return rows;
}
constexpr int GAP = 8;  // between two sections

}  // namespace

PlanPanel::PlanPanel() {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 8, 0, 0);
    column->setSpacing(8);
    auto* buttons = new QHBoxLayout;
    sideDot = new QLabel;
    sideDot->setObjectName("planDot");
    sideDot->setFixedSize(16, 16);
    buttons->addWidget(sideDot);
    sideLabel = new QLabel;
    sideLabel->setObjectName("planSide");
    sideLabel->setToolTip("The plan is always for the side to move.");
    set_side(WHITE);
    buttons->addWidget(sideLabel, 1);
    auto* findButton = new QPushButton("Find the plan");
    findButton->setToolTip("What should the side to move do here, and why? (P)");
    connect(findButton, &QPushButton::clicked, this, &PlanPanel::plan_wanted);
    findButton->setObjectName("planFind");
    buttons->addWidget(findButton);
    labelsButton = new QPushButton("Labels");
    labelsButton->setObjectName("labels");
    labelsButton->setCheckable(true);
    labelsButton->setChecked(true);
    labelsButton->setToolTip("Signs on the pieces: what's pinned, misplaced, a target... Point at a piece to read what it means.");
    connect(labelsButton, &QPushButton::toggled, this, &PlanPanel::labels_wanted);
    labelsButton->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);  // the plan is the main thing
    buttons->addWidget(labelsButton);
    column->addLayout(buttons);

    inside = new QWidget;
    inside->setObjectName("planInside");
    rows = new QVBoxLayout(inside);
    rows->setContentsMargins(0, 0, 6, 0);
    rows->setSpacing(2);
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
    sideDot->setProperty("side", side == WHITE ? "white" : "black");
    sideDot->style()->unpolish(sideDot);  // the style sheet looks at it again
    sideDot->style()->polish(sideDot);
}

void PlanPanel::clear() {
    while (QLayoutItem* item = rows->takeAt(0)) {
        // Later, not now: this can be called from a click on one of them.
        if (QWidget* w = item->widget()) {
            for (QWidget* part : w->findChildren<QWidget*>()) part->hide();
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    into = rows;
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
    show_message("What is going on here? Explains the position like a recap, in the order to think in a game. First look at what's on the board, then ask what the other side wants, and only then choose a move.\n\nThe signs on the board say what stands out already. Point at any piece to see what's known about it.");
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
    label->setIndent(0);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    into->addWidget(label);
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
    auto* label = new RecapPart(part);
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
    into->addWidget(label);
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
    // Always in the same size: rather a part less than smaller letters.
    fill(recap);
    while (isVisible() && !fits() && shorten(recap)) fill(recap);
    // The moves go early. If something longer went after them, there may be room again.
    if (isVisible() && fits() && recap.line.empty() && !shown.line.empty()) {
        recap.line = shown.line;
        fill(recap);
        if (!fits()) recap.line.clear(), fill(recap);
    }
    // The same for what the move does with what is there: a longer row may have
    // gone after it. (Not if it's about something that isn't on the list any more.)
    if (isVisible() && fits()) for (std::size_t i = 0; i < shown.parts.size(); ++i) {
        const Recap::Part& part = shown.parts[i];
        const auto in = [](const Recap& r, const Recap::Part& p) { return std::any_of(r.parts.begin(), r.parts.end(), [&](const Recap::Part& q) { return q.kind == p.kind && q.name == p.name && q.text == p.text; }); };
        if (part.kind != Recap::Part::USE || in(recap, part)) continue;
        if (std::any_of(shown.parts.begin(), shown.parts.end(), [&](const Recap::Part& q) { return (q.kind == Recap::Part::NOTICE || q.kind == Recap::Part::LINK) && q.name.substr(0, q.name.find(" (")) == part.name && !in(recap, q); })) continue;
        Recap more = recap;
        // Its place: after the last one of those before it that is still there.
        std::size_t place = 0;
        for (std::size_t k = 0; k < more.parts.size(); ++k)
            for (std::size_t before = 0; before < i; ++before)
                if (shown.parts[before].kind == more.parts[k].kind && shown.parts[before].name == more.parts[k].name && shown.parts[before].text == more.parts[k].text) place = k + 1;
        more.parts.insert(more.parts.begin() + std::ptrdiff_t(place), part);
        fill(more);
        if (fits()) recap = more; else fill(recap);
    }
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
    // only then choose a move. So the move isn't given away before its turn. It
    // has the only card, so the eye finds it all the same.
    const auto& all = recap.parts;
    using P = Recap::Part;
    const QString line = QString::fromStdString(Recap::GOES_ON);
    QString above;
    const auto new_section = [&] {
        into = rows;
        if (rows->count()) rows->addSpacing(GAP);
    };
    const auto head = [&](const P& part) {
        const QString heading = QString::fromStdString(part.heading);
        if (heading == above) return;
        above = heading;
        new_section();
        if (part.kind != P::MOVE) return add_text(heading, "planHeading");
        auto* card = new QFrame;
        card->setObjectName("planBest");
        rows->addWidget(card);
        card->show();
        into = rows_in(card, 0, 5);
        add_text(QString::fromStdString(recap.title), "planHeadline");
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
        new_section();
        add_text("", "planBalance");
        planningLabel = qobject_cast<QLabel*>(rows->itemAt(rows->count() - 1)->widget());
        show_planning(0);
    }
    if (next || !recap.line.empty()) new_section(), add_text(line, "planHeading");
    if (next) add_part(*next);
    if (!recap.line.empty()) {
        auto* moves = new LineLabel(2);
        moves->setObjectName("line");
        // (Five moves of each side: nobody sees further than that anyway.)
        const std::vector<Move> soon(recap.line.begin(), recap.line.begin() + std::min<std::size_t>(recap.line.size(), 10));
        moves->setText(QString::fromStdString(line_to_san(recap.start, soon)));
        moves->setToolTip("The engine's line. Click a move to play up to it.");
        moves->clicked = [this, line = recap.line](int count) { Q_EMIT line_clicked(line, count); };
        auto* box = new QWidget;  // so that it starts where the texts do
        rows_in(box, 8, 0)->addWidget(moves);
        rows->addWidget(box);
        box->show();
    }
    into = rows;
    rows->addStretch();
    settle_parts(inside);
}
