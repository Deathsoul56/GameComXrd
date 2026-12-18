#include "MainWindow.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>
#include <thread>

#include "AppPaths.h"
#include "Icons.h"
#include "LibraryPage.h"
#include "OsdOverlay.h"
#include "RomInfo.h"
#include "SettingsDialog.h"
#include "StateFile.h"
#include "StatePreviewDialog.h"
#include "Theme.h"

namespace {

constexpr int kVolumeStep = 5;
constexpr int kMaxRecent = 10;
constexpr int kJoystickPollMs = 8;
constexpr int kOverlayPollMs = 200;
constexpr qint64 kOopsAfterMs = 300'000; // an automatic snapshot before a reset when nothing was saved for this long
constexpr int kThumbnailWidth = 160;
constexpr int kSpeedStepPercent = 10;
constexpr std::uint32_t kKnownBiosCrc = 0xE235A589u; // external.bin of the retail console

bool isDown(const QKeyEvent* event) { return event->type() == QEvent::KeyPress; }

// The console's own bit for each button of the frontend's pad order.
constexpr std::uint16_t kCoreButtons[kConsoleButtonCount] = {
    gamecom::BtnUp,   gamecom::BtnDown, gamecom::BtnLeft,  gamecom::BtnRight, gamecom::BtnA,     gamecom::BtnB,
    gamecom::BtnC,    gamecom::BtnD,    gamecom::BtnMenu,  gamecom::BtnSound, gamecom::BtnPause, gamecom::BtnPower,
};

}

MainWindow::MainWindow()
    : QMainWindow(nullptr)
    , m_video(new VideoWidget(this))
    , m_library(new LibraryPage(this))
    , m_central(new QStackedWidget(this))
{
    setWindowTitle("GameComXrd");
    // The library is what is shown while no game is open; the picture takes over when one starts.
    m_central->addWidget(m_library);
    m_central->addWidget(m_video);
    setCentralWidget(m_central);
    connect(m_library, &LibraryPage::gameActivated, this, [this](const QString& path) { openGame(path); });
    connect(m_library, &LibraryPage::message, this, [this](const QString& text) { statusBar()->showMessage(text, 6000); });
    connect(m_library, &LibraryPage::folderChosen, this, [this](const QString& folder) {
        if (!m_settings.libraryFolders.contains(folder))
            m_settings.libraryFolders << folder;
        commitSettings("Library folder added");
    });
    connect(m_video, &VideoWidget::stylusChanged, this, &MainWindow::onStylus);
    connect(m_video, &VideoWidget::pointerMoved, this, &MainWindow::onPointerMoved);
    connect(m_video, &VideoWidget::pointerLeft, this, &MainWindow::onPointerLeft);
    setFocusPolicy(Qt::StrongFocus);
    resize(900, 760);

    m_host.setVideoCallback([this](const QImage& frame, double aspect) { m_video->submitFrame(frame, aspect); });
    m_host.setAudioCallback([this](const int16_t* samples, size_t frames) {
        if (!m_audio)
            return;
        if (m_emu) {
            if (m_emu->stepping() && m_muteStepping.load(std::memory_order_relaxed))
                return;
            if (m_emu->fastForward() && m_muteFastForward.load(std::memory_order_relaxed))
                return;
        }
        // The console is mono; the output device takes the same sample on both channels.
        static thread_local std::vector<int16_t> stereo;
        stereo.resize(frames * 2);
        for (size_t i = 0; i < frames; ++i)
            stereo[i * 2] = stereo[i * 2 + 1] = samples[i];
        m_audio->push(stereo.data(), frames);
    });

    AudioOutput::playbackDevices(); // listed now, while no game is playing
    createMenus();

    QString configError;
    m_input.setConfig(InputConfig::load(AppPaths::inputConfigPath(), &configError));
    QString settingsError;
    m_settings = AppSettings::load(AppPaths::settingsPath(), &settingsError);
    m_backgroundPads = m_settings.backgroundGamepad;
    loadSession();
    AppPaths::setFiles(m_settings);
    applySettings();
    if (configError.isEmpty())
        configError = settingsError;
    if (!configError.isEmpty()) {
        statusBar()->showMessage(configError);
        m_video->osd()->post(configError);
    }

    m_saveTimer.setSingleShot(false);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { flushSaveRam(false); });
    m_overlayTimer.setInterval(kOverlayPollMs);
    connect(&m_overlayTimer, &QTimer::timeout, this, &MainWindow::updateOverlays);
    m_overlayTimer.start();
    m_playTimer.setInterval(60000);
    connect(&m_playTimer, &QTimer::timeout, this, &MainWindow::commitPlayTime);
    m_playTimer.start();
    m_joystickTimer.setInterval(kJoystickPollMs);
    connect(&m_joystickTimer, &QTimer::timeout, this, &MainWindow::pollShortcutJoysticks);
    m_joystickTimer.start();

    // Shortcuts are matched by key and exact modifiers here, not by QAction, so that hold actions, four bindings
    // per action and gamepad inputs all work the same way.
    qApp->installEventFilter(this);
    loadBios();
    updateActions();
}

MainWindow::~MainWindow()
{
    qApp->removeEventFilter(this);
}

// ------------------------------------------------------------------------------------------------------ BIOS

bool MainWindow::loadBios()
{
    QString error;
    if (QFile::exists(AppPaths::biosPath()) && m_host.loadBios(AppPaths::biosPath(), &error)) {
        return true;
    }
    if (error.isEmpty())
        error = QString("The console's BIOS was not found at %1").arg(QDir::toNativeSeparators(AppPaths::biosPath()));
    return askForBios(error);
}

bool MainWindow::askForBios(const QString& reason)
{
    // Said once the window is up, so that it appears over something.
    QTimer::singleShot(0, this, [this, reason] {
        QMessageBox box(QMessageBox::Information, "GameComXrd",
                        reason + QString("\n\nGameComXrd needs the Game.com's external BIOS (a 256 KB file, usually called external.bin) "
                                         "renamed to boot.rom in %1.\nThe BIOS is not included: it has to come from your own console.\n\n"
                                         "Choose the file now and it will be copied there.")
                                     .arg(QDir::toNativeSeparators(AppPaths::biosDir())),
                        QMessageBox::NoButton, this);
        QPushButton* choose = box.addButton("Choose BIOS File...", QMessageBox::AcceptRole);
        box.addButton("Later", QMessageBox::RejectRole);
        box.exec();
        if (box.clickedButton() != choose)
            return;
        const QString path = QFileDialog::getOpenFileName(this, "Choose the Game.com BIOS (external.bin)", m_lastDir, "BIOS (*.bin *.rom);;All files (*)");
        if (path.isEmpty())
            return;
        QString error;
        QFile::remove(AppPaths::biosPath());
        if (!QFile::copy(path, AppPaths::biosPath())) {
            QMessageBox::warning(this, "GameComXrd", QString("Could not copy the file to %1").arg(QDir::toNativeSeparators(AppPaths::biosPath())));
            return;
        }
        if (!m_host.loadBios(AppPaths::biosPath(), &error)) {
            QFile::remove(AppPaths::biosPath());
            QMessageBox::warning(this, "GameComXrd", error);
            return;
        }
        if (m_host.core().biosCrc32() != kKnownBiosCrc)
            showMessage("This BIOS is not the retail one the emulator was tested with; it may not work");
        else
            showMessage("BIOS installed");
        updateActions();
    });
    return false;
}

// ---------------------------------------------------------------------------------------------------- menus

