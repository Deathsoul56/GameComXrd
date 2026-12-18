#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QIcon>
#include <QMessageBox>

#include "AppPaths.h"
#include "MainWindow.h"

#ifdef Q_OS_WIN
#include <windows.h>

// The exe is a GUI program with no console of its own. Started from a terminal, it borrows that terminal so
// --stats can print there; redirected output (a file or a pipe) is left alone.
static void attachParentConsole()
{
    if (GetStdHandle(STD_ERROR_HANDLE) || !AttachConsole(ATTACH_PARENT_PROCESS))
        return;
    FILE* stream = nullptr;
    freopen_s(&stream, "CONOUT$", "w", stderr);
    freopen_s(&stream, "CONOUT$", "w", stdout);
}
#endif

int main(int argc, char* argv[])
{
#ifdef Q_OS_WIN
    attachParentConsole();
#endif
    QApplication app(argc, argv);
    QApplication::setOrganizationName("GameComXrd");
    QApplication::setApplicationName("GameComXrd");
    QApplication::setApplicationVersion(GAMECOMXRD_VERSION);
    // Without this the taskbar button and the title bars fall back to a generic icon.
    QApplication::setWindowIcon(QIcon(":/app/icon.png"));

    QCommandLineParser parser;
    parser.addHelpOption();
    QCommandLineOption statsOption("stats", "Log frames per second and audio buffer health to stderr.");
    parser.addOption(statsOption);
    QCommandLineOption captureOption("test-capture", "Test aid: save the picture to this PNG after --test-ms milliseconds and quit.", "png");
    parser.addOption(captureOption);
    QCommandLineOption captureMs("test-ms", "Milliseconds before --test-capture.", "ms", "8000");
    parser.addOption(captureMs);
    QCommandLineOption statesOption("test-states", "Test aid: save/load a state after this many milliseconds.", "ms");
    parser.addOption(statesOption);
    QCommandLineOption ffOption("test-ff", "Test aid: measure frames per second normal and with fast-forward over this many milliseconds each.", "ms");
    parser.addOption(ffOption);
    parser.addPositionalArgument("game", "Game to open on startup.", "[game]");
    parser.process(app);

    MainWindow window;
    window.show();
    if (parser.isSet(statsOption))
        window.enableStats();
    if (!parser.positionalArguments().isEmpty() && window.biosReady())
        window.openGame(QFileInfo(parser.positionalArguments().first()).absoluteFilePath());

    if (parser.isSet(ffOption))
        window.runFastForwardCheck(parser.value(ffOption).toInt());
    if (parser.isSet(statesOption))
        window.runStateCycle(parser.value(statesOption).toInt());
    if (parser.isSet(captureOption))
        window.captureAndQuit(parser.value(captureOption), parser.value(captureMs).toInt());

    return app.exec();
}
