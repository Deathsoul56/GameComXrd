#include "AppSettings.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <algorithm>
#include <vector>

namespace {

template <class E>
struct Names {
    std::vector<std::pair<E, const char*>> items;

    QString name(E value) const
    {
        for (const auto& [e, text] : items)
            if (e == value)
                return text;
        return items.begin()->second;
    }
    E value(const QString& text, E fallback) const
    {
        for (const auto& [e, name] : items)
            if (text == name)
                return e;
        return fallback;
    }
};

const Names<AspectMode> kAspect{{{AspectMode::Native, "native"}, {AspectMode::FourThree, "4:3"}, {AspectMode::Square, "square"}}};
const Names<PaletteChoice> kPalette{{{PaletteChoice::Kit, "kit"}, {PaletteChoice::Greenish, "greenish"}, {PaletteChoice::Grayish, "grayish"},
                                     {PaletteChoice::Custom, "custom"}}};
const Names<MessageMode> kMessages{{{MessageMode::Onscreen, "onscreen"}, {MessageMode::None, "none"}}};
const Names<OsdCorner> kCorner{{{OsdCorner::BottomLeft, "bottom_left"}, {OsdCorner::BottomRight, "bottom_right"},
                                {OsdCorner::TopLeft, "top_left"}, {OsdCorner::TopRight, "top_right"}}};
const Names<SpeedMethod> kSpeed{{{SpeedMethod::SoundSync, "sound_sync"}, {SpeedMethod::Timer, "timer"}, {SpeedMethod::Unlimited, "unlimited"}}};
const Names<FileLocation> kLocation{{{FileLocation::DataFolder, "data"}, {FileLocation::RomFolder, "rom"}, {FileLocation::Custom, "custom"}}};

QJsonObject folderToJson(const FolderSetting& folder)
{
    return {{"location", kLocation.name(folder.location)}, {"custom", folder.custom}};
}

FolderSetting folderFromJson(const QJsonObject& object)
{
    FolderSetting folder;
    folder.location = kLocation.value(object.value("location").toString(), folder.location);
    folder.custom = object.value("custom").toString();
    return folder;
}

bool validColor(const QString& text)
{
    static const QRegularExpression pattern("^#[0-9A-Fa-f]{6}$");
    return pattern.match(text).hasMatch();
}

}

QJsonObject AppSettings::toJson() const
{
    return {
        {"version", kFileVersion},
        {"general",
         QJsonObject{{"fullscreen_on_open", fullscreenOnOpen},
                     {"pause_when_unfocused", pauseWhenUnfocused},
                     {"background_gamepad", backgroundGamepad},
                     {"confirm_save_load", confirmSaveLoad},
                     {"save_state_on_close", saveStateOnClose},
                {"skip_bios", skipBios},
                     {"theme", theme},
                     {"show_fps", showFps},
                     {"show_indicators", showIndicators},
                     {"show_pressed_keys", showPressedKeys},
                     {"show_time", showTime},
                     {"show_rom_info", showRomInfo},
                     {"sram_interval", sramInterval}}},
        {"display",
         QJsonObject{{"aspect", kAspect.name(aspect)},
                     {"maintain_aspect", maintainAspect},
                     {"stretch", stretch},
                     {"integer_scale", integerScale},
                     {"smooth", smooth},
                     {"palette", kPalette.name(palette)},
                     {"custom_palette", QJsonArray::fromStringList(customPalette)},
                     {"touch_cursor", touchCursor},
                     {"messages", kMessages.name(messages)},
                     {"osd_size", osdSize},
                     {"osd_corner", kCorner.name(osdCorner)}}},
        {"sound",
         QJsonObject{{"volume", volume},
                     {"volume_fast_forward", volumeFastForward},
                     {"muted", muted},
                     {"mute_during_fast_forward", muteDuringFastForward},
                     {"mute_during_frame_advance", muteDuringFrameAdvance},
                     {"device", audioDevice},
                     {"playback_rate", playbackRate},
                     {"buffer_ms", bufferMs}}},
        {"emulation",
         QJsonObject{{"speed_method", kSpeed.name(speedMethod)},
                     {"speed_percent", speedPercent},
                     {"fast_forward_percent", fastForwardPercent},
                     {"skip_stop_screen", skipStopScreen},
                     {"modem_enabled", modemEnabled},
                     {"modem_baud", modemBaud},
                     {"phone_book", QJsonArray::fromStringList(phoneBook)}}},
        {"files",
         QJsonObject{{"sram", folderToJson(sramFolder)},
                     {"states", folderToJson(stateFolder)},
                     {"screenshots", folderToJson(screenshotFolder)},
                     {"bios", folderToJson(biosFolder)},
                     {"library_folders", QJsonArray::fromStringList(libraryFolders)}}},
        {"shortcuts", shortcuts.toJson()},
    };
}