void MainWindow::createMenus()
{
    createFileMenu();
    createEmulationMenu();
    createViewMenu();
    createOptionsMenu();
    QMenu* helpMenu = menuBar()->addMenu("&Help");
    helpMenu->addAction("&About...", this, [this] {
        QMessageBox::about(this, "About GameComXrd",
                           QString("<b>GameComXrd %1</b> <s>sex edition</s><br>A Tiger Game.com emulator. It runs the console's own "
                                   "logic, the SM8521 CPU, LCD controller and sound, translated from the MiSTer core's RTL with Verilator. "
                                   "Twin of snes9xrd and Xfusion.<br><br>Model: %2<br><br>"
                                   "GPL-3.0-or-later. The RTL is (c) Jamie Blanks (GPL-2.0-or-later). "
                                   "The BIOS and games are not included. Game.com is a trademark of Tiger Electronics.")
                               .arg(QCoreApplication::applicationVersion(), GameComHost::coreVersion()));
    });
}

void MainWindow::createFileMenu()
{
    QMenu* menu = menuBar()->addMenu("&File");
    const auto add = [this, menu](ShortcutAction id, const QString& text, auto&& handler) {
        QAction* action = menu->addAction(text, this, handler);
        m_actions[id] = action;
        m_actionTexts[id] = text;
        return action;
    };
    setThemedActionIcon(add(ShortcutAction::OpenRom, "&Open File...", [this] { promptOpenGame(); }), "open");
    m_recentMenu = menu->addMenu("Recent Files");
    connect(m_recentMenu, &QMenu::aboutToShow, this, &MainWindow::populateRecentMenu);
    menu->addAction("Start the &Console without a Cartridge", this, [this] { bootBiosMenu(); });
    menu->addSeparator();

    m_saveMenu = menu->addMenu("Save Game Position");
    populatePositionMenu(m_saveMenu, true);
    m_loadMenu = menu->addMenu("Load Game Position");
    populatePositionMenu(m_loadMenu, false);
    QAction* savePreview = menu->addAction("Save with Preview", this, [this] { showStatePreview(true); });
    QAction* loadPreview = menu->addAction("Load with Preview", this, [this] { showStatePreview(false); });
    menu->addSeparator();

    QMenu* other = menu->addMenu("Save &Other");
    QAction* screenshot = other->addAction("Save Screenshot", this, [this] { takeScreenshot(); });
    m_actions[ShortcutAction::Screenshot] = screenshot;
    m_actionTexts[ShortcutAction::Screenshot] = "Save Screenshot";
    QAction* sram = other->addAction("Save Game Memory (NVRAM)", this, [this] { saveSramNow(); });
    m_romInfoAction = menu->addAction("ROM &Information...", this, [this] { showRomInfo(); });
    menu->addSeparator();

    QAction* reset = add(ShortcutAction::Reset, "&Reset Game", [this] { resetGame(false); });
    setThemedActionIcon(reset, "refresh");
    m_closeAction = menu->addAction("&Close Game", this, [this] { closeGame(); });
    setThemedActionIcon(m_closeAction, "exit");
    setThemedActionIcon(add(ShortcutAction::Quit, "E&xit", [this] { close(); }), "exit");

    m_gameActions = {screenshot, sram, m_romInfoAction, reset, m_closeAction};
    m_stateActions.push_back(savePreview);
    m_stateActions.push_back(loadPreview);
}

void MainWindow::populatePositionMenu(QMenu* menu, bool saving)
{
    for (int bank = 0; bank < 10; ++bank) {
        QMenu* bankMenu = menu->addMenu(QString("Bank #%1").arg(bank));
        for (int slot = 0; slot < 10; ++slot) {
            const int position = bank * 10 + slot;
            QAction* action = bankMenu->addAction(QString("Slot #%1").arg(slot), this, [this, position, saving] {
                if (saving)
                    saveStateToSlot(position);
                else
                    loadStateFromSlot(position);
            });
            m_stateActions.push_back(action);
        }
    }
    menu->addSeparator();
    if (!saving) {
        m_stateActions.push_back(menu->addAction("Oops File", this, [this] { loadOopsState(); }));
        menu->addSeparator();
    }
    QAction* select = menu->addAction("Select File", this, [this, saving] {
        if (!stateOperationsAvailable())
            return;
        ++m_dialogPause;
        updatePause();
        const QString filter = "Save States (*.state);;All Files (*)";
        const QString folder = AppPaths::statesDir(m_romDir);
        const QString path = saving ? QFileDialog::getSaveFileName(this, "Choose a State File", folder, filter)
                                    : QFileDialog::getOpenFileName(this, "Choose a State File", folder, filter);
        --m_dialogPause;
        updatePause();
        if (path.isEmpty())
            return;
        if (saving)
            saveStateToFile(path);
        else
            loadStateFromFile(path);
    });
    m_stateActions.push_back(select);
}

void MainWindow::createEmulationMenu()
{
    QMenu* menu = menuBar()->addMenu("&Emulation");
    m_pauseAction = menu->addAction("&Pause", this, [this] { setManualPause(!m_manualPause); });
    setThemedActionIcon(m_pauseAction, "pause");
    m_actions[ShortcutAction::PauseContinue] = m_pauseAction;
    m_actionTexts[ShortcutAction::PauseContinue] = "&Pause";
    m_pauseUnfocusedAction = menu->addAction("Pause &When Inactive");
    m_pauseUnfocusedAction->setCheckable(true);
    connect(m_pauseUnfocusedAction, &QAction::triggered, this, [this](bool on) {
        m_settings.pauseWhenUnfocused = on;
        commitSettings(on ? "Pause when inactive: on" : "Pause when inactive: off");
    });
    QAction* frameAdvance = menu->addAction("&Frame Advance", this, [this] { trigger(ShortcutAction::FrameAdvance); });
    m_actions[ShortcutAction::FrameAdvance] = frameAdvance;
    m_actionTexts[ShortcutAction::FrameAdvance] = "&Frame Advance";
    QAction* fast = menu->addAction("Fast-&Forward", this, [this] { trigger(ShortcutAction::ToggleFastForward); });
    m_actions[ShortcutAction::ToggleFastForward] = fast;
    m_actionTexts[ShortcutAction::ToggleFastForward] = "Fast-&Forward";
    menu->addSeparator();
    QAction* reset = menu->addAction("Rese&t", this, [this] { resetGame(false); });
    setThemedActionIcon(reset, "refresh");
    QAction* hardReset = menu->addAction("&Power Cycle", this, [this] { resetGame(true); });
    setThemedActionIcon(hardReset, "reset");
    m_actions[ShortcutAction::PowerCycle] = hardReset;
    m_actionTexts[ShortcutAction::PowerCycle] = "&Power Cycle";
    m_gameActions.push_back(m_pauseAction);
    m_gameActions.push_back(frameAdvance);
    m_gameActions.push_back(fast);
    m_gameActions.push_back(reset);
    m_gameActions.push_back(hardReset);
}

void MainWindow::createViewMenu()
{
    QMenu* menu = menuBar()->addMenu("&View");
    QMenu* size = menu->addMenu("&Set Size");
    for (int multiple = 1; multiple <= 6; ++multiple)
        size->addAction(QString("&%1x").arg(multiple), this, [this, multiple] { resizeToMultiple(multiple); });
    menu->addSeparator();
    QAction* refresh = menu->addAction("&Refresh Library\tF5", this, [this] { m_library->refresh(); });
    refresh->setToolTip("Scan the library folders again (F5 while the library is shown)");
    menu->addSeparator();
    QAction* fullscreen = menu->addAction("&Fullscreen", this, [this] { toggleFullscreen(); });
    setThemedActionIcon(fullscreen, "fullscreen");
    m_actions[ShortcutAction::ToggleFullscreen] = fullscreen;
    m_actionTexts[ShortcutAction::ToggleFullscreen] = "&Fullscreen";
}

