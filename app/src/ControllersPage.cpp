#include "ControllersPage.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <vector>

#include "BindingIcons.h"
#include "ControllerDiagram.h"
#include "Icons.h"

namespace {

constexpr int kCaptureTimeoutMs = 8000;
constexpr int kCapturePollMs = 16;
constexpr int kLivePollMs = 30;
constexpr int kDeviceRefreshTicks = 33; // about once a second at kLivePollMs
constexpr int kFirstBindingColumn = 1;
constexpr int kClearColumn = kFirstBindingColumn + InputConfig::kSlots;

}

ControllersPage::ControllersPage(InputManager& input, const InputConfig& config, InputGroup group, QWidget* parent)
    : QWidget(parent)
    , m_input(input)
    , m_config(config)
    , m_group(group)
    , m_autoAssignButton(new QToolButton(this))
    , m_autoAssignMenu(new QMenu(this))
    , m_raw(new QLabel(this))
    , m_device(new QComboBox(this))
    , m_status(new QLabel(this))
    , m_diagram(new ControllerDiagram(this))
    , m_table(new QTableWidget(this))
{
    m_device->setObjectName("controllerDevice");
    m_table->setObjectName("bindingsTable");
    m_status->setObjectName("controllerStatus");
    m_device->setToolTip("The gamepad the console uses. Automatic takes the first connected gamepad that was not picked by name. The keyboard is always available.");

    auto* editButton = new QToolButton(this);
    editButton->setText("Edit");
    editButton->setPopupMode(QToolButton::InstantPopup);
    editButton->setToolTip("Clear the bindings");
    auto* editMenu = new QMenu(editButton);
    QAction* clearAll = editMenu->addAction("Clear All Bindings", this, [this] {
        endCapture();
        m_config.clearPlayer(m_group, kPlayer);
        rebuildTable();
        showStatus("Cleared all bindings");
    });
    clearAll->setObjectName("clearAllBindings");
    editButton->setMenu(editMenu);
    m_autoAssignButton->setText("Auto-Assign");
    m_autoAssignButton->setPopupMode(QToolButton::InstantPopup);
    m_autoAssignButton->setToolTip("Fill one binding column from the keyboard defaults or from a connected gamepad");
    m_autoAssignButton->setMenu(m_autoAssignMenu);
    m_raw->setStyleSheet("color: gray; font-size: 9pt;");

    auto* deviceLabel = new QLabel("Gamepad:", this);
    auto* top = new QHBoxLayout;
    top->addWidget(deviceLabel);
    top->addWidget(m_device, 1);
    top->addWidget(editButton);
    top->addWidget(m_autoAssignButton);

    m_status->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_status->setMinimumHeight(m_status->fontMetrics().height() + 6);

    m_table->setColumnCount(kClearColumn + 1);
    QStringList headers = {""};
    for (int slot = 1; slot <= InputConfig::kSlots; ++slot)
        headers << QString("Binding #%1").arg(slot);
    headers << "Clear";
    m_table->setHorizontalHeaderLabels(headers);
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setDefaultSectionSize(26);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setSelectionBehavior(QAbstractItemView::SelectItems);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    for (int column = kFirstBindingColumn; column < kClearColumn; ++column)
        m_table->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(kClearColumn, QHeaderView::Fixed);
    m_table->setColumnWidth(kClearColumn, 70);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(m_status);
    layout->addWidget(m_diagram, 3);
    layout->addWidget(m_raw);
    layout->addWidget(m_table, 4);

    m_pollTimer.setInterval(kCapturePollMs);
    connect(&m_pollTimer, &QTimer::timeout, this, &ControllersPage::pollController);
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(kCaptureTimeoutMs);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        endCapture();
        showStatus("Timed out; nothing was bound");
    });

    connect(m_device, &QComboBox::currentIndexChanged, this, [this] {
        m_config.setDevice(kPlayer, m_device->currentData().toString());
        showStatus({});
    });
    connect(m_diagram, &ControllerDiagram::buttonClicked, this, [this](PadButton button) {
        const auto it = std::find(m_rowButtons.begin(), m_rowButtons.end(), button);
        if (it != m_rowButtons.end())
            m_table->setCurrentCell(static_cast<int>(it - m_rowButtons.begin()), kFirstBindingColumn);
    });
    const auto startCapture = [this](int row, int column) {
        if (column >= kFirstBindingColumn && column < kClearColumn)
            beginCapture(row, column - kFirstBindingColumn);
    };
    connect(m_table, &QTableWidget::cellClicked, this, startCapture);
    connect(m_table, &QTableWidget::cellActivated, this, startCapture);
    connect(m_table, &QTableWidget::customContextMenuRequested, this, [this](const QPoint& position) {
        const QModelIndex index = m_table->indexAt(position);
        if (!index.isValid() || index.column() < kFirstBindingColumn || index.column() >= kClearColumn)
            return;
        QMenu menu(this);
        QAction* clear = menu.addAction("Clear this binding");
        if (menu.exec(m_table->viewport()->mapToGlobal(position)) == clear)
            clearCell(index.row(), index.column() - kFirstBindingColumn);
    });

    m_liveTimer.setInterval(kLivePollMs);
    connect(&m_liveTimer, &QTimer::timeout, this, &ControllersPage::updateLiveButtons);
    m_liveTimer.start();

    refreshDevices(true);
    rebuildAutoAssignMenu();
    rebuildTable();
}

