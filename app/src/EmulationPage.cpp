#include "EmulationPage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QVBoxLayout>

#include "FormAlign.h"

EmulationPage::EmulationPage(const AppSettings& settings, QWidget* parent)
    : QWidget(parent)
    , m_method(new QComboBox(this))
    , m_speed(new QSpinBox(this))
    , m_fastForward(new QSpinBox(this))
    , m_skipStopScreen(new QCheckBox("Skip the power-off screen at start-up", this))
    , m_modemEnabled(new QCheckBox("Connect the serial port to a virtual modem", this))
    , m_modemBaud(new QComboBox(this))
    , m_phoneBook(new QPlainTextEdit(this))
{
    m_method->setObjectName("speedMethod");
    m_speed->setObjectName("speedPercent");
    m_fastForward->setObjectName("fastForwardPercent");
    m_method->addItem("Sound Synchronization - Wait on the sound buffer", static_cast<int>(SpeedMethod::SoundSync));
    m_method->addItem("Timer - Follow the system clock", static_cast<int>(SpeedMethod::Timer));
    m_method->addItem("None - Run unthrottled", static_cast<int>(SpeedMethod::Unlimited));
    m_method->setToolTip("Sound Synchronization needs the sound to be on; without it the timer is used.");
    m_speed->setRange(25, 400);
    m_speed->setSingleStep(25);
    m_speed->setSuffix("%");
    m_speed->setToolTip("The speed the game runs at, as a percentage of the real console. The Speed Up and Speed Down shortcuts change this.");
    m_fastForward->setRange(100, 1000);
    m_fastForward->setSingleStep(50);
    m_fastForward->setSuffix("%");
    m_fastForward->setToolTip("The speed while fast-forward is held.");
    m_skipStopScreen->setToolTip("Boots straight into the BIOS menu without the power-off screen of the console.");
    m_modemEnabled->setObjectName("modemEnabled");
    m_modemEnabled->setToolTip("For the Internet cartridges (Game.com Internet, Tiger Web Link). Set Modem Setup in the cartridge to the same speed.");
    m_modemBaud->setObjectName("modemBaud");
    for (int baud : {9600, 4800, 2400})
        m_modemBaud->addItem(QString::number(baud) + " baud", baud);
    m_phoneBook->setObjectName("phoneBook");
    m_phoneBook->setPlaceholderText("5551234=192.168.1.100:23");
    m_phoneBook->setToolTip("One entry per line: the number the cartridge dials, an equals sign and the address to connect to.\nThere is no phone network: a number with no entry here gets NO CARRIER.");
    m_phoneBook->setMaximumHeight(90);

    auto* speed = new QGroupBox("Emulation Speed", this);
    auto* speedLayout = new QFormLayout(speed);
    speedLayout->addRow("Speed control method:", m_method);
    speedLayout->addRow("Speed:", m_speed);
    speedLayout->addRow("Fast-forward speed:", m_fastForward);

    auto* note = new QLabel("The emulation models the hardware of the console closely, which is demanding. On slower computers it currently "
                            "runs below real time: games play slower than on the real console, and none of the speed settings can make "
                            "it run faster than the computer allows.", this);
    note->setObjectName("speedNote");
    note->setWordWrap(true);
    note->setEnabled(false);

    auto* startup = new QGroupBox("Start-up", this);
    auto* startupLayout = new QVBoxLayout(startup);
    startupLayout->addWidget(m_skipStopScreen);

    auto* internet = new QGroupBox("Internet cartridges", this);
    auto* internetLayout = new QFormLayout(internet);
    internetLayout->addRow(m_modemEnabled);
    internetLayout->addRow("Speed:", m_modemBaud);
    internetLayout->addRow("Phone book:", m_phoneBook);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(speed);
    layout->addWidget(note);
    layout->addWidget(startup);
    layout->addWidget(internet);
    layout->addStretch(1);
    alignFormLabels(this);

    setValues(settings);
}

void EmulationPage::setValues(const AppSettings& s)
{
    m_method->setCurrentIndex(m_method->findData(static_cast<int>(s.speedMethod)));
    m_speed->setValue(s.speedPercent);
    m_fastForward->setValue(s.fastForwardPercent);
    m_skipStopScreen->setChecked(s.skipStopScreen);
    m_modemEnabled->setChecked(s.modemEnabled);
    m_modemBaud->setCurrentIndex(std::max(0, m_modemBaud->findData(s.modemBaud)));
    m_phoneBook->setPlainText(s.phoneBook.join('\n'));
}

void EmulationPage::applyTo(AppSettings& s) const
{
    s.speedMethod = static_cast<SpeedMethod>(m_method->currentData().toInt());
    s.speedPercent = m_speed->value();
    s.fastForwardPercent = m_fastForward->value();
    s.skipStopScreen = m_skipStopScreen->isChecked();
    s.modemEnabled = m_modemEnabled->isChecked();
    s.modemBaud = m_modemBaud->currentData().toInt();
    s.phoneBook.clear();
    for (const QString& line : m_phoneBook->toPlainText().split('\n')) {
        const QString entry = line.trimmed();
        if (!entry.isEmpty())
            s.phoneBook << entry;
    }
}
