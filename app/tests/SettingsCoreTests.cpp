#include <QJsonArray>
#include <QTemporaryDir>
#include <QtTest>

#include "AppPaths.h"
#include "AppSettings.h"
#include "SystemInfo.h"

class SettingsCoreTests : public QObject {
    Q_OBJECT

private slots:
    void defaultsSurviveTheRoundTrip()
    {
        const AppSettings defaults;
        const AppSettings back = AppSettings::fromJson(defaults.toJson());
        QVERIFY(back == defaults);
    }

    void everyChangedFieldSurvivesTheRoundTrip()
    {
        AppSettings s;
        s.fullscreenOnOpen = true;
        s.pauseWhenUnfocused = false;
        s.backgroundGamepad = true;
        s.confirmSaveLoad = true;
        s.saveStateOnClose = true;
        s.skipBios = true;
        s.modemEnabled = true;
        s.modemBaud = 4800;
        s.phoneBook = {"5551234=host:23", "1=other:99"};
        s.theme = 7;
        s.showFps = true;
        s.showTime = true;
        s.sramInterval = 5;
        s.aspect = AspectMode::FourThree;
        s.maintainAspect = false;
        s.stretch = true;
        s.integerScale = true;
        s.smooth = true;
        s.palette = PaletteChoice::Custom;
        s.customPalette = {"#000000", "#111111", "#222222", "#333333", "#FFFFFF"};
        s.touchCursor = false;
        s.messages = MessageMode::None;
        s.osdSize = 40;
        s.osdCorner = OsdCorner::TopRight;
        s.volume = 33;
        s.volumeFastForward = 10;
        s.muted = true;
        s.muteDuringFastForward = true;
        s.audioDevice = "Some Speakers";
        s.playbackRate = 44100;
        s.bufferMs = 100;
        s.speedMethod = SpeedMethod::Unlimited;
        s.speedPercent = 150;
        s.fastForwardPercent = 800;
        s.skipStopScreen = true;
        s.sramFolder = {FileLocation::Custom, "D:/saves"};
        s.stateFolder = {FileLocation::RomFolder, {}};
        s.libraryFolders = {"D:/games", "E:/more"};
        QVERIFY(AppSettings::fromJson(s.toJson()) == s);
    }

    void numbersAreClampedAndGarbageKeepsDefaults()
    {
        QJsonObject json = AppSettings().toJson();
        QJsonObject sound = json["sound"].toObject();
        sound["volume"] = 900;
        sound["buffer_ms"] = 1;
        sound["playback_rate"] = -5;
        json["sound"] = sound;
        QJsonObject emulation = json["emulation"].toObject();
        emulation["speed_percent"] = 5000;
        emulation["fast_forward_percent"] = 1;
        emulation["speed_method"] = "warp speed";
        emulation["modem_baud"] = 14400;
        emulation["phone_book"] = QJsonArray{"1=a:2", 7, "3=b:4"};
        json["emulation"] = emulation;
        QJsonObject display = json["display"].toObject();
        display["palette"] = "neon";
        display["custom_palette"] = QJsonArray{"red", "#12345", "#000000", "#000000", "#000000"};
        display["osd_size"] = 3;
        json["display"] = display;

        const AppSettings s = AppSettings::fromJson(json);
        QCOMPARE(s.volume, AppSettings::kMaxVolume);
        QCOMPARE(s.bufferMs, 16);
        QCOMPARE(s.playbackRate, 0);
        QCOMPARE(s.speedPercent, 400);
        QCOMPARE(s.fastForwardPercent, 100);
        QCOMPARE(s.speedMethod, SpeedMethod::SoundSync);
        QCOMPARE(s.modemBaud, 9600); // not one of the speeds the cartridge offers
        QCOMPARE(s.phoneBook, (QStringList{"1=a:2", "3=b:4"})); // non-strings are skipped
        QCOMPARE(s.palette, PaletteChoice::Kit);
        QCOMPARE(s.customPalette, AppSettings().customPalette); // one bad colour rejects the whole palette
        QCOMPARE(s.osdSize, 8);
    }

    void unsupportedVersionsAreReportedAndIgnored()
    {
        QJsonObject json = AppSettings().toJson();
        json["version"] = 99;
        QString error;
        const AppSettings s = AppSettings::fromJson(json, &error);
        QVERIFY(!error.isEmpty());
        QVERIFY(s == AppSettings());
    }

    void gainFollowsVolumeAndMute()
    {
        AppSettings s;
        s.volume = 50;
        s.volumeFastForward = 20;
        QCOMPARE(s.gain(), 0.5f);
        QCOMPARE(s.gain(true), 0.2f);
        s.muted = true;
        QCOMPARE(s.gain(), 0.0f);
    }

    void filesRoundTripAndMissingFilesGiveDefaults()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("config/settings.json");
        QDir().mkpath(dir.filePath("config"));
        QString error;
        QVERIFY(AppSettings::load(path, &error) == AppSettings());
        QVERIFY(error.isEmpty());

        AppSettings s;
        s.volume = 12;
        QVERIFY2(s.save(path, &error), qPrintable(error));
        QCOMPARE(AppSettings::load(path, &error).volume, 12);

        QFile bad(path);
        QVERIFY(bad.open(QIODevice::WriteOnly | QIODevice::Truncate));
        bad.write("{ nope");
        bad.close();
        error.clear();
        QVERIFY(AppSettings::load(path, &error) == AppSettings());
        QVERIFY(!error.isEmpty());
    }

    void foldersFollowTheChosenLocation()
    {
        QTemporaryDir dir;
        qputenv("GAMECOMXRD_DATA_DIR", dir.path().toUtf8());
        AppSettings s;
        AppPaths::setFiles(s);
        QCOMPARE(AppPaths::biosPath(), QDir(dir.path()).absolutePath() + "/bios/boot.rom");
        QCOMPARE(AppPaths::savesDir("X:/roms"), QDir(dir.path()).absolutePath() + "/saves/Game.com");
        QCOMPARE(AppPaths::statesDir("X:/roms"), QDir(dir.path()).absolutePath() + "/states/Game.com");

        s.stateFolder = {FileLocation::RomFolder, {}};
        s.screenshotFolder = {FileLocation::Custom, dir.filePath("shots")};
        AppPaths::setFiles(s);
        QCOMPARE(AppPaths::statesDir("X:/roms"), QString("X:/roms"));
        QCOMPARE(AppPaths::screenshotsDir("X:/roms"), dir.filePath("shots") + "/Game.com");
        QCOMPARE(AppPaths::statesDir(QString()), QDir(dir.path()).absolutePath() + "/states/Game.com"); // no ROM folder to use
        qunsetenv("GAMECOMXRD_DATA_DIR");
        AppPaths::setFiles(AppSettings());
    }

    void gameFilesAreRecognised()
    {
        QVERIFY(systemForFile("C:/x/Game.bin").has_value());
        QVERIFY(systemForFile("C:/x/GAME.TGC").has_value());
        QVERIFY(!systemForFile("C:/x/readme.txt").has_value());
        QVERIFY(!systemForFile("C:/x/Game.zip").has_value()); // nothing inside: the file does not exist
        QVERIFY(romFileDialogFilter().contains("*.bin"));
    }
};

QTEST_APPLESS_MAIN(SettingsCoreTests)
#include "SettingsCoreTests.moc"
