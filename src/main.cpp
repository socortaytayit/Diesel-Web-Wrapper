#include "app.h"
#include "util.h"

#include <QApplication>
#include <windows.h>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName(APP_NAME);
    app.setQuitOnLastWindowClosed(false);
    app.setWindowIcon(QIcon(":/icon.ico"));
    initLogging();

    if (!acquireSingleInstanceLock()) {
        if (!askRunningCopyToShow())
            MessageBoxW(nullptr, L"SOCOR Diesel Monitoring is already running.\n\nCheck your system tray \x2014 it's already open there.",
                        L"SOCOR Diesel Monitoring", MB_ICONINFORMATION);
        return 0;
    }
    logInfo("=== " + APP_NAME + " v" + APP_VERSION + " starting up ===");

    App diesel(QCoreApplication::applicationDirPath());
    if (!diesel.start())
        return 0;
    return app.exec();
}
