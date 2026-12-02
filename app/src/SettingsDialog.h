#pragma once

#include <QDialog>

#include "AppSettings.h"
#include "InputConfig.h"
#include "InputManager.h"

class ControllersPage;
class DisplayPage;
class EmulationPage;
class FilesPage;
class GeneralPage;
class QListWidget;
class QStackedWidget;
class ShortcutsPage;
class SoundPage;

// The Options window: a page list on the left and the selected page on the right. The settings are edited on copies;
// the caller reads them back only when the dialog is accepted. After Cancel the accessors return the values the
// dialog was opened with.
class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    enum class Page { General, Display, Sound, Emulation, Controllers, Shortcuts, Files };

    SettingsDialog(InputManager& input, const InputConfig& config, const AppSettings& settings, InputGroup group, Page page, QWidget* parent = nullptr);

    const InputConfig& inputConfig() const;
    const AppSettings& appSettings() const;

    void accept() override;
    void reject() override;

private:
    void restoreCurrentPageDefaults();
    void showCurrentPageHelp();

    AppSettings m_settings;
    InputConfig m_originalConfig;
    mutable AppSettings m_result;
    bool m_cancelled = false;
    QListWidget* m_pages;
    QStackedWidget* m_stack;
    GeneralPage* m_general;
    DisplayPage* m_display;
    SoundPage* m_sound;
    EmulationPage* m_emulation;
    ControllersPage* m_controllers;
    ShortcutsPage* m_shortcuts;
    FilesPage* m_files;
};
