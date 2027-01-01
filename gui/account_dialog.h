#pragma once

#include <QString>

#include <optional>

#include "online.h"

class QWidget;

// Whose games to fetch, and how many.
struct AccountChoice {
    Site site = Site::CHESS_COM;
    QString name;
    int count = 50;
};

// Asks for it in a small window, starting with what was chosen last time.
// Nothing if the user changes their mind.
std::optional<AccountChoice> ask_for_account(QWidget* parent);

// What was chosen there last time, also if that was before the program was
// closed. Nothing if it never was.
std::optional<AccountChoice> last_account();
