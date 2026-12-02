#pragma once

#include <QTimer>
#include <QWidget>
#include <optional>
#include <vector>

#include "InputConfig.h"
#include "InputManager.h"

class ControllerDiagram;
class QComboBox;
class QLabel;
class QMenu;
class QTableWidget;
class QToolButton;

// Options > Controllers: the bindings of the console's buttons. Click a cell and press a key or a controller input to
// bind it. Edits go to a private copy until the dialog is accepted.
class ControllersPage : public QWidget {
    Q_OBJECT
public:
    ControllersPage(InputManager& input, const InputConfig& config, InputGroup group, QWidget* parent = nullptr);

    const InputConfig& config() const { return m_config; }
    void restoreDefaults();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    struct Capture {
        PadButton button;
        int slot;
    };

    static constexpr int kPlayer = 0; // the console has a single set of controls

    void rebuildTable();
    void refreshCell(int row, int slot);
    void refreshRow(int row);
    void beginCapture(int row, int slot);
    void endCapture();
    void finishCapture(const InputBinding& binding);
    void pollController();
    void clearRow(int row);
    void clearCell(int row, int slot);
    void showStatus(const QString& text);
    void updateLiveButtons();
    void refreshDevices(bool force);
    void rebuildAutoAssignMenu();
    void autoAssign(int slot, const QString& deviceName);

    InputManager& m_input;
    InputConfig m_config;
    InputGroup m_group;
    QToolButton* m_autoAssignButton;
    QMenu* m_autoAssignMenu;
    QLabel* m_raw;
    QComboBox* m_device;
    QLabel* m_status;
    ControllerDiagram* m_diagram;
    QTableWidget* m_table;
    QTimer m_pollTimer;
    QTimer m_timeout;
    QTimer m_liveTimer;
    std::optional<Capture> m_capture;
    std::vector<PadButton> m_rowButtons;
    QStringList m_knownDevices;
    int m_liveTicks = 0;
};