// Lists the connected gamepads. One that was picked but is unplugged stays in the list so the choice is not
// lost silently.
void ControllersPage::refreshDevices(bool force)
{
    const QStringList names = m_input.controllerNames();
    if (!force && (names == m_knownDevices || m_device->view()->isVisible()))
        return;
    m_knownDevices = names;
    rebuildAutoAssignMenu();

    const QString chosen = m_config.device(kPlayer);
    const QSignalBlocker blocker(m_device);
    m_device->clear();
    m_device->addItem("Automatic", QString());
    for (const QString& name : names)
        if (m_device->findData(name) < 0)
            m_device->addItem(name, name);
    if (!chosen.isEmpty() && m_device->findData(chosen) < 0)
        m_device->addItem(QString("%1 (not connected)").arg(chosen), chosen);
    m_device->setCurrentIndex(std::max(0, m_device->findData(chosen)));
}

void ControllersPage::rebuildTable()
{
    const InputGroupDef& group = inputGroupDef(m_group);
    m_rowButtons.clear();
    m_table->clearContents();
    m_table->setRowCount(static_cast<int>(group.actions.size()));

    for (int row = 0; row < m_table->rowCount(); ++row) {
        const InputAction& action = group.actions[static_cast<std::size_t>(row)];
        m_rowButtons.push_back(action.button);

        auto* label = new QTableWidgetItem(action.label);
        QFont font = label->font();
        font.setBold(true);
        label->setFont(font);
        label->setFlags(Qt::ItemIsEnabled);
        label->setIcon(padButtonIcon(action.button, palette().color(QPalette::Text)));
        m_table->setItem(row, 0, label);

        for (int slot = 0; slot < InputConfig::kSlots; ++slot)
            m_table->setItem(row, kFirstBindingColumn + slot, new QTableWidgetItem);

        auto* clear = new QPushButton("\u2212", m_table);
        clear->setObjectName("clearBindingButton");
        clear->setToolTip("Clear all bindings of this button");
        connect(clear, &QPushButton::clicked, this, [this, row] { clearRow(row); });
        m_table->setCellWidget(row, kClearColumn, clear);

        refreshRow(row);
    }
    m_table->setCurrentCell(0, kFirstBindingColumn);
}

void ControllersPage::refreshCell(int row, int slot)
{
    QTableWidgetItem* item = m_table->item(row, kFirstBindingColumn + slot);
    if (!item)
        return;
    const InputBinding& binding = m_config.bindings(m_group, kPlayer, m_rowButtons[static_cast<std::size_t>(row)])[static_cast<std::size_t>(slot)];
    item->setText(binding.displayName());
    item->setIcon(bindingIcon(binding, palette().color(QPalette::Text)));
    item->setForeground(binding.isNone() ? palette().color(QPalette::Disabled, QPalette::Text) : palette().color(QPalette::Text));
}

void ControllersPage::refreshRow(int row)
{
    for (int slot = 0; slot < InputConfig::kSlots; ++slot)
        refreshCell(row, slot);
}

// The picture shows what is pressed right now, using the bindings being edited. While a binding is being captured it
// shows the button that will receive it instead.
void ControllersPage::updateLiveButtons()
{
    InputManager::PadState pressed{};
    if (m_capture)
        pressed[static_cast<std::size_t>(m_capture->button)] = true;
    else if (isActiveWindow())
        pressed = m_input.pressedWith(m_group, kPlayer, m_config);
    m_diagram->setPressed(pressed);
    m_raw->setText(m_capture ? m_raw->text() : (m_input.debugRawState().isEmpty() ? QString() : "raw SDL: " + m_input.debugRawState()));

    if (++m_liveTicks >= kDeviceRefreshTicks) {
        m_liveTicks = 0;
        refreshDevices(false);
    }
}

