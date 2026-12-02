#pragma once

#include <QWidget>

#include "AppSettings.h"

class QCheckBox;
class QComboBox;
class QPlainTextEdit;
class QSpinBox;

// Options > Emulation: how the emulation is paced, the speed and what happens at power-on.
class EmulationPage : public QWidget {
    Q_OBJECT
public:
    explicit EmulationPage(const AppSettings& settings, QWidget* parent = nullptr);

    void setValues(const AppSettings& settings);
    void applyTo(AppSettings& settings) const;
    void restoreDefaults() { setValues(AppSettings()); }

private:
    QComboBox* m_method;
    QSpinBox* m_speed;
    QSpinBox* m_fastForward;
    QCheckBox* m_skipStopScreen;
    QCheckBox* m_modemEnabled;
    QComboBox* m_modemBaud;
    QPlainTextEdit* m_phoneBook;
};