void MainWindow::createOptionsMenu()
{
    QMenu* menu = menuBar()->addMenu("&Options");
    const char* const labels[] = {"&General...", "&Display...", "&Sound...", "&Emulation...", "&Controllers...", "Shortcu&ts...", "&Files..."};
    const char* const icons[] = {"settings", "display", "sound", "emulation", "joypad", "keyboard", "folders"};
    for (int page = 0; page < 7; ++page)
        setThemedActionIcon(menu->addAction(labels[page], this, [this, page] { openSettings(page); }), icons[page]);
}

void MainWindow::refreshMenuHints()
{
    for (const auto& [id, action] : m_actions) {
        QString hint;
        for (const InputBinding& binding : m_settings.shortcuts.bindings(id)) {
            if (!binding.isNone()) {
                hint = binding.displayName();
                break;
            }
        }
        const QString base = m_actionTexts[id];
        action->setText(hint.isEmpty() ? base : base + "\t" + hint);
    }
}

void MainWindow::populateRecentMenu()
{
    m_recentMenu->clear();
    if (m_recent.isEmpty()) {
        m_recentMenu->addAction("No recent files")->setEnabled(false);
        return;
    }
    for (int i = 0; i < m_recent.size(); ++i) {
        const QString path = m_recent[i];
        m_recentMenu->addAction(QString("&%1: %2").arg(i).arg(QDir::toNativeSeparators(path)), this, [this, path] { openGame(path); });
    }
    m_recentMenu->addSeparator();
    m_recentMenu->addAction("Clear Recent Files", this, [this] {
        m_recent.clear();
        saveSession();
    });
}

// ----------------------------------------------------------------------------------------------- shortcuts

bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease)
        return QMainWindow::eventFilter(watched, event);

    // Only the main window reacts: dialogs (the settings capture, file choosers) keep their own keys.
    auto* widget = qobject_cast<QWidget*>(watched);
    if (!widget || widget->window() != this || QApplication::activeWindow() != this)
        return false;
    auto* keyEvent = static_cast<QKeyEvent*>(event);
    if (keyEvent->key() == Qt::Key_unknown)
        return false;
    // Typing in the library search is typing, not shortcuts.
    if (qobject_cast<QLineEdit*>(QApplication::focusWidget()))
        return false;
    // While the library is what is shown, plain keys belong to it: letters search the list, and F5 scans the folders
    // again instead of loading a state.
    if (m_central->currentWidget() == m_library) {
        const bool chorded = keyEvent->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
        const bool functionKey = keyEvent->key() >= Qt::Key_F1 && keyEvent->key() <= Qt::Key_F35;
        if (keyEvent->key() == Qt::Key_F5 && !chorded && !(keyEvent->modifiers() & Qt::ShiftModifier)) {
            if (isDown(keyEvent) && !keyEvent->isAutoRepeat())
                m_library->refresh();
            return true;
        }
        if (!chorded && !functionKey)
            return false;
    }
    const bool down = isDown(keyEvent);

    // Keys that are not Windows-polled (other platforms) still reach the pad through here.
    if (!keyEvent->isAutoRepeat())
        m_input.setKeyDown(keyEvent->key(), down);

    // Releasing a key ends the hold actions it started, whatever modifiers are down by then. While a key is held the
    // system repeats it, and Qt reports each repeat as a release followed by a press, both flagged auto-repeat.
    if (!down) {
        const auto held = m_heldByKey.find(keyEvent->key());
        if (keyEvent->isAutoRepeat())
            return held != m_heldByKey.end();
        if (held != m_heldByKey.end()) {
            for (ShortcutAction action : held->second)
                setHold(action, false);
            m_heldByKey.erase(held);
            return true;
        }
        return false;
    }
    if (keyEvent->isAutoRepeat())
        return (keyEvent->key() == Qt::Key_Escape && isFullScreen()) || m_heldByKey.contains(keyEvent->key());

    // Esc leaves fullscreen and cannot be rebound.
    if (keyEvent->key() == Qt::Key_Escape && isFullScreen()) {
        toggleFullscreen();
        return true;
    }
    const std::vector<ShortcutAction> matches = m_settings.shortcuts.matchKey(keyEvent->key(), static_cast<int>(keyEvent->modifiers()));
    for (ShortcutAction action : matches) {
        if (shortcutDef(action).hold) {
            m_heldByKey[keyEvent->key()].push_back(action);
            setHold(action, true);
        } else {
            trigger(action);
        }
    }
    return !matches.empty();
}

void MainWindow::rebuildJoystickShortcuts()
{
    m_joystickActions.clear();
    for (const ShortcutDef& def : allShortcuts()) {
        for (const InputBinding& binding : m_settings.shortcuts.bindings(def.id)) {
            if (!binding.isNone() && binding.type != InputBinding::Type::Key) {
                m_joystickActions.push_back(def.id);
                break;
            }
        }
    }
}

void MainWindow::pollShortcutJoysticks()
{
    if (m_joystickActions.empty())
        return;
    const bool allowed = (isActiveWindow() && QApplication::activeModalWidget() == nullptr) || (m_settings.backgroundGamepad && QApplication::activeModalWidget() == nullptr);
    for (ShortcutAction action : m_joystickActions) {
        bool down = false;
        if (allowed) {
            for (const InputBinding& binding : m_settings.shortcuts.bindings(action)) {
                if (!binding.isNone() && binding.type != InputBinding::Type::Key && m_input.joystickDown(binding)) {
                    down = true;
                    break;
                }
            }
        }
        bool& was = m_joyDown[static_cast<std::size_t>(action)];
        if (down && !was) {
            if (shortcutDef(action).hold)
                setHold(action, true);
            else
                trigger(action);
        } else if (!down && was && shortcutDef(action).hold) {
            setHold(action, false);
        }
        was = down;
    }
}

void MainWindow::setHold(ShortcutAction action, bool down)
{
    if (action == ShortcutAction::FastForward) {
        m_fastForwardHeld = down;
        updateAudioMode();
    }
}

