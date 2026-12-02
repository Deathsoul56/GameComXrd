#include "SettingsDialog.h"

#include <QDialogButtonBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>

#include "ControllersPage.h"
#include "DisplayPage.h"
#include "EmulationPage.h"
#include "FilesPage.h"
#include "GeneralPage.h"
#include "Icons.h"
#include "ShortcutsPage.h"
#include "SoundPage.h"

namespace {

// Pages that can be taller than a small window get a scroll bar instead of squeezing their controls.
QWidget* scrolled(QWidget* page, QWidget* parent)
{
    auto* area = new QScrollArea(parent);
    area->setWidget(page);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    return area;
}

}

SettingsDialog::SettingsDialog(InputManager& input, const InputConfig& config, const AppSettings& settings, InputGroup group, Page page, QWidget* parent)
    : QDialog(parent)
    , m_settings(settings)
    , m_originalConfig(config)
    , m_result(settings)
    , m_pages(new QListWidget(this))
    , m_stack(new QStackedWidget(this))
    , m_general(new GeneralPage(settings, this))
    , m_display(new DisplayPage(settings, this))
    , m_sound(new SoundPage(settings, this))
    , m_emulation(new EmulationPage(settings, this))
    , m_controllers(new ControllersPage(input, config, group, this))
    , m_shortcuts(new ShortcutsPage(input, settings, this))
    , m_files(new FilesPage(settings, this))
{
    setWindowTitle("Options");
    int height = 860;
    if (const QScreen* screen = QGuiApplication::primaryScreen())
        height = qMin(height, screen->availableGeometry().height() - 80);
    resize(1000, height);

    m_pages->setFixedWidth(190);
    QFont font = m_pages->font();
    font.setPointSize(font.pointSize() + 1);
    m_pages->setFont(font);
    m_pages->setObjectName("panelList");
    // Same order as the stack below and as the Page enum.
    const char* const pageNames[] = {"General", "Display", "Sound", "Emulation", "Controllers", "Shortcuts", "Files"};
    const char* const pageIcons[] = {"settings", "display", "sound", "emulation", "joypad", "keyboard", "folders"};
    for (int i = 0; i < 7; ++i)
        m_pages->addItem(new QListWidgetItem(themedIcon(pageIcons[i]), pageNames[i]));

    m_stack->addWidget(scrolled(m_general, this));
    m_stack->addWidget(scrolled(m_display, this));
    m_stack->addWidget(scrolled(m_sound, this));
    m_stack->addWidget(scrolled(m_emulation, this));
    m_stack->addWidget(m_controllers);
    m_stack->addWidget(m_shortcuts);
    m_stack->addWidget(scrolled(m_files, this));
    connect(m_pages, &QListWidget::currentRowChanged, m_stack, &QStackedWidget::setCurrentIndex);
    m_pages->setCurrentRow(static_cast<int>(page));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults | QDialogButtonBox::Help, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this, &SettingsDialog::restoreCurrentPageDefaults);
    connect(buttons->button(QDialogButtonBox::Help), &QPushButton::clicked, this, &SettingsDialog::showCurrentPageHelp);

    auto* body = new QHBoxLayout;
    body->addWidget(m_pages);
    body->addWidget(m_stack, 1);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(body, 1);
    layout->addWidget(buttons);
}

const InputConfig& SettingsDialog::inputConfig() const
{
    return m_cancelled ? m_originalConfig : m_controllers->config();
}

const AppSettings& SettingsDialog::appSettings() const
{
    m_result = m_settings;
    if (m_cancelled)
        return m_result;
    m_general->applyTo(m_result);
    m_display->applyTo(m_result);
    m_sound->applyTo(m_result);
    m_emulation->applyTo(m_result);
    m_shortcuts->applyTo(m_result);
    m_files->applyTo(m_result);
    return m_result;
}

void SettingsDialog::accept()
{
    m_cancelled = false;
    QDialog::accept();
}

void SettingsDialog::reject()
{
    m_cancelled = true;
    QDialog::reject();
}

void SettingsDialog::restoreCurrentPageDefaults()
{
    switch (static_cast<Page>(m_stack->currentIndex())) {
    case Page::General: m_general->restoreDefaults(); break;
    case Page::Display: m_display->restoreDefaults(); break;
    case Page::Sound: m_sound->restoreDefaults(); break;
    case Page::Emulation: m_emulation->restoreDefaults(); break;
    case Page::Controllers: m_controllers->restoreDefaults(); break;
    case Page::Shortcuts: m_shortcuts->restoreDefaults(); break;
    case Page::Files: m_files->restoreDefaults(); break;
    }
}

void SettingsDialog::showCurrentPageHelp()
{
    static const char* const texts[] = {
        "Window behaviour, the theme, the on-screen overlays and how often the console's memory is written. Hover a setting for details.",
        "Scaling, aspect ratio, the LCD palette (the custom one is five colours from the blackest pen to the whitest) and on-screen messages.",
        "Volume, output device and buffer.",
        "Speed control. Sound Synchronization waits on the audio; Timer and None do not need sound. The emulation currently runs below "
        "real time on slow computers.",
        "Click a binding cell and press a key or a controller input. A key can only drive one action; a gamepad button only one action. "
        "Binding it again moves it. Right-click a cell to clear it. Turbo rows auto-fire the button they name.\n"
        "Gamepad: Automatic takes the first connected gamepad, or pick one by name. Auto-Assign fills a binding column from the standard layout of a gamepad.",
        "Click a binding cell and press a key (with its modifiers) or a gamepad input. Esc clears the cell. A binding used by more than one "
        "shortcut is highlighted but still works. Reset to Default writes the defaults into one binding column.",
        "Where console memory, states, screenshots and the BIOS are kept, and the folders searched for games. Changes apply the next time a game opens.",
    };
    const int index = m_stack->currentIndex();
    QMessageBox::information(this, m_pages->item(index)->text(), texts[index]);
}
