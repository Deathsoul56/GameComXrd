#include <QApplication>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSlider>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QtTest>

#include "AppPaths.h"
#include "AppSettings.h"
#include "ControllerDiagram.h"
#include "ControllersPage.h"
#include "DisplayPage.h"
#include "FilesPage.h"
#include "InputConfig.h"
#include "InputManager.h"
#include "SettingsDialog.h"
#include "ShortcutsPage.h"
#include "Theme.h"

Q_DECLARE_METATYPE(PadButton)

namespace {

using Page = SettingsDialog::Page;

const QString kShots = "C:/Users/rafa_/AppData/Local/Temp/opencode";

// Every field away from its default, so that a page that forgets to load or to write one shows up.
AppSettings sample()
{
    AppSettings s;
    s.fullscreenOnOpen = true;
    s.pauseWhenUnfocused = false;
    s.backgroundGamepad = true;
    s.confirmSaveLoad = true;
    s.saveStateOnClose = true;
    s.skipBios = true;
    s.theme = 2;
    s.showFps = true;
    s.showIndicators = false;
    s.showPressedKeys = true;
    s.showTime = true;
    s.showRomInfo = false;
    s.sramInterval = 77;
    s.aspect = AspectMode::FourThree;
    s.maintainAspect = false;
    s.stretch = true;
    s.integerScale = true;
    s.smooth = true;
    s.palette = PaletteChoice::Custom;
    s.customPalette = {"#102030", "#405060", "#708090", "#a0b0c0", "#D0E0F0"}; // the case of the digits must survive too
    s.touchCursor = false;
    s.messages = MessageMode::None;
    s.osdSize = 40;
    s.osdCorner = OsdCorner::TopRight;
    s.volume = 37;
    s.volumeFastForward = 12;
    s.muted = true;
    s.muteDuringFastForward = true;
    s.muteDuringFrameAdvance = true;
    s.audioDevice = "Ghost speakers";
    s.playbackRate = 12345;
    s.bufferMs = 96;
    s.speedMethod = SpeedMethod::Timer;
    s.speedPercent = 150;
    s.fastForwardPercent = 600;
    s.skipStopScreen = true;
    s.sramFolder = {FileLocation::Custom, "C:/saves here"};
    s.stateFolder = {FileLocation::RomFolder, {}};
    s.screenshotFolder = {FileLocation::Custom, "D:/shots"};
    s.biosFolder = {FileLocation::Custom, "C:/bios"};
    s.libraryFolders = {"C:/games/a", "D:/b"};
    s.shortcuts.set(ShortcutAction::OpenRom, 2, InputBinding::key(Qt::Key_F9, 0, Qt::ControlModifier));
    return s;
}

QCheckBox* checkBox(QWidget* root, const QString& text)
{
    for (QCheckBox* box : root->findChildren<QCheckBox*>())
        if (box->text() == text)
            return box;
    return nullptr;
}

QPushButton* standardButton(QWidget* root, QDialogButtonBox::StandardButton which)
{
    return root->findChild<QDialogButtonBox*>()->button(which);
}

int shortcutRow(ShortcutAction action)
{
    const auto& all = allShortcuts();
    for (std::size_t i = 0; i < all.size(); ++i)
        if (all[i].id == action)
            return static_cast<int>(i);
    return -1;
}

// Clicks a cell of a table the way the user does: the item's rectangle, on the viewport.
void clickCell(QTableWidget* table, int row, int column)
{
    table->scrollToItem(table->item(row, column));
    QTest::mouseClick(table->viewport(), Qt::LeftButton, {}, table->visualItemRect(table->item(row, column)).center());
}

#define GET(Type, var, root, name)                                   \
    Type* var = (root).findChild<Type*>(name);                       \
    QVERIFY2(var, "missing widget " name)

}

class SettingsDialogTests : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_data;
    InputManager m_input;
    InputConfig m_config = InputConfig::defaults();

    static constexpr InputGroup kGroup = InputGroup::GameCom;