void MainWindow::trigger(ShortcutAction action)
{
    const int index = static_cast<int>(action);
    if (index >= static_cast<int>(ShortcutAction::QuickSave0) && index < static_cast<int>(ShortcutAction::QuickSave0) + kQuickSlots) {
        saveStateToSlot(index - static_cast<int>(ShortcutAction::QuickSave0));
        return;
    }
    if (index >= static_cast<int>(ShortcutAction::QuickLoad0) && index < static_cast<int>(ShortcutAction::QuickLoad0) + kQuickSlots) {
        loadStateFromSlot(index - static_cast<int>(ShortcutAction::QuickLoad0));
        return;
    }
    switch (action) {
    case ShortcutAction::OpenRom: promptOpenGame(); break;
    case ShortcutAction::ToggleFastForward:
        m_fastForwardToggled = !m_fastForwardToggled;
        updateAudioMode();
        showMessage(m_fastForwardToggled ? "Fast-forward: on" : "Fast-forward: off");
        break;
    case ShortcutAction::PauseContinue:
        if (m_emu)
            setManualPause(!m_manualPause);
        break;
    case ShortcutAction::Reset:
        if (m_emu)
            resetGame(false);
        break;
    case ShortcutAction::PowerCycle:
        if (m_emu)
            resetGame(true);
        break;
    case ShortcutAction::Quit: close(); break;
    case ShortcutAction::ToggleFullscreen: toggleFullscreen(); break;
    case ShortcutAction::Screenshot: takeScreenshot(); break;
    case ShortcutAction::SaveState: saveStateToSlot(m_currentSlot, true); break;
    case ShortcutAction::LoadState: loadStateFromSlot(m_currentSlot, true); break;
    case ShortcutAction::UndoState: loadUndoState(); break;
    case ShortcutAction::IncreaseSlot: setCurrentSlot(m_currentSlot + 1); break;
    case ShortcutAction::DecreaseSlot: setCurrentSlot(m_currentSlot - 1); break;
    case ShortcutAction::SpeedUp: changeSpeed(1); break;
    case ShortcutAction::SpeedDown: changeSpeed(-1); break;
    case ShortcutAction::FrameAdvance:
        if (m_emu) {
            setManualPause(true);
            m_emu->stepFrame();
        }
        break;
    case ShortcutAction::Mute: toggleMute(); break;
    case ShortcutAction::VolumeDown: adjustVolume(-kVolumeStep); break;
    case ShortcutAction::VolumeUp: adjustVolume(kVolumeStep); break;
    default: break;
    }
}

// -------------------------------------------------------------------------------------------------- session

void MainWindow::loadSession()
{
    QFile file(AppPaths::configDir() + "/session.json");
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject object = QJsonDocument::fromJson(file.readAll()).object();
    for (const QJsonValue value : object.value("recent").toArray())
        if (m_recent.size() < kMaxRecent)
            m_recent << value.toString();
    m_lastDir = object.value("last_dir").toString();
    const int width = object.value("width").toInt();
    const int height = object.value("height").toInt();
    if (width >= 320 && height >= 240)
        resize(width, height);
}

void MainWindow::saveSession() const
{
    QJsonObject object{{"version", 1}, {"recent", QJsonArray::fromStringList(m_recent)}, {"last_dir", m_lastDir}};
    if (!isFullScreen() && !isMaximized()) {
        object.insert("width", width());
        object.insert("height", height());
    }
    QSaveFile file(AppPaths::configDir() + "/session.json");
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
        file.commit();
    }
}

void MainWindow::addRecent(const QString& path)
{
    m_recent.removeAll(path);
    m_recent.prepend(path);
    while (m_recent.size() > kMaxRecent)
        m_recent.removeLast();
    saveSession();
}

// ------------------------------------------------------------------------------------------------- window

void MainWindow::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::ActivationChange) {
        m_windowActive = isActiveWindow();
        m_backgroundPads = m_settings.backgroundGamepad;
        if (!m_windowActive) {
            m_input.clearKeys();
            // Not when one of our own dialogs took the focus: only when the whole application lost it.
            m_focusPause = m_settings.pauseWhenUnfocused && QGuiApplication::applicationState() != Qt::ApplicationActive;
        } else {
            m_focusPause = false;
        }
        updatePause();
    } else if (event->type() == QEvent::WindowStateChange) {
        m_minimizedPause = isMinimized();
        updatePause();
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    closeGame();
    saveSession();
    event->accept();
}

// ------------------------------------------------------------------------------------------------ games

void MainWindow::promptOpenGame()
{
    ++m_dialogPause;
    updatePause();
    const QString path = QFileDialog::getOpenFileName(this, "Open a game", m_lastDir, romFileDialogFilter());
    --m_dialogPause;
    updatePause();
    if (!path.isEmpty())
        openGame(path);
}

void MainWindow::openGame(const QString& path)
{
    if (!m_host.hasBios()) {
        askForBios("The BIOS is missing, so no game can start.");
        return;
    }
    if (!systemForFile(path)) {
        QMessageBox::warning(this, "GameComXrd", QString("Unrecognized game format: %1\n\nGame.com cartridges are .bin or .tgc files, or a .zip holding one.")
                                                     .arg(QDir::toNativeSeparators(path)));
        return;
    }

    closeGame();
    m_lastDir = QFileInfo(path).absolutePath();
    m_romDir = m_lastDir;
    m_libraryId = GameSaves::fingerprint(path);

    const QString saveDir = AppPaths::savesDir(m_romDir);
    m_saves = std::make_unique<GameSaves>(saveDir, AppPaths::statesDir(m_romDir), path);
    if (!m_saves->warning().isEmpty())
        QMessageBox::warning(this, "GameComXrd", m_saves->warning() + "\n\nA new index will be started; the old one is kept as saves.json.bad.");

    QString error;
    if (!m_host.loadGame(path, &error)) {
        QMessageBox::critical(this, "GameComXrd", error);
        m_saves.reset();
        return;
    }

    m_gamePath = path;
    m_biosMenuRunning = false;
    applyView();
    m_lastSaveRam.clear();
    m_saveRamLocked = false;
    m_saveWriteFailing = false;
    m_lastStateActivityMs = QDateTime::currentMSecsSinceEpoch();
    m_manualPause = false;
    m_fastForwardHeld = false;
    m_fastForwardToggled = false;
    // The console starts with its memory as the last session left it, then powers on.
    loadSaveRam();
    m_host.setClock(QDateTime::currentDateTime());
    m_host.setStopScreenSkipped(m_settings.skipStopScreen);
    m_host.setSkipBios(m_settings.skipBios);
    m_host.setBootCacheDir(AppPaths::bootCacheDir());
    applyModem();
    prepareBootCache();
    m_host.reset(true);

    m_audio = std::make_unique<AudioOutput>(m_host.avInfo().sampleRate, m_settings.audioDevice, m_settings.playbackRate);
    m_emu = std::make_unique<EmuThread>(m_host, m_audio.get(), [this] { pollInput(); });
    updateSpeed();
    updateAudioMode();
    m_emu->start();
    if (m_settings.sramInterval > 0)
        m_saveTimer.start(m_settings.sramInterval * 1000);

    m_central->setCurrentWidget(m_video);
    addRecent(path);
    setWindowTitle(QString("GameComXrd - %1").arg(QFileInfo(path).completeBaseName()));
    updateActions();
    updatePause();
    setFocus();

    if (m_settings.showRomInfo)
        showMessage(startText(path));
    if (m_settings.fullscreenOnOpen && !isFullScreen())
        toggleFullscreen();
    if (m_settings.saveStateOnClose && QFile::exists(m_saves->resumeStatePath()))
        loadStateFromFile(m_saves->resumeStatePath());
}

void MainWindow::bootBiosMenu()
{
    if (!m_host.hasBios()) {
        askForBios("The BIOS is missing.");
        return;
    }
    closeGame();
    QString error;
    m_host.setClock(QDateTime::currentDateTime());
    m_host.setStopScreenSkipped(m_settings.skipStopScreen);
    m_host.setSkipBios(false);
    if (!m_host.bootBios(&error)) {
        QMessageBox::warning(this, "GameComXrd", error);
        return;
    }
    m_gamePath.clear();
    m_libraryId.clear();
    m_biosMenuRunning = true;
    applyView();
    m_manualPause = false;
    m_audio = std::make_unique<AudioOutput>(m_host.avInfo().sampleRate, m_settings.audioDevice, m_settings.playbackRate);
    m_emu = std::make_unique<EmuThread>(m_host, m_audio.get(), [this] { pollInput(); });
    updateSpeed();
    updateAudioMode();
    m_emu->start();
    m_central->setCurrentWidget(m_video);
    setWindowTitle("GameComXrd - Console");
    updateActions();
    updatePause();
    setFocus();
}

