#pragma once

#include <QJsonObject>
#include <QMap>
#include <QString>
#include <QStringList>

#include "Shortcuts.h"
#include "SystemInfo.h"

// How the picture is fitted into the window.
enum class AspectMode {
    Native, // the proportions of the real LCD, 5:4
    FourThree,
    Square, // square pixels: the frame's own width to height
};

// The five-pen LCD palettes of the console (see GameComCore.h); Custom is the one the user edits.
enum class PaletteChoice { Kit, Greenish, Grayish, Custom };

enum class MessageMode { Onscreen, None };
enum class OsdCorner { BottomLeft, BottomRight, TopLeft, TopRight };

// How the emulation is paced. SoundSync waits on the audio queue; Timer follows the system clock; Unlimited runs flat out.
enum class SpeedMethod { SoundSync, Timer, Unlimited };

enum class FileLocation { DataFolder, RomFolder, Custom };

struct FolderSetting {
    FileLocation location = FileLocation::DataFolder;
    QString custom;
    bool operator==(const FolderSetting& other) const = default;
};

// Frontend settings (ADR-0013 of the original: video, audio and pacing belong to the frontend, not to the core).
struct AppSettings {
    static constexpr int kFileVersion = 1;
    static constexpr int kMaxVolume = 100;
    static constexpr int kCustomPaletteColors = 5;

    // General
    bool fullscreenOnOpen = false;
    bool pauseWhenUnfocused = true;
    bool backgroundGamepad = false;
    bool confirmSaveLoad = false;
    bool saveStateOnClose = false;
    bool skipBios = false; // starts games after the BIOS animation, from a state kept for each game
    int theme = 0;
    bool showFps = false;
    bool showIndicators = true;
    bool showPressedKeys = false;
    bool showTime = false;
    bool showRomInfo = true;
    int sramInterval = 30; // seconds between automatic saves of the console's memory; 0 saves only on close

    // Display
    AspectMode aspect = AspectMode::Native;
    bool maintainAspect = true;
    bool stretch = false; // fills the whole area, ignoring the proportions; off fits the picture inside it
    bool integerScale = false; // whole-number scale factors only, when the window is large enough
    bool smooth = false; // bilinear filtering; off keeps hard pixel edges
    PaletteChoice palette = PaletteChoice::Kit;
    // Five colours from the blackest pen to the whitest, as #RRGGBB; used when the palette is Custom.
    QStringList customPalette = {"#424B3B", "#737D5E", "#A7AF86", "#D4D8BA", "#E7E8D6"};
    bool touchCursor = true; // draws the stylus cell over the picture while the pointer is on it
    MessageMode messages = MessageMode::Onscreen;
    int osdSize = 24; // pixels of the screen
    OsdCorner osdCorner = OsdCorner::BottomLeft;

    // Sound
    int volume = kMaxVolume; // 0..kMaxVolume
    int volumeFastForward = kMaxVolume;
    bool muted = false;
    bool muteDuringFastForward = false;
    bool muteDuringFrameAdvance = false;
    QString audioDevice; // SDL playback device name; empty is the system default
    int playbackRate = 0; // Hz; 0 plays at the core's own rate
    int bufferMs = 64;

    // Emulation
    SpeedMethod speedMethod = SpeedMethod::SoundSync;
    int speedPercent = 100; // 25..400
    int fastForwardPercent = 400; // speed while fast-forward is held
    bool skipStopScreen = false; // boots straight into the BIOS menu without the power-off screen
    bool modemEnabled = false;   // the serial port talks to a virtual modem (the Internet cartridges)
    int modemBaud = 9600;        // 2400, 4800 or 9600: what the cartridge's own setup says
    QStringList phoneBook;       // "number=host:port", one per entry

    // Files
    FolderSetting sramFolder;
    FolderSetting stateFolder;
    FolderSetting screenshotFolder;
    FolderSetting biosFolder;
    QStringList libraryFolders; // searched for games, with their subfolders (the Library page)

    ShortcutMap shortcuts = ShortcutMap::defaults();

    // Linear gain for the audio stream: 0 when muted.
    float gain(bool fastForward = false) const { return muted ? 0.0f : float(fastForward ? volumeFastForward : volume) / kMaxVolume; }

    QJsonObject toJson() const;
    // Missing or invalid values keep their defaults; numbers are clamped.
    static AppSettings fromJson(const QJsonObject& object, QString* error = nullptr);
    // A missing file is not an error: the defaults are returned.
    static AppSettings load(const QString& path, QString* error = nullptr);
    bool save(const QString& path, QString* error = nullptr) const;

    bool operator==(const AppSettings& other) const = default;
};
