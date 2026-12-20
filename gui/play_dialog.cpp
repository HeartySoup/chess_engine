#include "play_dialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QPushButton>
#include <QRandomGenerator>
#include <QSettings>

#include <algorithm>

#include "levels.h"

std::optional<GameChoice> ask_for_game(QWidget* parent, bool canStartHere) {
    QDialog dialog(parent);
    dialog.setWindowTitle("Play against the engine");

    auto* side = new QComboBox;
    side->addItems({ "White", "Black", "Either, by chance" });
    auto* opponent = new QComboBox;
    for (const Level& level : levels()) opponent->addItem(level.name);
    auto* fromHere = new QCheckBox("Start from the position on the board");
    fromHere->setEnabled(canStartHere);

    QSettings settings;
    side->setCurrentIndex(std::clamp(settings.value("play/side", 0).toInt(), 0, side->count() - 1));
    opponent->setCurrentIndex(std::clamp(settings.value("play/level", 1).toInt(), 0, opponent->count() - 1));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("Play");
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    auto* form = new QFormLayout(&dialog);  // a name on the left, its box on the right
    form->addRow("You play", side);
    form->addRow("Opponent", opponent);
    form->addRow(fromHere);
    form->addRow(buttons);

    // exec shows the window and waits here until it's closed. (The main
    // window keeps drawing itself meanwhile: exec has an event loop too.)
    if (dialog.exec() != QDialog::Accepted) return std::nullopt;
    settings.setValue("play/side", side->currentIndex());
    settings.setValue("play/level", opponent->currentIndex());

    GameChoice choice;
    const int chance = QRandomGenerator::global()->bounded(2);
    choice.you = (side->currentIndex() == 2 ? chance : side->currentIndex()) == 0 ? WHITE : BLACK;
    choice.level = opponent->currentIndex();
    choice.fromHere = fromHere->isChecked();
    return choice;
}