// The message snes9xrd shows for a ROM, for this game (RomInfo.h).
QString MainWindow::startText(const QString& path) const
{
    StartInfo info;
    const gamecom::CartInfo& cart = m_host.cartInfo();
    info.size = sizeText(static_cast<qint64>(cart.size));
    info.crc = cart.crc32;
    info.hasCrc = true;
    info.title = cart.title.empty() ? QFileInfo(path).completeBaseName() : QString::fromStdString(cart.title);
    info.layout = cart.headerFound ? (cart.base == 0 ? "padded" : "raw") : "unknown layout";
    info.sram = m_host.saveRam().isEmpty() ? QString("none") : QString("8KB");
    return startMessage(info);
}

bool MainWindow::closeGame()
{
    if (!m_emu && !m_host.hasGame() && !m_biosMenuRunning)
        return true;

    // The resume state is taken while the console is still running; the thread is stopped right after.
    if (m_settings.saveStateOnClose && m_emu && m_saves) {
        QByteArray state;
        QString error;
        if (captureState(&state, &error)) {
            if (!m_saves->claim(&error) || !writeState(m_saves->resumeStatePath(), state))
                QMessageBox::warning(this, "GameComXrd", "Could not save the state for the next time: " + error);
        }
    }

    trackPlayTime(false);
    commitPlayTime();
    m_saveTimer.stop();
    m_emu.reset();
    flushSaveRam(true);
    m_host.unloadGame();
    m_audio.reset();
    m_saves.reset();
    m_biosMenuRunning = false;
    m_manualPause = false;
    m_video->clear();
    m_video->osd()->setIndicators(false, false, false);
    m_central->setCurrentWidget(m_library);
    m_library->focusList();
    m_gamePath.clear();
    setWindowTitle("GameComXrd");
    updateActions();
    return true;
}

void MainWindow::resetGame(bool powerCycle)
{
    if (!m_emu)
        return;
    maybeSaveOops();
    m_lastStateActivityMs = QDateTime::currentMSecsSinceEpoch();
    m_emu->withCore([this, powerCycle] {
        m_host.setStopScreenSkipped(m_settings.skipStopScreen);
        m_host.setSkipBios(m_settings.skipBios);
        m_host.reset(powerCycle);
    });
    if (m_manualPause)
        setManualPause(false);
    showMessage(powerCycle ? "Power cycle" : "Reset");
}

void MainWindow::applyModem()
{
    QStringList rejected;
    const auto apply = [&] { rejected = m_host.setModem(m_settings.modemEnabled, m_settings.modemBaud, m_settings.phoneBook); };
    if (m_emu)
        m_emu->withCore(apply);
    else
        apply();

    ModemBridge* modem = m_host.modem();
    if (modem && modem != m_modemShown) {
        m_modemShown = modem;
        connect(modem, &ModemBridge::status, this, [this](const QString& message) { showMessage(message); });
    }
    if (!rejected.isEmpty())
        showMessage(QString("Phone book: %1 line(s) ignored (use number=host:port)").arg(rejected.size()));
}

void MainWindow::prepareBootCache()
{
    if (!m_settings.skipBios || m_host.hasBootCache())
        return;

    QProgressDialog progress("Preparing a quick start for this game (only the first time)...", QString(), 0, 0, this);
    progress.setWindowTitle("GameComXrd");
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.show();

    QString error;
    bool ok = false;
    std::atomic<bool> done{false};
    std::thread worker([&] {
        ok = m_host.buildBootCache(&error);
        done = true;
    });
    while (!done) {
        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 50);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    worker.join();
    progress.close();
    if (!ok)
        QMessageBox::warning(this, "GameComXrd", "The BIOS start-up cannot be skipped for this game, so it will start the normal way.\n\n" + error);
}

void MainWindow::showRomInfo()
{
    if (!m_saves || m_gamePath.isEmpty())
        return;
    const QFileInfo info(m_gamePath);
    const gamecom::CartInfo& cart = m_host.cartInfo();
    QMessageBox::information(
        this, "ROM Information",
        QString("Title: %1\nName in the cartridge: %2\nFile: %3\nSize: %4 bytes\nCRC32: %5\nLayout: %6\nGame id: %7\nSaves: %8\nStates: %9")
            .arg(info.completeBaseName(), (cart.title.empty() ? QString("(none)") : QString::fromStdString(cart.title)), QDir::toNativeSeparators(m_gamePath))
            .arg(cart.size)
            .arg(cart.crc32, 8, 16, QLatin1Char('0'))
            .arg(cart.headerFound ? (cart.base == 0 ? "with the 256 KB BIOS pad" : "raw (starts at the cartridge)") : "header not found")
            .arg(m_saves->gameId(), QDir::toNativeSeparators(m_saves->saveRamPath()), QDir::toNativeSeparators(AppPaths::statesDir(m_romDir))));
}

void MainWindow::takeScreenshot()
{
    if (!m_emu)
        return;
    const QImage frame = m_video->currentFrame();
    if (frame.isNull()) {
        showMessage("There is no picture to save yet");
        return;
    }
    const QString folder = AppPaths::screenshotsDir(m_romDir);
    if (!QDir().mkpath(folder)) {
        QMessageBox::warning(this, "GameComXrd", QString("Failed to take screenshot: cannot create %1").arg(folder));
        return;
    }
    const QString name = m_saves ? m_saves->baseName() : QString("console");
    const QString stem = QString("%1-%2").arg(name, QDateTime::currentDateTime().toString("yyyy-MM-dd-HH-mm-ss"));
    QString path = folder + "/" + stem + ".png";
    for (int i = 0; QFile::exists(path) && i < 1000; ++i)
        path = QString("%1/%2-%3.png").arg(folder, stem).arg(i);
    if (!frame.save(path, "PNG")) {
        QMessageBox::warning(this, "GameComXrd", QString("Failed to take screenshot: %1").arg(QDir::toNativeSeparators(path)));
        return;
    }
    showMessage(QString("Saved screenshot %1").arg(QFileInfo(path).fileName()));
}

// A save file that cannot be used as it is stays untouched for the whole session: writing the console's own memory
// over it at exit would destroy the only copy.
void MainWindow::loadSaveRam()
{
    QByteArray saved;
    QString error;
    switch (m_saves->readSaveRam(&saved, &error)) {
    case GameSaves::ReadResult::Missing:
        return;
    case GameSaves::ReadResult::Failed:
        m_saveRamLocked = true;
        QMessageBox::warning(this, "GameComXrd", error + "\n\nThe game starts without its save and the file will not be overwritten in this session.");
        return;
    case GameSaves::ReadResult::Loaded:
        break;
    }

    QString warning;
    m_host.setSaveRam(saved, &warning);
    if (saved.size() > static_cast<qsizetype>(gamecom::kNvramSize)) {
        m_saveRamLocked = true;
        QMessageBox::warning(this, "GameComXrd", QString("%1\n\nThe file will not be overwritten in this session.").arg(warning));
        return;
    }
    if (saved.size() < static_cast<qsizetype>(gamecom::kNvramSize)) {
        const QString original = m_saves->saveRamPath() + ".orig";
        if (!QFile::exists(original))
            QFile::copy(m_saves->saveRamPath(), original);
        showMessage(QString("Save file had %1 of %2 bytes; the rest starts empty (original kept as %3)")
                        .arg(saved.size()).arg(gamecom::kNvramSize).arg(QFileInfo(original).fileName()));
        return; // m_lastSaveRam stays empty, so the full-size save is written at the next flush
    }
    m_lastSaveRam = saved;
}

