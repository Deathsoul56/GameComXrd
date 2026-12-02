#include "AppPaths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>

namespace AppPaths {

namespace {

constexpr const char* kSystemFolder = "Game.com";

QString ensured(const QString& path)
{
    QDir().mkpath(path);
    return path;
}

bool canWriteIn(const QString& folder)
{
    QFile probe(QDir(folder).filePath(".gamecomxrd-write-test"));
    if (!probe.open(QIODevice::WriteOnly))
        return false;
    probe.close();
    probe.remove();
    return true;
}

AppSettings g_files; // only the folder choices are read

QString resolve(const FolderSetting& folder, const QString& subfolder, const QString& romDir)
{
    if (folder.location == FileLocation::RomFolder && !romDir.isEmpty())
        return romDir;
    if (folder.location == FileLocation::Custom && !folder.custom.isEmpty())
        return folder.custom + "/" + kSystemFolder;
    return dataRoot() + "/" + subfolder + "/" + kSystemFolder;
}

}

QString dataRoot()
{
    // Everything lives next to the executable so the folder can be moved or deleted as a unit (portable). When that
    // folder cannot be written to (Program Files, a read-only drive) the user profile takes its place.
    const QString overridePath = qEnvironmentVariable("GAMECOMXRD_DATA_DIR");
    if (!overridePath.isEmpty())
        return ensured(QDir(overridePath).absolutePath());
    static const QString root = [] {
        QString beside = QCoreApplication::applicationDirPath();
        if (canWriteIn(beside))
            return beside;
        const QString profile = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
        return profile.isEmpty() ? beside : profile + "/GameComXrd";
    }();
    return ensured(root);
}

void setFiles(const AppSettings& settings)
{
    g_files = settings;
}

QString savesDir(const QString& romDir)
{
    return ensured(resolve(g_files.sramFolder, "saves", romDir));
}

QString bootCacheDir()
{
    return dataRoot() + "/bootcache/" + kSystemFolder;
}

QString statesDir(const QString& romDir)
{
    return resolve(g_files.stateFolder, "states", romDir);
}

QString screenshotsDir(const QString& romDir)
{
    return resolve(g_files.screenshotFolder, "screenshots", romDir);
}

QString biosDir()
{
    if (g_files.biosFolder.location == FileLocation::Custom && !g_files.biosFolder.custom.isEmpty())
        return ensured(g_files.biosFolder.custom);
    return ensured(dataRoot() + "/bios");
}

QString biosPath()
{
    return biosDir() + "/boot.rom";
}

QString configDir()
{
    return ensured(dataRoot() + "/config");
}

QString settingsPath()
{
    return configDir() + "/settings.json";
}

QString inputConfigPath()
{
    return configDir() + "/input.json";
}

QString libraryPath()
{
    return configDir() + "/library.json";
}

}
