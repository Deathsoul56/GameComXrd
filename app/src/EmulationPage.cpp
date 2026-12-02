#include "EmulationPage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QSpinBox>
#include <QVBoxLayout>

#include "FormAlign.h"

EmulationPage::EmulationPage(const AppSettings& settings, QWidget* parent)
    : QWidget(parent)
    , m_method(new QComboBox(this))
    , m_speed(new QSpinBox(this))
    , m_fastForward(new QSpinBox(this))
    , m_skipStopScreen(new QCheckBox("Skip the power-off screen at start-up", this))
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

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(speed);
    layout->addWidget(note);
    layout->addWidget(startup);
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
}

void EmulationPage::applyTo(AppSettings& s) const
{
    s.speedMethod = static_cast<SpeedMethod>(m_method->currentData().toInt());
    s.speedPercent = m_speed->value();
    s.fastForwardPercent = m_fastForward->value();
    s.skipStopScreen = m_skipStopScreen->isChecked();
}