// Writes the console's memory when it changed. Closing the game always reports a failure; while playing, the first
// failure is reported and the write is retried quietly until it works.
void MainWindow::flushSaveRam(bool closing)
{
    if (!m_saves || m_saveRamLocked)
        return;

    QByteArray current;
    if (m_emu)
        m_emu->withCore([&] { current = m_host.saveRam(); });
    else
        current = m_host.saveRam();
    // A cartridge that never wrote anything leaves the memory as it was loaded; nothing to keep.
    if (current.isEmpty() || current == m_lastSaveRam)
        return;
    if (m_lastSaveRam.isEmpty() && std::all_of(current.begin(), current.end(), [](char c) { return c == 0; }))
        return;

    QString error;
    if (m_saves->writeSaveRam(current, &error)) {
        m_lastSaveRam = current;
        m_saveWriteFailing = false;
        return;
    }
    if (closing || !m_saveWriteFailing) {
        QMessageBox::warning(this, "GameComXrd",
                             error + (closing ? "\n\nThe progress since the last successful save is lost."
                                              : "\n\nGameComXrd will keep trying every few seconds."));
    }
    m_saveWriteFailing = true;
}

void MainWindow::saveSramNow()
{
    if (!m_emu || !m_saves)
        return;
    flushSaveRam(false);
    if (QFile::exists(m_saves->saveRamPath()))
        showMessage(QString("Saved game memory %1").arg(QFileInfo(m_saves->saveRamPath()).fileName()));
    else
        showMessage("This game has nothing to save yet");
}

// ------------------------------------------------------------------------------------------------- states

bool MainWindow::stateOperationsAvailable() const
{
    return m_emu && m_saves && m_host.supportsStates();
}

QString MainWindow::slotDescription(int slot) const
{
    if (!m_saves)
        return QString("Current slot: %1").arg(slot);
    return QString("Current slot: %1 [%2]").arg(slot).arg(QFile::exists(m_saves->statePath(slot)) ? "used" : "empty");
}

void MainWindow::setCurrentSlot(int slot)
{
    const int count = GameSaves::kMaxSlot + 1;
    m_currentSlot = ((slot % count) + count) % count;
    showMessage(slotDescription(m_currentSlot));
}

bool MainWindow::captureState(QByteArray* state, QString* error)
{
    if (!m_emu)
        return false;
    bool ok = false;
    m_emu->withCore([&] { ok = m_host.serialize(state, error); });
    return ok;
}

bool MainWindow::writeState(const QString& path, const QByteArray& state)
{
    StateHeader header;
    header.coreId = "gamecomxrd";
    header.coreName = GameComHost::coreVersion();
    header.gameId = m_saves->gameId();
    header.gameName = m_saves->baseName();
    header.system = "Game.com";
    header.created = QDateTime::currentDateTimeUtc();
    header.rawSize = state.size();
    QImage thumbnail = m_video->currentFrame();
    if (!thumbnail.isNull())
        thumbnail = thumbnail.scaledToWidth(kThumbnailWidth, Qt::SmoothTransformation);
    QString error;
    if (StateFile::write(path, header, state, thumbnail, &error))
        return true;
    QMessageBox::warning(this, "GameComXrd", QString("Could not save the state: %1").arg(error));
    return false;
}

void MainWindow::saveStateToSlot(int slot, bool confirm)
{
    if (!stateOperationsAvailable()) {
        if (m_emu)
            showMessage("States need a cartridge; the bare console has none to save into");
        return;
    }
    QString error;
    if (!m_saves->claim(&error)) {
        QMessageBox::warning(this, "GameComXrd", QString("Could not save the state: %1").arg(error));
        return;
    }
    saveStateToFile(m_saves->statePath(slot), confirm ? slot : -1);
}

void MainWindow::saveStateToFile(const QString& path, int confirmSlot)
{
    if (!stateOperationsAvailable())
        return;
    QString error;
    if (!m_saves->claim(&error)) {
        QMessageBox::warning(this, "GameComXrd", QString("Could not save the state: %1").arg(error));
        return;
    }
    if (confirmSlot >= 0 && m_settings.confirmSaveLoad && QFile::exists(path)
        && QMessageBox::question(this, "Confirm Save", QString("Overwrite existing game position in slot #%1?").arg(confirmSlot)) != QMessageBox::Yes)
        return;

    QByteArray state;
    if (!captureState(&state, &error)) {
        QMessageBox::warning(this, "GameComXrd", QString("Could not save the state: %1").arg(error));
        showMessage("Failed to save " + QFileInfo(path).fileName());
        return;
    }
    if (!writeState(path, state)) {
        showMessage("Failed to save " + QFileInfo(path).fileName());
        return;
    }
    m_lastStateActivityMs = QDateTime::currentMSecsSinceEpoch();
    showMessage(QFileInfo(path).fileName() + " saved");
}

void MainWindow::loadStateFromSlot(int slot, bool confirm)
{
    if (!stateOperationsAvailable()) {
        if (m_emu)
            showMessage("States need a cartridge");
        return;
    }
    const QString path = m_saves->statePath(slot);
    if (!QFile::exists(path)) {
        showMessage("Failed to load " + QFileInfo(path).fileName());
        return;
    }
    if (confirm && m_settings.confirmSaveLoad
        && QMessageBox::question(this, "Confirm Load", QString("Load game position from slot #%1?").arg(slot)) != QMessageBox::Yes)
        return;
    loadStateFromFile(path);
}

void MainWindow::loadOopsState()
{
    if (!stateOperationsAvailable())
        return;
    if (!QFile::exists(m_saves->oopsStatePath())) {
        QMessageBox::warning(this, "GameComXrd", "No game position file available.");
        return;
    }
    loadStateFromFile(m_saves->oopsStatePath());
}

void MainWindow::loadUndoState()
{
    if (!stateOperationsAvailable())
        return;
    const QString path = m_saves->undoStatePath();
    if (!QFile::exists(path))
        return;
    QString error;
    const auto state = StateFile::read(path, &error);
    if (!state) {
        QMessageBox::warning(this, "GameComXrd", QString("Could not undo: %1").arg(error));
        return;
    }
    // Undo goes back without making a new undo point, so it can be repeated.
    applyState(state->raw, "Undo", false);
}

void MainWindow::maybeSaveOops()
{
    if (!stateOperationsAvailable() || QDateTime::currentMSecsSinceEpoch() - m_lastStateActivityMs < kOopsAfterMs)
        return;
    QByteArray state;
    QString error;
    if (captureState(&state, &error) && m_saves->claim(&error) && writeState(m_saves->oopsStatePath(), state))
        m_lastStateActivityMs = QDateTime::currentMSecsSinceEpoch();
}

