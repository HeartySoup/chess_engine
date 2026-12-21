#include "account_dialog.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>

#include <algorithm>

std::optional<AccountChoice> ask_for_account(QWidget* parent) {
    QDialog dialog(parent);
    dialog.setWindowTitle("Games from an account");

    auto* site = new QComboBox;
    site->addItems({ site_name(Site::CHESS_COM), site_name(Site::LICHESS) });
    auto* name = new QLineEdit;
    name->setPlaceholderText("Username");
    auto* count = new QComboBox;
    const int COUNTS[] = { 20, 50, 100, 200 };
    for (int n : COUNTS) count->addItem(QString("The last %1 games").arg(n), n);
    auto* note = new QLabel("Any player's games can be read; no password is needed.");
    note->setObjectName("muted");
    note->setWordWrap(true);

    // A name for each site: you may be called differently on each.
    QSettings settings;
    site->setCurrentIndex(std::clamp(settings.value("account/site", 0).toInt(), 0, 1));
    const auto nameKey = [&] { return QString("account/name%1").arg(site->currentIndex()); };
    name->setText(settings.value(nameKey()).toString());
    count->setCurrentIndex(std::clamp(settings.value("account/count", 1).toInt(), 0, count->count() - 1));
    QObject::connect(site, &QComboBox::currentIndexChanged, &dialog, [&] { name->setText(settings.value(nameKey()).toString()); });

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QPushButton* load = buttons->button(QDialogButtonBox::Ok);
    load->setText("Load games");
    // Only a name the sites could have.
    const auto check = [&] { load->setEnabled(valid_account_name(name->text().trimmed())); };
    QObject::connect(name, &QLineEdit::textChanged, &dialog, check);
    check();
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    auto* form = new QFormLayout(&dialog);
    form->addRow("Site", site);
    form->addRow("Player", name);
    form->addRow("How many", count);
    form->addRow(note);
    form->addRow(buttons);
    dialog.setMinimumWidth(380);

    if (dialog.exec() != QDialog::Accepted) return std::nullopt;
    AccountChoice choice;
    choice.site = site->currentIndex() == 0 ? Site::CHESS_COM : Site::LICHESS;
    choice.name = name->text().trimmed();
    choice.count = count->currentData().toInt();
    settings.setValue("account/site", site->currentIndex());
    settings.setValue(nameKey(), choice.name);
    settings.setValue("account/count", count->currentIndex());
    return choice;
}
