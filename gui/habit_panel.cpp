#include "habit_panel.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>

#include "cards.h"

HabitPanel::HabitPanel() {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 12, 0, 0);
    column->setSpacing(8);
    auto* top = new QHBoxLayout;
    playerBox = new QComboBox;
    playerBox->setObjectName("habitPlayer");
    playerBox->setToolTip("Whose habits?");
    studyButton = new QPushButton;
    studyButton->setObjectName("study");
    top->addWidget(playerBox, 1);
    top->addWidget(studyButton);
    column->addLayout(top);
    status = new QLabel;
    status->setObjectName("habitStatus");
    status->setWordWrap(true);
    column->addWidget(status);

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

    connect(playerBox, &QComboBox::currentIndexChanged, this, &HabitPanel::player_changed);
    connect(studyButton, &QPushButton::clicked, this, &HabitPanel::study_wanted);
    show_waiting(0);
}

void HabitPanel::set_players(const QStringList& players) {
    const QString before = player();
    {
        const QSignalBlocker quiet(playerBox);
        playerBox->clear();
        playerBox->addItems(players);
        playerBox->setCurrentIndex(std::max(0, int(players.indexOf(before))));
        playerBox->setVisible(!players.isEmpty());
    }
    Q_EMIT player_changed();  // also if it's the same: there are other games now
}

QString HabitPanel::player() const { return playerBox->currentText(); }

void HabitPanel::show_waiting(int games) {
    studyButton->setText(games ? QString("Study %1 game%2").arg(games).arg(games == 1 ? "" : "s") : QString("Study games"));
    studyButton->setEnabled(games > 0);
    playerBox->setEnabled(true);
}

void HabitPanel::show_working(int done, int of, int minutesLeft) {
    studyButton->setText("Stop");
    studyButton->setEnabled(true);
    playerBox->setEnabled(false);
    show_status(QString("Studying: %1 of %2 games").arg(done).arg(of) +
                (minutesLeft ? QString(", about %1 minute%2 left.").arg(minutesLeft).arg(minutesLeft == 1 ? "" : "s") : QString(".")) +
                " You can go on using the app.");
}

void HabitPanel::show_status(const QString& text) {
    status->setText(text);
    status->setVisible(!text.isEmpty());
}

void HabitPanel::clear() {
    while (QLayoutItem* item = rows->takeAt(0)) {
        // Later, not now: this can be called from a click on one of them.
        if (QWidget* w = item->widget()) { w->hide(); w->deleteLater(); }
        delete item;
    }
    chosen = nullptr;
}

void HabitPanel::add_text(const QString& text, const char* name) {
    auto* label = new QLabel(text);
    label->setObjectName(name);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    rows->addWidget(label);
    label->show();
}

void HabitPanel::add_card(const HabitReport::Card& card) {
    auto* frame = new RowCard;
    frame->add_row("", QString::fromStdString(card.title), "cardSo");
    for (const auto& [word, text] : card.rows) frame->add_row(QString::fromStdString(word), QString::fromStdString(text), "cardRow");
    rows->addWidget(frame);
    frame->show();
    for (const HabitReport::Example& e : card.examples) {
        auto* part = new PartLabel(QString::fromStdString(e.text));
        part->setCursor(Qt::PointingHandCursor);
        part->setToolTip("Click to see it on the board");
        part->clicked = [this, part, game = e.game, ply = e.ply] {
            if (chosen) set_chosen(chosen, false);
            chosen = part;
            set_chosen(part, true);
            Q_EMIT example_clicked(game, ply);
        };
        // A little to the right, so one sees which card it belongs to.
        part->setContentsMargins(0, 0, 0, 0);
        part->setProperty("example", true);
        rows->addWidget(part);
        part->show();
    }
}

void HabitPanel::show_report(const HabitReport& report) {
    clear();
    if (!report.headline.empty()) add_text(QString::fromStdString(report.headline), report.cards.empty() ? "hint" : "planHeadline");
    for (const HabitReport::Card& card : report.cards) {
        if (!card.heading.empty()) add_text(QString::fromStdString(card.heading), "heading");
        add_card(card);
    }
    if (!report.note.empty()) add_text(QString::fromStdString(report.note), "muted");
    rows->addStretch();
    settle_parts(inside);
}