void MainWindow::loadStateFromFile(const QString& path)
{
    if (!stateOperationsAvailable())
        return;
    QString error;
    const auto state = StateFile::read(path, &error);
    if (!state) {
        QMessageBox::warning(this, "GameComXrd", QString("Could not load %1: %2").arg(QFileInfo(path).fileName(), error));
        showMessage("Failed to load " + QFileInfo(path).fileName());
        return;
    }
    if (state->header.gameId != m_saves->gameId()) {
        QMessageBox::warning(this, "GameComXrd", QString("%1 belongs to a different game and was not loaded.").arg(QFileInfo(path).fileName()));
        return;
    }
    if (state->header.coreName != GameComHost::coreVersion()) {
        QMessageBox::warning(this, "GameComXrd",
                             QString("%1 was saved with another build of the emulator core (%2, this one is %3). "
                                     "Savestates cannot be moved between builds.")
                                 .arg(QFileInfo(path).fileName(), state->header.coreName, GameComHost::coreVersion()));
        return;
    }
    maybeSaveOops();
    applyState(state->raw, QFileInfo(path).fileName() + " loaded", true);
}

// Puts a state into the console. A load first writes the current game to the undo file; if the console rejects the
// state it is put back as it was.
bool MainWindow::applyState(const QByteArray& state, const QString& what, bool makeUndo)
{
    QByteArray before;
    QString error;
    QString restoreError;
    bool loaded = false;
    bool restored = true;
    bool haveBefore = false;
    const bool paused = m_manualPause || m_focusPause || m_minimizedPause || m_dialogPause > 0;
    m_emu->withCore([&] {
        haveBefore = m_host.serialize(&before, &error);
        loaded = m_host.unserialize(state, &error);
        if (!loaded && haveBefore)
            restored = m_host.unserialize(before, &restoreError);
        // A paused game would keep showing the old picture; one frame draws the restored one.
        if (loaded && paused)
            m_host.run();
    });

    if (!loaded) {
        QMessageBox::warning(this, "GameComXrd",
                             QString("Could not load the state: %1.\n\n%2")
                                 .arg(error, restored ? "The game was left as it was."
                                                      : "The game could not be put back as it was; reset it or reopen the game."));
        return false;
    }
    if (makeUndo && haveBefore) {
        QString claimError;
        if (m_saves->claim(&claimError))
            writeState(m_saves->undoStatePath(), before);
    }
    m_lastStateActivityMs = QDateTime::currentMSecsSinceEpoch();
    if (!what.isEmpty())
        showMessage(what);
    return true;
}

void MainWindow::showStatePreview(bool saving)
{
    if (!stateOperationsAvailable())
        return;
    StatePreviewDialog dialog(*m_saves, saving, m_currentSlot / 10, this);
    connect(&dialog, &StatePreviewDialog::slotChosen, this, [this, saving, &dialog](int slot) {
        if (saving) {
            saveStateToSlot(slot, true);
            dialog.refresh();
        } else {
            loadStateFromSlot(slot, true);
            dialog.accept();
        }
    });
    dialog.exec();
}

// ------------------------------------------------------------------------------------------------ settings

void MainWindow::openSettings(int page)
{
    // The game would keep running behind the dialog, so it is held while the settings are open.
    ++m_dialogPause;
    updatePause();

    SettingsDialog dialog(m_input, m_input.config(), m_settings, m_inputGroup, static_cast<SettingsDialog::Page>(page), this);
    if (dialog.exec() == QDialog::Accepted) {
        m_input.setConfig(dialog.inputConfig());
        m_settings = dialog.appSettings();
        applySettings();

        QString error;
        if (!dialog.inputConfig().save(AppPaths::inputConfigPath(), &error) || !m_settings.save(AppPaths::settingsPath(), &error))
            QMessageBox::warning(this, "GameComXrd", error);
    }

    --m_dialogPause;
    updatePause();
}

void MainWindow::applySettings()
{
    static int appliedTheme = -1;
    if (appliedTheme != m_settings.theme) {
        Theme::apply(m_settings.theme);
        refreshThemedIcons(this);
        appliedTheme = m_settings.theme;
    }
    AppPaths::setFiles(m_settings);

    applyView();

    m_library->setFolders(m_settings.libraryFolders);
    rebuildJoystickShortcuts();
    refreshMenuHints();
    m_pauseUnfocusedAction->setChecked(m_settings.pauseWhenUnfocused);
    if (m_emu) {
        m_saveTimer.stop();
        if (m_settings.sramInterval > 0)
            m_saveTimer.start(m_settings.sramInterval * 1000);
        updateSpeed();
    }
    updateAudioMode();
    updatePause();
}

void MainWindow::applyView()
{
    DisplayOptions display;
    display.aspect = m_settings.aspect;
    display.maintainAspect = m_settings.maintainAspect;
    display.stretch = m_settings.stretch;
    display.integerScale = m_settings.integerScale;
    m_video->setDisplay(display, m_settings.smooth);

    // The palette is read by the thread that draws the picture, so it changes while that thread is between frames.
    if (m_emu)
        m_emu->withCore([this] { m_host.setPalette(m_settings.palette, m_settings.customPalette); });
    else
        m_host.setPalette(m_settings.palette, m_settings.customPalette);

    OsdOverlay::Options osd;
    osd.messages = m_settings.messages;
    osd.size = m_settings.osdSize;
    osd.corner = m_settings.osdCorner;
    osd.showFps = m_settings.showFps;
    osd.showIndicators = m_settings.showIndicators;
    osd.showTime = m_settings.showTime;
    osd.showPressed = m_settings.showPressedKeys;
    m_video->osd()->setOptions(osd);
    updateAudioMode();
    applyModem();
}

// Volume, mute and speed are changed from the keyboard, so they are saved right away and shown over the picture: the
// status bar is hidden in fullscreen.
void MainWindow::commitSettings(const QString& message)
{
    applySettings();
    QString error;
    if (m_settings.save(AppPaths::settingsPath(), &error))
        showMessage(message);
    else
        showMessage(error);
}

void MainWindow::adjustVolume(int delta)
{
    m_settings.volume = std::clamp(m_settings.volume + delta, 0, AppSettings::kMaxVolume);
    if (delta > 0)
        m_settings.muted = false;
    commitSettings(m_settings.muted ? QString("Muted") : QString("Volume %1%").arg(m_settings.volume));
}

void MainWindow::toggleMute()
{
    m_settings.muted = !m_settings.muted;
    commitSettings(m_settings.muted ? QString("Muted") : QString("Volume %1%").arg(m_settings.volume));
}

void MainWindow::changeSpeed(int direction)
{
    if (!m_emu)
        return;
    m_settings.speedPercent = std::clamp(m_settings.speedPercent + direction * kSpeedStepPercent, 25, 400);
    commitSettings(QString("Speed: %1%").arg(m_settings.speedPercent));
}

SpeedConfig MainWindow::speedConfig() const
{
    SpeedConfig config;
    config.method = m_settings.speedMethod;
    config.ratio = m_settings.speedPercent / 100.0;
    config.fastForwardRatio = m_settings.fastForwardPercent / 100.0;
    config.bufferMs = m_settings.bufferMs;
    return config;
}

void MainWindow::updateSpeed()
{
    if (m_emu)
        m_emu->setSpeed(speedConfig());
}

// Fast-forward changes the sound: the volume, whether it plays at all, and (in the emulation thread) its pitch.
void MainWindow::updateAudioMode()
{
    const bool fastForward = m_fastForwardHeld || m_fastForwardToggled;
    if (m_emu)
        m_emu->setFastForward(fastForward);
    if (m_audio)
        m_audio->setGain(m_settings.gain(fastForward));
    m_muteFastForward = m_settings.muteDuringFastForward;
    m_muteStepping = m_settings.muteDuringFrameAdvance;
}

void MainWindow::trackPlayTime(bool running)
{
    if (running == m_playRunning)
        return;
    if (running)
        m_playClock.start();
    else
        m_playPendingMs += m_playClock.elapsed();
    m_playRunning = running;
}