AppSettings AppSettings::fromJson(const QJsonObject& object, QString* error)
{
    AppSettings s;
    const int version = object.value("version").toInt();
    if (version < 1 || version > kFileVersion) {
        if (error)
            *error = QString("Unsupported settings version %1").arg(version);
        return s;
    }

    const QJsonObject general = object.value("general").toObject();
    s.fullscreenOnOpen = general.value("fullscreen_on_open").toBool(s.fullscreenOnOpen);
    s.pauseWhenUnfocused = general.value("pause_when_unfocused").toBool(s.pauseWhenUnfocused);
    s.backgroundGamepad = general.value("background_gamepad").toBool(s.backgroundGamepad);
    s.confirmSaveLoad = general.value("confirm_save_load").toBool(s.confirmSaveLoad);
    s.saveStateOnClose = general.value("save_state_on_close").toBool(s.saveStateOnClose);
    s.skipBios = general.value("skip_bios").toBool(s.skipBios);
    s.theme = std::clamp(general.value("theme").toInt(s.theme), 0, 99);
    s.showFps = general.value("show_fps").toBool(s.showFps);
    s.showIndicators = general.value("show_indicators").toBool(s.showIndicators);
    s.showPressedKeys = general.value("show_pressed_keys").toBool(s.showPressedKeys);
    s.showTime = general.value("show_time").toBool(s.showTime);
    s.showRomInfo = general.value("show_rom_info").toBool(s.showRomInfo);
    s.sramInterval = std::clamp(general.value("sram_interval").toInt(s.sramInterval), 0, 1000);

    const QJsonObject display = object.value("display").toObject();
    s.aspect = kAspect.value(display.value("aspect").toString(), s.aspect);
    s.maintainAspect = display.value("maintain_aspect").toBool(s.maintainAspect);
    s.stretch = display.value("stretch").toBool(s.stretch);
    s.integerScale = display.value("integer_scale").toBool(s.integerScale);
    s.smooth = display.value("smooth").toBool(s.smooth);
    s.palette = kPalette.value(display.value("palette").toString(), s.palette);
    const QJsonArray colors = display.value("custom_palette").toArray();
    if (colors.size() == kCustomPaletteColors) {
        QStringList parsed;
        for (const QJsonValue& color : colors)
            parsed << color.toString();
        if (std::all_of(parsed.begin(), parsed.end(), validColor))
            s.customPalette = parsed;
    }
    s.touchCursor = display.value("touch_cursor").toBool(s.touchCursor);
    s.messages = kMessages.value(display.value("messages").toString(), s.messages);
    s.osdSize = std::clamp(display.value("osd_size").toInt(s.osdSize), 8, 256);
    s.osdCorner = kCorner.value(display.value("osd_corner").toString(), s.osdCorner);

    const QJsonObject sound = object.value("sound").toObject();
    s.volume = std::clamp(sound.value("volume").toInt(s.volume), 0, kMaxVolume);
    s.volumeFastForward = std::clamp(sound.value("volume_fast_forward").toInt(s.volumeFastForward), 0, kMaxVolume);
    s.muted = sound.value("muted").toBool(s.muted);
    s.muteDuringFastForward = sound.value("mute_during_fast_forward").toBool(s.muteDuringFastForward);
    s.muteDuringFrameAdvance = sound.value("mute_during_frame_advance").toBool(s.muteDuringFrameAdvance);
    s.audioDevice = sound.value("device").toString();
    s.playbackRate = std::clamp(sound.value("playback_rate").toInt(s.playbackRate), 0, 192000);
    s.bufferMs = std::clamp(sound.value("buffer_ms").toInt(s.bufferMs), 16, 256);

    const QJsonObject emulation = object.value("emulation").toObject();
    s.speedMethod = kSpeed.value(emulation.value("speed_method").toString(), s.speedMethod);
    s.speedPercent = std::clamp(emulation.value("speed_percent").toInt(s.speedPercent), 25, 400);
    s.fastForwardPercent = std::clamp(emulation.value("fast_forward_percent").toInt(s.fastForwardPercent), 100, 1000);
    s.skipStopScreen = emulation.value("skip_stop_screen").toBool(s.skipStopScreen);
    s.modemEnabled = emulation.value("modem_enabled").toBool(s.modemEnabled);
    const int baud = emulation.value("modem_baud").toInt(s.modemBaud);
    s.modemBaud = (baud == 2400 || baud == 4800 || baud == 9600) ? baud : s.modemBaud;
    for (const QJsonValue& entry : emulation.value("phone_book").toArray()) {
        if (entry.isString())
            s.phoneBook << entry.toString();
    }

    const QJsonObject files = object.value("files").toObject();
    s.sramFolder = folderFromJson(files.value("sram").toObject());
    s.stateFolder = folderFromJson(files.value("states").toObject());
    s.screenshotFolder = folderFromJson(files.value("screenshots").toObject());
    s.biosFolder = folderFromJson(files.value("bios").toObject());
    for (const QJsonValue folder : files.value("library_folders").toArray())
        if (folder.isString() && !folder.toString().isEmpty() && !s.libraryFolders.contains(folder.toString()))
            s.libraryFolders << folder.toString();

    s.shortcuts = ShortcutMap::fromJson(object.value("shortcuts").toObject());
    return s;
}

AppSettings AppSettings::load(const QString& path, QString* error)
{
    QFile file(path);
    if (!file.exists())
        return {};
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QString("Cannot read %1: %2").arg(path, file.errorString());
        return {};
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (document.isNull() || !document.isObject()) {
        if (error)
            *error = QString("Invalid settings file %1: %2").arg(path, parseError.errorString());
        return {};
    }
    return fromJson(document.object(), error);
}

bool AppSettings::save(const QString& path, QString* error) const
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error)
            *error = QString("Cannot write %1: %2").arg(path, file.errorString());
        return false;
    }
    file.write(QJsonDocument(toJson()).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error)
            *error = QString("Cannot write %1: %2").arg(path, file.errorString());
        return false;
    }
    return true;
}
