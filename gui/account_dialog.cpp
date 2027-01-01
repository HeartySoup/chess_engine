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
#include <iterator>

namespace {
constexpr int COUNTS[] = { 20, 50, 100, 200 };  // how many games you can ask for

// The settings remember what was chosen: the site and the count by their place
// in the lists, and a name for each site, as you may be called differently on each.
int saved_site(const QSettings& settings) { return std::clamp(settings.value("account/site", 0).toInt(), 0, 1); }
int saved_count(const QSettings& settings) { return std::clamp(settings.value("account/count", 1).toInt(), 0, int(std::size(COUNTS)) - 1); }
QString name_key(int site) { return QString("account/name%1").arg(site); }
Site site_at(int index) { return index == 0 ? Site::CHESS_COM : Site::LICHESS; }
}  // namespace

std::optional<AccountChoice> last_account() {
    const QSettings settings;
    const int site = saved_site(settings);
    const AccountChoice choice{ site_at(site), settings.value(name_key(site)).toString(), COUNTS[saved_count(settings)] };
    if (!valid_account_name(choice.name)) return std::nullopt;
    return choice;
}

std::optional<AccountChoice> ask_for_account(QWidget* parent) {
    QDialog dialog(parent);
    dialog.setWindowTitle("Games from an account");

    auto* site = new QComboBox;
    site->addItems({ site_name(Site::CHESS_COM), site_name(Site::LICHESS) });
    auto* name = new QLineEdit;
    name->setPlaceholderText("Username");
    auto* count = new QComboBox;
    for (int n : COUNTS) count->addItem(QString("The last %1 games").arg(n), n);
    auto* note = new QLabel("Any player's games can be read; no password is needed.");
    note->setObjectName("muted");
    note->setWordWrap(true);

    QSettings settings;
    site->setCurrentIndex(saved_site(settings));
    name->setText(settings.value(name_key(site->currentIndex())).toString());
    count->setCurrentIndex(saved_count(settings));
    QObject::connect(site, &QComboBox::currentIndexChanged, &dialog, [&](int index) { name->setText(settings.value(name_key(index)).toString()); });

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
    choice.site = site_at(site->currentIndex());
    choice.name = name->text().trimmed();
    choice.count = count->currentData().toInt();
    settings.setValue("account/site", site->currentIndex());
    settings.setValue(name_key(site->currentIndex()), choice.name);
    settings.setValue("account/count", count->currentIndex());
    return choice;
}