void MainWindow::commitPlayTime()
{
    qint64 duration = m_playPendingMs + (m_playRunning ? m_playClock.restart() : 0);
    m_playPendingMs = 0;
    if (duration > 0 && m_saves && !m_libraryId.isEmpty())
        m_library->recordSession(m_libraryId, duration);
}

void MainWindow::setManualPause(bool paused)
{
    m_manualPause = paused;
    updatePause();
}

void MainWindow::updatePause()
{
    const bool paused = m_manualPause || m_focusPause || m_minimizedPause || m_dialogPause > 0;
    if (m_emu)
        m_emu->setPaused(paused);
    trackPlayTime(m_emu && !paused);
    m_actionTexts[ShortcutAction::PauseContinue] = m_manualPause ? "&Pause \u2713" : "&Pause";
    refreshMenuHints();
    updateOverlays();
}

void MainWindow::toggleFullscreen()
{
    const bool full = !isFullScreen();
    menuBar()->setVisible(!full);
    statusBar()->setVisible(!full);
    if (full)
        showFullScreen();
    else
        showNormal();
}

void MainWindow::resizeToMultiple(int multiple)
{
    if (isFullScreen())
        toggleFullscreen();
    const double aspect = m_host.avInfo().aspectRatio;
    const QSize video(int(gamecom::kScreenH * multiple * aspect), gamecom::kScreenH * multiple);
    const QSize chrome = size() - m_video->size();
    resize(video + chrome);
}

void MainWindow::updateActions()
{
    const bool playing = m_emu != nullptr;
    const bool cart = playing && m_host.hasGame();
    for (QAction* action : m_gameActions)
        action->setEnabled(playing);
    m_romInfoAction->setEnabled(cart);
    for (QAction* action : m_stateActions)
        action->setEnabled(cart);
    m_saveMenu->setEnabled(cart);
    m_loadMenu->setEnabled(cart);
}

void MainWindow::showMessage(const QString& text)
{
    m_video->osd()->post(text);
}

// ------------------------------------------------------------------------------------------------- input

// Runs on the emulation thread. Reading the physical state each frame avoids losing press/release events
// after dialogs or focus changes, and keeps input independent of the GUI thread.
void MainWindow::pollInput()
{
    const InputManager::PadStates states = m_input.poll(m_inputGroup, m_windowActive, m_backgroundPads);
    ++m_turboFrame;
    const bool turboOn = (m_turboFrame / 2) % 2 == 0; // four frames per cycle: about 19 presses a second at 75 fps
    unsigned core = 0;
    unsigned mask = 0;
    for (std::size_t i = 0; i < kConsoleButtonCount; ++i) {
        bool pressed = states[0][i];
        // A, B, C and D have a Turbo entry eight places on.
        if (i >= static_cast<std::size_t>(PadButton::A) && i <= static_cast<std::size_t>(PadButton::D))
            pressed = pressed || (turboOn && states[0][i + 8]);
        if (pressed)
            core |= kCoreButtons[i];
        if (states[0][i])
            mask |= 1u << i;
    }
    m_host.setButtons(core);
    m_pressedMask = mask;
}

void MainWindow::onStylus(int x, int y, bool down)
{
    m_host.setStylus(x, y, down);
    if (down)
        m_host.setCursor(false, 0, 0);
}

void MainWindow::onPointerMoved(int x, int y)
{
    if (m_settings.touchCursor && m_emu)
        m_host.setCursor(true, x, y);
}

void MainWindow::onPointerLeft()
{
    m_host.setCursor(false, 0, 0);
}

void MainWindow::captureAndQuit(const QString& path, int ms)
{
    QTimer::singleShot(ms, this, [this, path] {
        const QImage frame = m_video->currentFrame();
        const bool ok = !frame.isNull() && frame.save(path, "PNG");
        std::fprintf(stderr, "capture %s: %s\n", ok ? "saved" : "FAILED", qPrintable(path));
        QApplication::exit(ok ? 0 : 3);
    });
}

void MainWindow::runStateCycle(int ms)
{
    QTimer::singleShot(ms, this, [this] {
        const bool had = stateOperationsAvailable();
        saveStateToSlot(0);
        const bool wrote = m_saves && QFile::exists(m_saves->statePath(0));
        std::fprintf(stderr, "state available=%d written=%d\n", had, wrote);
        takeScreenshot();
        QTimer::singleShot(3000, this, [this] {
            loadStateFromSlot(0);
            QTimer::singleShot(1500, this, [this] {
                saveSramNow();
                const bool nv = m_saves && QFile::exists(m_saves->saveRamPath());
                std::fprintf(stderr, "reloaded; nvram file=%d; undo=%d\n", nv, m_saves && QFile::exists(m_saves->undoStatePath()));
            });
        });
    });
}

void MainWindow::runFastForwardCheck(int ms)
{
    auto measure = std::make_shared<std::function<void(const char*)>>();
    *measure = [this, ms](const char* label) {
        QTimer::singleShot(ms, this, [this, ms, label] {
            const int frames = m_emu ? m_emu->takeFrameCount() : 0;
            std::fprintf(stderr, "[fastforward] %s: %.1f frames/s (console runs 75.5)\n", label, frames * 1000.0 / ms);
        });
    };
    QTimer::singleShot(2000, this, [this, ms, measure] {
        if (m_emu)
            m_emu->takeFrameCount();
        (*measure)("normal");
        QTimer::singleShot(ms + 500, this, [this, ms, measure] {
            trigger(ShortcutAction::ToggleFastForward);
            if (m_emu)
                m_emu->takeFrameCount();
            (*measure)("fast-forward");
            QTimer::singleShot(ms + 500, this, [this] { QApplication::quit(); });
        });
    });
}

void MainWindow::enableStats()
{
    m_statsTimer.setInterval(1000);
    connect(&m_statsTimer, &QTimer::timeout, this, &MainWindow::logStats);
    m_statsTimer.start();
}

void MainWindow::logStats()
{
    if (!m_emu || !m_audio)
        return;
    const AudioOutput::Stats audio = m_audio->takeStats();
    std::fprintf(stderr, "[stats] frames=%d underruns=%u audioQueue=%d..%d bytes\n", m_emu->takeFrameCount(),
                 audio.underruns, audio.minQueuedBytes, audio.maxQueuedBytes);
}

void MainWindow::updateOverlays()
{
    OsdOverlay* osd = m_video->osd();
    const bool paused = m_emu && (m_manualPause || m_focusPause || m_minimizedPause || m_dialogPause > 0);
    osd->setIndicators(paused, m_emu && m_emu->fastForward(), false);
    if (!m_emu) {
        osd->setFps(0);
        osd->setPressedText({});
        return;
    }
    // The frame rate is averaged over about a second.
    static qint64 windowStart = 0;
    static int frames = 0;
    frames += m_emu->takeFpsFrames();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - windowStart >= 1000) {
        osd->setFps(windowStart == 0 ? 0 : frames * 1000.0 / double(now - windowStart));
        windowStart = now;
        frames = 0;
    }
    if (m_settings.showPressedKeys) {
        QStringList names;
        const unsigned mask = m_pressedMask;
        for (const InputAction& action : inputGroupDef(m_inputGroup).actions)
            if (!isTurbo(action.button) && (mask & (1u << static_cast<unsigned>(action.button))))
                names << action.label;
        osd->setPressedText(names.join(" + "));
    }
}
