#pragma once

#include <QStringList>
#include <QWidget>
#include <array>

#include "AppSettings.h"

class QCheckBox;
class QColor;
class QComboBox;
class QPushButton;
class QSpinBox;

// Options > Display: scaling and aspect ratio, the LCD palette with its custom editor, and on-screen messages.
class DisplayPage : public QWidget {
    Q_OBJECT
public:
    explicit DisplayPage(const AppSettings& settings, QWidget* parent = nullptr);

    void setValues(const AppSettings& settings);
    void applyTo(AppSettings& settings) const;
    void restoreDefaults() { setValues(AppSettings()); }

    // Sets pen `index` (0 is the blackest) of the custom palette; stored as #RRGGBB.
    void setCustomPen(int index, const QColor& color);

private:
    void chooseCustomPen(int index);
    void refreshPalette();

    QCheckBox* m_maintainAspect;
    QCheckBox* m_integer;
    QCheckBox* m_stretch;
    QCheckBox* m_smooth;
    QComboBox* m_aspect;
    QComboBox* m_palette;
    QWidget* m_strip;
    std::array<QPushButton*, AppSettings::kCustomPaletteColors> m_pens;
    QPushButton* m_resetPens;
    QStringList m_custom;
    QCheckBox* m_touchCursor;
    QComboBox* m_messages;
    QSpinBox* m_osdSize;
    QComboBox* m_corner;
};
