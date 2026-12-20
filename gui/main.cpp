#include <QApplication>

#include "bitboard.h"
#include "main_window.h"

// Where the app starts (the engine has its own main, in src/main.cpp).
int main(int argc, char* argv[]) {
    init_attack_tables();  // must run before anything uses the attack tables

    QApplication app(argc, argv);
    // Under these names QSettings remembers what the user has chosen.
    app.setOrganizationName("HeartySoup");
    app.setApplicationName("Chess analysis");

    // The engine is a separate program, in the same folder as this one. (Qt
    // adds the ".exe" on Windows by itself.)
    MainWindow window(QCoreApplication::applicationDirPath() + "/engine");
    window.show();

    // The event loop: waits for something to happen (a click, a key, a
    // resize), calls the code for it, and waits again. It returns when the
    // window is closed.
    return app.exec();
}