private slots:
    void initTestCase()
    {
        QVERIFY(m_data.isValid());
        qputenv("GAMECOMXRD_DATA_DIR", m_data.path().toLocal8Bit());
        qRegisterMetaType<PadButton>();
        Theme::apply(1);
        QDir().mkpath(kShots);
    }

    void constructsEveryPageAndKeepsDefaults()
    {
        for (int page = 0; page < 7; ++page) {
            SettingsDialog dialog(m_input, m_config, AppSettings(), kGroup, static_cast<Page>(page));
            QVERIFY2(dialog.appSettings() == AppSettings(), qPrintable(QString("page %1").arg(page)));
            QVERIFY(dialog.inputConfig() == m_config);
            auto* list = dialog.findChild<QListWidget*>("panelList");
            QVERIFY(list);
            QCOMPARE(list->count(), 7);
            QCOMPARE(list->currentRow(), page);
        }
    }

    void untouchedDialogReturnsEverythingBitForBit()
    {
        const AppSettings original = sample();
        InputConfig config = m_config;
        config.setDevice(0, "Some gamepad");
        config.clearAction(kGroup, 0, PadButton::D);
        SettingsDialog dialog(m_input, config, original, kGroup, Page::General);
        QVERIFY(dialog.appSettings() == original);
        QVERIFY(dialog.inputConfig() == config);
        // Even a theme index beyond the list stays as it was.
        AppSettings odd = original;
        odd.theme = 77;
        SettingsDialog other(m_input, m_config, odd, kGroup, Page::General);
        QCOMPARE(other.appSettings().theme, 77);
        QVERIFY(other.appSettings() == odd);
    }

    void pagesShowTheSettings()
    {
        const AppSettings s = sample();
        SettingsDialog dialog(m_input, m_config, s, kGroup, Page::General);

        // General
        QVERIFY(checkBox(&dialog, "Switch to fullscreen after opening a game")->isChecked());
        QVERIFY(!checkBox(&dialog, "Pause emulation when window is not focused")->isChecked());
        QVERIFY(checkBox(&dialog, "Show frame rate")->isChecked());
        QVERIFY(!checkBox(&dialog, "Show game info when a game loads")->isChecked());
        GET(QComboBox, theme, dialog, "theme");
        QCOMPARE(theme->currentIndex(), 2);
        QCOMPARE(theme->count(), Theme::names().size());
        QVERIFY(dialog.findChild<QSpinBox*>() != nullptr);

        // Display
        GET(QComboBox, aspect, dialog, "aspect");
        QCOMPARE(aspect->currentData().toInt(), static_cast<int>(AspectMode::FourThree));
        GET(QComboBox, palette, dialog, "palette");
        QCOMPARE(palette->currentData().toInt(), static_cast<int>(PaletteChoice::Custom));
        for (int i = 0; i < 5; ++i) {
            auto* pen = dialog.findChild<QPushButton*>(QString("customPen%1").arg(i));
            QVERIFY(pen);
            QCOMPARE(pen->text(), s.customPalette[i]);
            QVERIFY(pen->isEnabled());
        }
        QVERIFY(!checkBox(&dialog, "Show the stylus cursor over the picture")->isChecked());
        GET(QComboBox, messages, dialog, "messages");
        QCOMPARE(messages->currentData().toInt(), static_cast<int>(MessageMode::None));
        GET(QSpinBox, osdSize, dialog, "osdSize");
        QCOMPARE(osdSize->value(), 40);
        GET(QComboBox, corner, dialog, "osdCorner");
        QCOMPARE(corner->currentData().toInt(), static_cast<int>(OsdCorner::TopRight));

        // Sound
        GET(QSlider, volume, dialog, "volume");
        QCOMPARE(volume->value(), 37);
        GET(QSlider, volumeFast, dialog, "volumeFastForward");
        QCOMPARE(volumeFast->value(), 12);
        GET(QComboBox, device, dialog, "device");
        QCOMPARE(device->currentData().toString(), QString("Ghost speakers"));
        QVERIFY(device->currentText().contains("not connected"));
        GET(QComboBox, rate, dialog, "playbackRate");
        QCOMPARE(rate->currentData().toInt(), 12345);
        GET(QSpinBox, buffer, dialog, "bufferMs");
        QCOMPARE(buffer->value(), 96);

        // Emulation
        GET(QComboBox, method, dialog, "speedMethod");
        QCOMPARE(method->currentData().toInt(), static_cast<int>(SpeedMethod::Timer));
        GET(QSpinBox, speed, dialog, "speedPercent");
        QCOMPARE(speed->value(), 150);
        GET(QSpinBox, fast, dialog, "fastForwardPercent");
        QCOMPARE(fast->value(), 600);
        auto* note = dialog.findChild<QLabel*>("speedNote");
        QVERIFY(note && note->text().contains("below real time"));

        // Files
        QCOMPARE(dialog.findChild<QComboBox*>("folderLocation0")->currentData().toInt(), static_cast<int>(FileLocation::Custom));
        QCOMPARE(dialog.findChild<QLineEdit*>("folderPath0")->text(), QDir::toNativeSeparators("C:/saves here/Game.com"));
        QCOMPARE(dialog.findChild<QComboBox*>("folderLocation1")->currentData().toInt(), static_cast<int>(FileLocation::RomFolder));
        QCOMPARE(dialog.findChild<QLineEdit*>("folderPath1")->text(), QString("Next to each game"));
        QCOMPARE(dialog.findChild<QLineEdit*>("folderPath3")->text(), QDir::toNativeSeparators("C:/bios"));
        GET(QListWidget, library, dialog, "libraryFolders");
        QCOMPARE(library->count(), 2);
        QCOMPARE(library->item(1)->text(), QString("D:/b"));
    }

    void generalEditsAreReturned()
    {
        AppSettings expected;
        SettingsDialog dialog(m_input, m_config, expected, kGroup, Page::General);
        checkBox(&dialog, "Switch to fullscreen after opening a game")->setChecked(true);
        checkBox(&dialog, "Pause emulation when window is not focused")->setChecked(false);
        checkBox(&dialog, "Allow gamepad input while window is not focused")->setChecked(true);
        checkBox(&dialog, "Show frame rate")->setChecked(true);
        checkBox(&dialog, "Show the time")->setChecked(true);
        dialog.findChild<QComboBox*>("theme")->setCurrentIndex(3);
        auto spins = dialog.findChildren<QSpinBox*>();
        QSpinBox* interval = nullptr;
        for (QSpinBox* spin : spins)
            if (spin->suffix() == " seconds")
                interval = spin;
        QVERIFY(interval);
        interval->setValue(0);

        expected.fullscreenOnOpen = true;
        expected.pauseWhenUnfocused = false;
        expected.backgroundGamepad = true;
        expected.showFps = true;
        expected.showTime = true;
        expected.theme = 3;
        expected.sramInterval = 0;
        QVERIFY(dialog.appSettings() == expected);
        QVERIFY(dialog.inputConfig() == m_config);
    }

    void displayEditsAreReturned()
    {
        AppSettings expected;
        SettingsDialog dialog(m_input, m_config, expected, kGroup, Page::Display);
        dialog.findChild<QComboBox*>("aspect")->setCurrentIndex(2);
        checkBox(&dialog, "Maintain aspect ratio")->setChecked(false);
        checkBox(&dialog, "Stretch image")->setChecked(true);
        checkBox(&dialog, "Use integer scaling")->setChecked(true);
        checkBox(&dialog, "Bilinear filter")->setChecked(true);
        checkBox(&dialog, "Show the stylus cursor over the picture")->setChecked(false);
        dialog.findChild<QComboBox*>("palette")->setCurrentIndex(2);
        dialog.findChild<QComboBox*>("messages")->setCurrentIndex(1);
        dialog.findChild<QSpinBox*>("osdSize")->setValue(100);
        dialog.findChild<QComboBox*>("osdCorner")->setCurrentIndex(1);

        expected.aspect = AspectMode::Square;
        expected.maintainAspect = false;
        expected.stretch = true;
        expected.integerScale = true;
        expected.smooth = true;
        expected.touchCursor = false;
        expected.palette = PaletteChoice::Grayish;
        expected.messages = MessageMode::None;
        expected.osdSize = 100;
        expected.osdCorner = OsdCorner::BottomRight;
        QVERIFY(dialog.appSettings() == expected);
    }

    void customPaletteEditorYieldsValidColours()
    {
        SettingsDialog dialog(m_input, m_config, AppSettings(), kGroup, Page::Display);
        auto* page = dialog.findChild<DisplayPage*>();
        QVERIFY(page);
        GET(QComboBox, palette, dialog, "palette");
        GET(QWidget, strip, dialog, "paletteStrip");

        // With a built-in palette the pens are not editable.
        QVERIFY(!dialog.findChild<QPushButton*>("customPen0")->isEnabled());
        palette->setCurrentIndex(palette->findData(static_cast<int>(PaletteChoice::Custom)));
        QVERIFY(dialog.findChild<QPushButton*>("customPen0")->isEnabled());

        page->setCustomPen(0, QColor(1, 2, 3));
        page->setCustomPen(4, QColor("#fedcba"));
        page->setCustomPen(2, QColor()); // invalid: ignored
        page->setCustomPen(9, QColor(Qt::red)); // out of range: ignored
        const AppSettings result = dialog.appSettings();
        QCOMPARE(result.palette, PaletteChoice::Custom);
        QCOMPARE(result.customPalette.size(), AppSettings::kCustomPaletteColors);
        const QRegularExpression valid("^#[0-9A-F]{6}$");
        for (const QString& color : result.customPalette)
            QVERIFY2(valid.match(color).hasMatch(), qPrintable(color));
        QCOMPARE(result.customPalette[0], QString("#010203"));
        QCOMPARE(result.customPalette[2], AppSettings().customPalette[2]);
        QCOMPARE(result.customPalette[4], QString("#FEDCBA"));
        // The saved file accepts it back.
        QVERIFY(AppSettings::fromJson(result.toJson()) == result);
        QCOMPARE(dialog.findChild<QPushButton*>("customPen0")->text(), QString("#010203"));

        // The preview strip shows the five pens: left band is pen 0, right band pen 4.
        strip->resize(250, 34);
        QImage image = strip->grab().toImage();
        QCOMPARE(image.pixelColor(10, 17), QColor("#010203"));
        QCOMPARE(image.pixelColor(image.width() - 10, 17), QColor("#FEDCBA"));
        palette->setCurrentIndex(palette->findData(static_cast<int>(PaletteChoice::Greenish)));
        image = strip->grab().toImage();
        QCOMPARE(image.pixelColor(10, 17), QColor("#4C4D3C"));
        QCOMPARE(image.pixelColor(image.width() - 10, 17), QColor("#E1E0D4"));
        palette->setCurrentIndex(palette->findData(static_cast<int>(PaletteChoice::Grayish)));
        image = strip->grab().toImage();
        QCOMPARE(image.pixelColor(10, 17), QColor("#5A5141"));
        palette->setCurrentIndex(palette->findData(static_cast<int>(PaletteChoice::Kit)));
        image = strip->grab().toImage();
        QCOMPARE(image.pixelColor(10, 17), QColor("#424B3B"));

        // Back to the Kit colours.
        palette->setCurrentIndex(palette->findData(static_cast<int>(PaletteChoice::Custom)));
        dialog.findChild<QPushButton*>("resetCustomPalette")->click();
        QCOMPARE(dialog.appSettings().customPalette, AppSettings().customPalette);
    }

    void soundEditsAreReturned()
    {
        AppSettings expected;
        SettingsDialog dialog(m_input, m_config, expected, kGroup, Page::Sound);
        dialog.findChild<QSlider*>("volume")->setValue(55);
        dialog.findChild<QSlider*>("volumeFastForward")->setValue(0);
        checkBox(&dialog, "Mute all sound")->setChecked(true);
        checkBox(&dialog, "Mute sound during fast-forward")->setChecked(true);
        checkBox(&dialog, "Mute sound during Frame Advance")->setChecked(true);
        auto* rate = dialog.findChild<QComboBox*>("playbackRate");
        rate->setCurrentIndex(rate->findData(44100));
        dialog.findChild<QSpinBox*>("bufferMs")->setValue(128);
        auto* device = dialog.findChild<QComboBox*>("device");
        QVERIFY(device->count() >= 1);
        QCOMPARE(device->itemData(0).toString(), QString());

        expected.volume = 55;
        expected.volumeFastForward = 0;
        expected.muted = true;
        expected.muteDuringFastForward = true;
        expected.muteDuringFrameAdvance = true;
        expected.playbackRate = 44100;
        expected.bufferMs = 128;
        QVERIFY(dialog.appSettings() == expected);
        QCOMPARE(dialog.appSettings().gain(), 0.0f);

        // An enumerated device, when the machine has one, is returned by its name.
        if (device->count() > 1) {
            device->setCurrentIndex(1);
            expected.audioDevice = device->itemData(1).toString();
            QVERIFY(dialog.appSettings() == expected);
        }
    }

    void emulationEditsAreReturned()
    {
        AppSettings expected;
        SettingsDialog dialog(m_input, m_config, expected, kGroup, Page::Emulation);
        auto* method = dialog.findChild<QComboBox*>("speedMethod");
        QCOMPARE(method->count(), 3);
        method->setCurrentIndex(method->findData(static_cast<int>(SpeedMethod::Unlimited)));
        dialog.findChild<QSpinBox*>("speedPercent")->setValue(25);
        dialog.findChild<QSpinBox*>("fastForwardPercent")->setValue(1000);
        checkBox(&dialog, "Skip the power-off screen at start-up")->setChecked(true);
        expected.speedMethod = SpeedMethod::Unlimited;
        expected.speedPercent = 25;
        expected.fastForwardPercent = 1000;
        expected.skipStopScreen = true;
        QVERIFY(dialog.appSettings() == expected);

        // The ranges are those the settings file clamps to.
        auto* speed = dialog.findChild<QSpinBox*>("speedPercent");
        speed->setValue(100000);
        QCOMPARE(speed->value(), 400);
        speed->setValue(1);
        QCOMPARE(speed->value(), 25);
        auto* fast = dialog.findChild<QSpinBox*>("fastForwardPercent");
        fast->setValue(1);
        QCOMPARE(fast->value(), 100);
    }

    void skipBiosIsReturned()
    {
        AppSettings expected;
        SettingsDialog dialog(m_input, m_config, expected, kGroup, Page::General);
        QVERIFY(!dialog.findChild<QCheckBox*>("skipBios")->isChecked());
        dialog.findChild<QCheckBox*>("skipBios")->setChecked(true);
        expected.skipBios = true;
        QVERIFY(dialog.appSettings() == expected);
    }

    void modemEditsAreReturned()
    {
        AppSettings expected;
        SettingsDialog dialog(m_input, m_config, expected, kGroup, Page::Emulation);
        auto* baud = dialog.findChild<QComboBox*>("modemBaud");
        QCOMPARE(baud->count(), 3);
        QCOMPARE(baud->currentData().toInt(), 9600);
        dialog.findChild<QCheckBox*>("modemEnabled")->setChecked(true);
        baud->setCurrentIndex(baud->findData(2400));
        dialog.findChild<QPlainTextEdit*>("phoneBook")->setPlainText("5551234=192.168.1.100:23\n\n  2223334444=bbs.example.org:2323  \n");
        expected.modemEnabled = true;
        expected.modemBaud = 2400;
        expected.phoneBook = {"5551234=192.168.1.100:23", "2223334444=bbs.example.org:2323"};
        QVERIFY(dialog.appSettings() == expected);
    }
    void filesEditsAreReturned()
    {
        AppSettings expected;
        SettingsDialog dialog(m_input, m_config, expected, kGroup, Page::Files);
        const QString root = AppPaths::dataRoot();
        QCOMPARE(dialog.findChild<QLineEdit*>("folderPath0")->text(), QDir::toNativeSeparators(root + "/saves/Game.com"));
        QCOMPARE(dialog.findChild<QLineEdit*>("folderPath1")->text(), QDir::toNativeSeparators(root + "/states/Game.com"));
        QCOMPARE(dialog.findChild<QLineEdit*>("folderPath2")->text(), QDir::toNativeSeparators(root + "/screenshots/Game.com"));
        QCOMPARE(dialog.findChild<QLineEdit*>("folderPath3")->text(), QDir::toNativeSeparators(root + "/bios"));
        // The BIOS row has no "Game Folder" choice.
        QCOMPARE(dialog.findChild<QComboBox*>("folderLocation3")->count(), 2);
        QCOMPARE(dialog.findChild<QComboBox*>("folderLocation0")->count(), 3);
        QVERIFY(dialog.findChild<QLabel*>("biosStatus")->text().contains("not found"));
        QDir().mkpath(root + "/bios");
        QFile boot(root + "/bios/boot.rom");
        QVERIFY(boot.open(QIODevice::WriteOnly));
        boot.write("x");
        boot.close();
        dialog.findChild<QComboBox*>("folderLocation3")->setCurrentIndex(1);
        dialog.findChild<QComboBox*>("folderLocation3")->setCurrentIndex(0);
        QVERIFY(dialog.findChild<QLabel*>("biosStatus")->text().contains("found \u2713"));

        dialog.findChild<QComboBox*>("folderLocation0")->setCurrentIndex(1); // Game Folder
        dialog.findChild<QComboBox*>("folderLocation2")->setCurrentIndex(2); // Custom, no folder picked yet
        expected.sramFolder.location = FileLocation::RomFolder;
        expected.screenshotFolder.location = FileLocation::Custom;
        QVERIFY(dialog.appSettings() == expected);

        auto* page = dialog.findChild<FilesPage*>();
        QVERIFY(page);
        QVERIFY(page->addLibraryFolderPath("C:/games/one"));
        QVERIFY(page->addLibraryFolderPath("C:/games/two"));
        QVERIFY(!page->addLibraryFolderPath("C:/games/one")); // no duplicates
        QVERIFY(!page->addLibraryFolderPath(QString()));
        expected.libraryFolders = {"C:/games/one", "C:/games/two"};
        QVERIFY(dialog.appSettings() == expected);

        auto* library = dialog.findChild<QListWidget*>("libraryFolders");
        library->item(0)->setSelected(true);
        dialog.findChild<QPushButton*>("removeLibraryFolder")->click();
        expected.libraryFolders = {"C:/games/two"};
        QVERIFY(dialog.appSettings() == expected);
        QVERIFY(AppSettings::fromJson(dialog.appSettings().toJson()) == expected);
    }

    void cancelLeavesEverythingUntouched()
    {
        const AppSettings original = sample();
        SettingsDialog dialog(m_input, m_config, original, kGroup, Page::General);
        dialog.show();
        checkBox(&dialog, "Show frame rate")->setChecked(false);
        dialog.findChild<QSlider*>("volume")->setValue(1);
        dialog.findChild<QSpinBox*>("speedPercent")->setValue(300);
        QVERIFY(!(dialog.appSettings() == original));
        standardButton(&dialog, QDialogButtonBox::Cancel)->click();
        QCOMPARE(dialog.result(), static_cast<int>(QDialog::Rejected));
        QVERIFY(dialog.appSettings() == original);
        QVERIFY(dialog.inputConfig() == m_config);
    }

    void okAcceptsTheEdits()
    {
        const AppSettings original = sample();
        SettingsDialog dialog(m_input, m_config, original, kGroup, Page::Sound);
        dialog.show();
        dialog.findChild<QSlider*>("volume")->setValue(1);
        standardButton(&dialog, QDialogButtonBox::Ok)->click();
        QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
        AppSettings expected = original;
        expected.volume = 1;
        QVERIFY(dialog.appSettings() == expected);
    }

    void restoreDefaultsActsOnTheCurrentPageOnly()
    {
        SettingsDialog dialog(m_input, m_config, sample(), kGroup, Page::Sound);
        dialog.show();
        standardButton(&dialog, QDialogButtonBox::RestoreDefaults)->click();
        AppSettings expected = sample();
        AppSettings defaults;
        expected.volume = defaults.volume;
        expected.volumeFastForward = defaults.volumeFastForward;
        expected.muted = defaults.muted;
        expected.muteDuringFastForward = defaults.muteDuringFastForward;
        expected.muteDuringFrameAdvance = defaults.muteDuringFrameAdvance;
        expected.audioDevice = defaults.audioDevice;
        expected.playbackRate = defaults.playbackRate;
        expected.bufferMs = defaults.bufferMs;
        QVERIFY(dialog.appSettings() == expected);
    }

    void shortcutEditsRoundTrip()
    {
        const AppSettings original;
        SettingsDialog dialog(m_input, m_config, original, kGroup, Page::Shortcuts);
        dialog.resize(1000, 700);
        dialog.show();
        auto* page = dialog.findChild<ShortcutsPage*>();
        GET(QTableWidget, table, dialog, "shortcutsTable");
        QCOMPARE(table->rowCount(), static_cast<int>(allShortcuts().size()));

        const int open = shortcutRow(ShortcutAction::OpenRom);
        const int pause = shortcutRow(ShortcutAction::PauseContinue);
        const int shot = shortcutRow(ShortcutAction::Screenshot);
        QVERIFY(open >= 0 && pause >= 0 && shot >= 0);

        clickCell(table, open, 3);
        QCOMPARE(table->item(open, 3)->text(), QString("..."));
        QTest::keyClick(page, Qt::Key_F9, Qt::ControlModifier);
        AppSettings result = dialog.appSettings();
        QVERIFY(result.shortcuts.bindings(ShortcutAction::OpenRom)[3] == InputBinding::key(Qt::Key_F9, 0, Qt::ControlModifier));
        // The other fields of the map stayed.
        for (const ShortcutDef& def : allShortcuts()) {
            if (def.id == ShortcutAction::OpenRom)
                continue;
            QVERIFY(result.shortcuts.bindings(def.id) == original.shortcuts.bindings(def.id));
        }
        QVERIFY(AppSettings::fromJson(result.toJson()) == result);

        // The same input on a second action is highlighted, not refused.
        clickCell(table, pause, 3);
        QTest::keyClick(page, Qt::Key_F9, Qt::ControlModifier);
        QCOMPARE(table->item(open, 3)->background().color(), QColor(230, 200, 40));
        QCOMPARE(table->item(pause, 3)->background().color(), QColor(230, 200, 40));
        result = dialog.appSettings();
        QCOMPARE(result.shortcuts.usesOf(InputBinding::key(Qt::Key_F9, 0, Qt::ControlModifier)), 2);

        // Esc clears the cell being captured.
        clickCell(table, pause, 3);
        QTest::keyClick(page, Qt::Key_Escape);
        QVERIFY(dialog.appSettings().shortcuts.bindings(ShortcutAction::PauseContinue)[3].isNone());

        // The per-row buttons: Reset puts the default back, Clear empties the action.
        auto* clear = qobject_cast<QPushButton*>(table->cellWidget(shot, ShortcutMap::kSlots + 1));
        auto* reset = qobject_cast<QPushButton*>(table->cellWidget(shot, ShortcutMap::kSlots));
        QVERIFY(clear && reset);
        clear->click();
        for (const InputBinding& b : dialog.appSettings().shortcuts.bindings(ShortcutAction::Screenshot))
            QVERIFY(b.isNone());
        reset->click();
        QVERIFY(dialog.appSettings().shortcuts.bindings(ShortcutAction::Screenshot)[0] == ShortcutMap::defaults().bindings(ShortcutAction::Screenshot)[0]);

        // Restore defaults for the page.
        standardButton(&dialog, QDialogButtonBox::RestoreDefaults)->click();
        QVERIFY(dialog.appSettings().shortcuts == ShortcutMap::defaults());

        // The saved shortcuts of the caller are what the page starts from.
        AppSettings custom;
        custom.shortcuts.clearAll();
        custom.shortcuts.set(ShortcutAction::Quit, 0, InputBinding::key(Qt::Key_Q, 0, Qt::ControlModifier));
        SettingsDialog second(m_input, m_config, custom, kGroup, Page::Shortcuts);
        QVERIFY(second.appSettings() == custom);
        QCOMPARE(second.findChild<QTableWidget*>("shortcutsTable")->item(shortcutRow(ShortcutAction::Quit), 0)->text(),
                 InputBinding::key(Qt::Key_Q, 0, Qt::ControlModifier).displayName());
    }

    void controllerEditsRoundTrip()
    {
        SettingsDialog dialog(m_input, m_config, AppSettings(), kGroup, Page::Controllers);
        dialog.resize(1000, 800);
        dialog.show();
        auto* page = dialog.findChild<ControllersPage*>();
        QVERIFY(page);
        GET(QTableWidget, table, dialog, "bindingsTable");
        const auto& actions = inputGroupDef(kGroup).actions;
        QCOMPARE(table->rowCount(), 16);
        QCOMPARE(static_cast<int>(actions.size()), 16);
        for (int row = 0; row < table->rowCount(); ++row)
            QCOMPARE(table->item(row, 0)->text(), actions[static_cast<std::size_t>(row)].label);

        // Binding a free key to slot 4 of Up.
        clickCell(table, 0, 4);
        QVERIFY(table->item(0, 4)->text().contains("Press"));
        QTest::keyClick(page, Qt::Key_F7);
        InputConfig result = dialog.inputConfig();
        QVERIFY(result.bindings(kGroup, 0, PadButton::Up)[3] == InputBinding::key(Qt::Key_F7, 0));
        QCOMPARE(table->item(0, 4)->text(), InputBinding::key(Qt::Key_F7, 0).displayName());
        // Nothing else changed.
        InputConfig expected = m_config;
        expected.assign(kGroup, 0, PadButton::Up, 3, InputBinding::key(Qt::Key_F7, 0));
        QVERIFY(result == expected);
        QVERIFY(dialog.appSettings() == AppSettings());

        // A key that drives another action moves to the new one, and the status says so.
        InputBinding taken;
        int slotOfTaken = -1;
        for (int slot = 0; slot < InputConfig::kSlots && slotOfTaken < 0; ++slot) {
            const InputBinding& b = m_config.bindings(kGroup, 0, PadButton::Down)[static_cast<std::size_t>(slot)];
            if (b.type == InputBinding::Type::Key) {
                taken = b;
                slotOfTaken = slot;
            }
        }
        QVERIFY(slotOfTaken >= 0);
        const int rowA = static_cast<int>(PadButton::A);
        clickCell(table, rowA, 3);
        QTest::keyClick(page, static_cast<Qt::Key>(taken.code));
        result = dialog.inputConfig();
        QVERIFY(result.bindings(kGroup, 0, PadButton::A)[2] == InputBinding::key(taken.code, 0));
        QVERIFY(result.bindings(kGroup, 0, PadButton::Down)[static_cast<std::size_t>(slotOfTaken)].isNone());
        QVERIFY2(dialog.findChild<QLabel*>("controllerStatus")->text().contains("moved from Down"),
                 qPrintable(dialog.findChild<QLabel*>("controllerStatus")->text()));

        // Esc cancels a capture and leaves the binding alone.
        const InputConfig before = dialog.inputConfig();
        clickCell(table, 1, 1);
        QTest::keyClick(page, Qt::Key_Escape);
        QVERIFY(dialog.inputConfig() == before);

        // The Clear button of a row, and the Clear All entry of the Edit menu.
        auto* clear = qobject_cast<QPushButton*>(table->cellWidget(0, 5));
        QVERIFY(clear);
        clear->click();
        for (const InputBinding& b : dialog.inputConfig().bindings(kGroup, 0, PadButton::Up))
            QVERIFY(b.isNone());
        QToolButton* edit = nullptr;
        QToolButton* autoAssign = nullptr;
        for (QToolButton* button : dialog.findChildren<QToolButton*>()) {
            if (button->text() == "Edit")
                edit = button;
            if (button->text() == "Auto-Assign")
                autoAssign = button;
        }
        QVERIFY(edit && autoAssign);
        edit->menu()->actions().first()->trigger();
        for (PadButton button : {PadButton::Up, PadButton::A, PadButton::Power, PadButton::TurboD})
            for (const InputBinding& b : dialog.inputConfig().bindings(kGroup, 0, button))
                QVERIFY(b.isNone());

        // Auto-assign the default keyboard into one slot, as the first column of the table.
        QMenu* slotMenu = autoAssign->menu()->actions().at(1)->menu();
        QVERIFY(slotMenu);
        slotMenu->actions().first()->trigger();
        InputConfig keyboard = InputConfig::defaults();
        keyboard.clearPlayer(kGroup, 0);
        keyboard.applyDefaultKeyboard(kGroup, 0, 1);
        QVERIFY(dialog.inputConfig() == keyboard);

        // Reset to defaults.
        standardButton(&dialog, QDialogButtonBox::RestoreDefaults)->click();
        QVERIFY(dialog.inputConfig() == m_config);

        // A controller picked by name that is not plugged in stays chosen.
        InputConfig named = m_config;
        named.setDevice(0, "Ghost pad");
        SettingsDialog second(m_input, named, AppSettings(), kGroup, Page::Controllers);
        auto* device = second.findChild<QComboBox*>("controllerDevice");
        QVERIFY(device);
        QCOMPARE(device->currentData().toString(), QString("Ghost pad"));
        QVERIFY(second.inputConfig() == named);
        device->setCurrentIndex(device->findData(QString()));
        QCOMPARE(second.inputConfig().device(0), QString());
    }

    void controllerDiagramLightsAndClicks()
    {
        SettingsDialog dialog(m_input, m_config, AppSettings(), kGroup, Page::Controllers);
        dialog.resize(1000, 800);
        dialog.show();
        auto* diagram = dialog.findChild<ControllerDiagram*>();
        QVERIFY(diagram);
        auto* table = dialog.findChild<QTableWidget*>("bindingsTable");
        QSignalSpy spy(diagram, &ControllerDiagram::buttonClicked);
        for (PadButton button : {PadButton::Up, PadButton::Left, PadButton::A, PadButton::D, PadButton::Menu, PadButton::Power}) {
            spy.clear();
            QTest::mouseClick(diagram, Qt::LeftButton, {}, diagram->buttonPosition(button).toPoint());
            QCOMPARE(spy.count(), 1);
            QCOMPARE(spy.first().first().value<PadButton>(), button);
            QCOMPARE(table->currentRow(), static_cast<int>(button));
        }
        // A click on the plastic selects nothing.
        spy.clear();
        QTest::mouseClick(diagram, Qt::LeftButton, {}, QPoint(diagram->width() / 2, diagram->height() / 2 - 20));
        QCOMPARE(spy.count(), 0);

        std::array<bool, kPadButtonCount> pressed{};
        QImage idle = diagram->grab().toImage();
        pressed[static_cast<std::size_t>(PadButton::B)] = true;
        diagram->setPressed(pressed);
        QVERIFY(diagram->isPressed(PadButton::B));
        QVERIFY(!diagram->isPressed(PadButton::A));
        QImage lit = diagram->grab().toImage();
        QVERIFY(idle != lit);
        const QPoint b = diagram->buttonPosition(PadButton::B).toPoint();
        QVERIFY(idle.pixelColor(b.x() + 7, b.y() + 7) != lit.pixelColor(b.x() + 7, b.y() + 7));
    }

    void renderEveryPage()
    {
        const char* const names[] = {"general", "display", "sound", "emulation", "controllers", "shortcuts", "files"};
        AppSettings settings = sample();
        settings.palette = PaletteChoice::Custom;
        for (int page = 0; page < 7; ++page) {
            SettingsDialog dialog(m_input, m_config, settings, kGroup, static_cast<Page>(page));
            dialog.resize(1000, 860);
            dialog.show();
            QApplication::processEvents();
            if (page == 4) {
                auto* diagram = dialog.findChild<ControllerDiagram*>();
                std::array<bool, kPadButtonCount> pressed{};
                pressed[static_cast<std::size_t>(PadButton::Right)] = true;
                pressed[static_cast<std::size_t>(PadButton::C)] = true;
                pressed[static_cast<std::size_t>(PadButton::Sound)] = true;
                diagram->setPressed(pressed);
            }
            const QImage image = dialog.grab().toImage();
            QVERIFY(!image.isNull());
            QVERIFY(image.save(QString("%1/settings_%2.png").arg(kShots, names[page])));
            // Nothing the page offers is hidden by a layout that squeezes it: no control is clipped below its minimum size hint.
            for (QWidget* child : dialog.findChildren<QWidget*>()) {
                if (!child->isVisible() || qobject_cast<QScrollArea*>(child) || child->objectName().startsWith("qt_"))
                    continue;
                if (qobject_cast<QCheckBox*>(child) || qobject_cast<QComboBox*>(child) || qobject_cast<QSpinBox*>(child)) {
                    QVERIFY2(child->width() >= child->minimumSizeHint().width(),
                             qPrintable(QString("%1 on page %2 is narrower than it needs").arg(child->metaObject()->className()).arg(page)));
                }
            }
        }
    }
};

// The offscreen platform of a static Qt finds no fonts of its own; the pages are only readable in the screenshots with
// some. A few files copied into a folder of their own: the whole of C:/Windows/Fonts makes the text come out garbled.
int main(int argc, char** argv)
{
    QTemporaryDir fonts;
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR") && fonts.isValid()) {
        for (const char* file : {"segoeui.ttf", "segoeuib.ttf", "seguisym.ttf"})
            QFile::copy(QString("C:/Windows/Fonts/") + file, fonts.filePath(file));
        qputenv("QT_QPA_FONTDIR", fonts.path().toLocal8Bit());
    }
#endif
    QApplication app(argc, argv);
    QApplication::setFont(QFont("Segoe UI", 9));
    SettingsDialogTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "SettingsDialogTests.moc"
