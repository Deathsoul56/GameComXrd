#pragma once

#include "AppSettings.h"

#include <QString>

namespace AppPaths {

QString dataRoot();
// Where the user chose to keep each kind of file (Settings > Files). Set at startup and when the settings change.
void setFiles(const AppSettings& settings);

// `romDir` is the folder of the game being opened, for the "ROM folder" choice. Everything else goes in a folder per
// kind of file, next to the executable by default, with a "Game.com" folder inside so a second console would not clash.
QString savesDir(const QString& romDir);
// Created when a state is written, not here.
QString statesDir(const QString& romDir);
QString screenshotsDir(const QString& romDir);
// The BIOS folder: "bios" next to the executable unless a custom folder was chosen.
QString biosDir();
// Where boot.rom is expected.
QString biosPath();
// The states that let games start after the BIOS animation (Settings > General > Skip the BIOS start-up animation).
QString bootCacheDir();
QString configDir();
QString settingsPath();
QString inputConfigPath();
// Play time, last played and the scan cache of the library.
QString libraryPath();

}