void ControllersPage::showStatus(const QString& text)
{
    m_status->setText(text);
}

void ControllersPage::beginCapture(int row, int slot)
{
    endCapture();
    m_capture = Capture{m_rowButtons[static_cast<std::size_t>(row)], slot};
    if (QTableWidgetItem* item = m_table->item(row, kFirstBindingColumn + slot))
        item->setText("Press a key or controller input...");
    m_input.beginCapture();
    grabKeyboard();
    m_pollTimer.start();
    m_timeout.start();
    showStatus("Esc cancels, right-click clears");
}

void ControllersPage::endCapture()
{
    if (!m_capture)
        return;
    m_pollTimer.stop();
    m_timeout.stop();
    releaseKeyboard();
    m_capture.reset();
    for (int row = 0; row < m_table->rowCount(); ++row)
        refreshRow(row);
}

void ControllersPage::finishCapture(const InputBinding& binding)
{
    if (!m_capture)
        return;
    const Capture capture = *m_capture;
    const auto displaced = m_config.assign(m_group, kPlayer, capture.button, capture.slot, binding);
    endCapture();

    QString message = QString("Bound %1").arg(binding.displayName());
    if (displaced) {
        for (const InputAction& action : inputGroupDef(m_group).actions)
            if (action.button == displaced->button)
                message += QString(" (moved from %1)").arg(action.label);
    }
    showStatus(message);
}

void ControllersPage::keyPressEvent(QKeyEvent* event)
{
    if (!m_capture) {
        QWidget::keyPressEvent(event);
        return;
    }
    event->accept();
    if (event->isAutoRepeat() || event->key() == Qt::Key_unknown)
        return;
    if (event->key() == Qt::Key_Escape) {
        endCapture();
        showStatus("Cancelled");
        return;
    }
#ifdef Q_OS_WIN
    const int virtualKey = static_cast<int>(event->nativeVirtualKey());
#else
    const int virtualKey = 0;
#endif
    finishCapture(InputBinding::key(event->key(), virtualKey));
}

void ControllersPage::hideEvent(QHideEvent* event)
{
    endCapture();
    QWidget::hideEvent(event);
}

void ControllersPage::pollController()
{
    if (const auto binding = m_input.captureJoystick())
        finishCapture(*binding);
}

// One submenu per binding column; each offers the default keyboard and every connected gamepad.
void ControllersPage::rebuildAutoAssignMenu()
{
    m_autoAssignMenu->clear();
    for (int slot = 0; slot < InputConfig::kSlots; ++slot) {
        QMenu* submenu = m_autoAssignMenu->addMenu(QString("Binding Set #%1").arg(slot + 1));
        submenu->addAction("Default Keyboard", this, [this, slot] { autoAssign(slot, QString()); });
        for (const QString& name : m_knownDevices) {
            if (!name.isEmpty())
                submenu->addAction(name, this, [this, slot, name] { autoAssign(slot, name); });
        }
    }
}

void ControllersPage::autoAssign(int slot, const QString& deviceName)
{
    endCapture();
    QString message;
    if (deviceName.isEmpty()) {
        m_config.applyDefaultKeyboard(m_group, kPlayer, slot);
        message = QString("Assigned the default keyboard to binding #%1").arg(slot + 1);
    } else {
        m_input.autoAssign(m_group, kPlayer, slot, deviceName, m_config, &message);
    }
    for (int row = 0; row < m_table->rowCount(); ++row)
        refreshRow(row);
    showStatus(message);
}

void ControllersPage::clearRow(int row)
{
    endCapture();
    m_config.clearAction(m_group, kPlayer, m_rowButtons[static_cast<std::size_t>(row)]);
    refreshRow(row);
    showStatus({});
}

void ControllersPage::clearCell(int row, int slot)
{
    endCapture();
    m_config.clearSlot(m_group, kPlayer, m_rowButtons[static_cast<std::size_t>(row)], slot);
    refreshCell(row, slot);
    showStatus({});
}

void ControllersPage::restoreDefaults()
{
    endCapture();
    m_config.resetPlayer(m_group, kPlayer);
    rebuildTable();
    showStatus("Defaults restored");
}
