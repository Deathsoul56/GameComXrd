#include "DisplayPage.h"

#include <QCheckBox>
#include <QColor>
#include <QColorDialog>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include "FormAlign.h"

namespace {

constexpr int kPens = AppSettings::kCustomPaletteColors;

// The three built-in LCD palettes, blackest pen first. The same values as paletteColors() in core/GameComCore.cpp;
// the settings page does not link the core, so they are repeated here for the preview.
const char* const kBuiltin[3][kPens] = {
    {"#424B3B", "#737D5E", "#A7AF86", "#D4D8BA", "#E7E8D6"},
    {"#4C4D3C", "#7A7A5F", "#A4A48A", "#C9C8B6", "#E1E0D4"},
    {"#5A5141", "#8C8068", "#B9AC90", "#DED4C0", "#EDE7D8"},
};

QPixmap swatch(const QColor& color)
{
    QPixmap pixmap(28, 16);
    pixmap.fill(color);
    QPainter painter(&pixmap);
    painter.setPen(QColor(128, 128, 128));
    painter.drawRect(pixmap.rect().adjusted(0, 0, -1, -1));
    return pixmap;
}

// Five bands, one per pen of the LCD, from the blackest to the whitest.
class PaletteStrip : public QWidget {
public:
    explicit PaletteStrip(QWidget* parent)
        : QWidget(parent)
    {
        setFixedHeight(34);
        setMinimumWidth(220);
        setToolTip("The five pens of the selected palette, from the blackest to the whitest");
    }

    void setColors(const QStringList& colors)
    {
        m_colors = colors;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        const int count = static_cast<int>(m_colors.size());
        for (int i = 0; i < count; ++i) {
            const int left = width() * i / count;
            const int right = width() * (i + 1) / count;
            painter.fillRect(left, 0, right - left, height(), QColor(m_colors[i]));
        }
        painter.setPen(palette().color(QPalette::Mid));
        painter.drawRect(rect().adjusted(0, 0, -1, -1));
    }

private:
    QStringList m_colors;
};

}

DisplayPage::DisplayPage(const AppSettings& settings, QWidget* parent)
    : QWidget(parent)
    , m_maintainAspect(new QCheckBox("Maintain aspect ratio", this))
    , m_integer(new QCheckBox("Use integer scaling", this))
    , m_stretch(new QCheckBox("Stretch image", this))
    , m_smooth(new QCheckBox("Bilinear filter", this))
    , m_aspect(new QComboBox(this))
    , m_palette(new QComboBox(this))
    , m_strip(new PaletteStrip(this))
    , m_resetPens(new QPushButton("Kit colours", this))
    , m_touchCursor(new QCheckBox("Show the stylus cursor over the picture", this))
    , m_messages(new QComboBox(this))
    , m_osdSize(new QSpinBox(this))
    , m_corner(new QComboBox(this))
{
    m_maintainAspect->setToolTip("Keep the picture at the proportions chosen below, fitted inside the window. Off fills the whole area, as Stretch image does.");
    m_integer->setToolTip("When scaling up, only use integer multiples of the original height.");
    m_stretch->setToolTip("Stretch the picture to fill the whole display area, whatever its proportions. Off fits it inside the window as large as it goes.");
    m_smooth->setToolTip("Smooth screen output. Off keeps hard pixel edges.");
    m_aspect->addItem("Native - the proportions of the real LCD (5:4)", static_cast<int>(AspectMode::Native));
    m_aspect->addItem("4:3 - Classic display aspect", static_cast<int>(AspectMode::FourThree));
    m_aspect->addItem("Square pixels - the frame's own proportions", static_cast<int>(AspectMode::Square));
    m_palette->addItem("Kit.com - the console's default", static_cast<int>(PaletteChoice::Kit));
    m_palette->addItem("Greenish", static_cast<int>(PaletteChoice::Greenish));
    m_palette->addItem("Grayish", static_cast<int>(PaletteChoice::Grayish));
    m_palette->addItem("Custom - the colours below", static_cast<int>(PaletteChoice::Custom));
    m_palette->setToolTip("The colours of the five shades of grey the LCD shows.");
    m_touchCursor->setToolTip("The Game.com has a touch screen; the cell under the pointer is outlined while the pointer is over the picture.");
    m_messages->addItem("Onscreen - over the picture", static_cast<int>(MessageMode::Onscreen));
    m_messages->addItem("Don't display messages", static_cast<int>(MessageMode::None));
    m_osdSize->setRange(8, 256);
    m_osdSize->setSuffix(" px");
    m_corner->addItem("Bottom left", static_cast<int>(OsdCorner::BottomLeft));
    m_corner->addItem("Bottom right", static_cast<int>(OsdCorner::BottomRight));
    m_corner->addItem("Top left", static_cast<int>(OsdCorner::TopLeft));
    m_corner->addItem("Top right", static_cast<int>(OsdCorner::TopRight));
    m_aspect->setObjectName("aspect");
    m_palette->setObjectName("palette");
    m_messages->setObjectName("messages");
    m_corner->setObjectName("osdCorner");
    m_osdSize->setObjectName("osdSize");
    m_strip->setObjectName("paletteStrip");

    auto* penRow = new QWidget(this);
    auto* penLayout = new QHBoxLayout(penRow);
    penLayout->setContentsMargins(0, 0, 0, 0);
    for (int i = 0; i < kPens; ++i) {
        auto* pen = new QPushButton(penRow);
        pen->setObjectName(QString("customPen%1").arg(i));
        pen->setToolTip(QString("Pen %1 of %2, %3").arg(i + 1).arg(kPens).arg(i == 0 ? "the blackest" : i == kPens - 1 ? "the whitest" : "from dark to light"));
        connect(pen, &QPushButton::clicked, this, [this, i] { chooseCustomPen(i); });
        penLayout->addWidget(pen, 1);
        m_pens[static_cast<std::size_t>(i)] = pen;
    }
    m_resetPens->setObjectName("resetCustomPalette");
    m_resetPens->setToolTip("Put the colours of the Kit.com palette into the custom palette");
    connect(m_resetPens, &QPushButton::clicked, this, [this] {
        for (int i = 0; i < kPens; ++i)
            m_custom[i] = kBuiltin[0][i];
        refreshPalette();
    });
    penLayout->addWidget(m_resetPens);
    connect(m_palette, &QComboBox::currentIndexChanged, this, [this] { refreshPalette(); });

    auto* output = new QGroupBox("Display Output", this);
    auto* outputLayout = new QVBoxLayout(output);
    outputLayout->addWidget(m_smooth);
    outputLayout->addWidget(m_touchCursor);

    auto* scaling = new QGroupBox("Scaling and Aspect Ratio", this);
    auto* scalingLayout = new QFormLayout(scaling);
    scalingLayout->addRow(m_maintainAspect);
    scalingLayout->addRow(m_integer);
    scalingLayout->addRow(m_stretch);
    scalingLayout->addRow("Aspect ratio:", m_aspect);

    auto* colours = new QGroupBox("LCD Palette", this);
    auto* coloursLayout = new QFormLayout(colours);
    coloursLayout->addRow("Palette:", m_palette);
    coloursLayout->addRow("Preview:", m_strip);
    coloursLayout->addRow("Custom colours:", penRow);

    auto* messages = new QGroupBox("Messages", this);
    auto* messagesLayout = new QFormLayout(messages);
    messagesLayout->addRow("Display messages:", m_messages);
    messagesLayout->addRow("Onscreen display size:", m_osdSize);
    messagesLayout->addRow("Message corner:", m_corner);

    auto* hint = new QLabel("Fullscreen: see Options > Shortcuts (Esc always leaves it).", this);
    hint->setWordWrap(true);
    hint->setEnabled(false);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(output);
    layout->addWidget(scaling);
    layout->addWidget(colours);
    layout->addWidget(messages);
    layout->addWidget(hint);
    layout->addStretch(1);
    alignFormLabels(this);

    setValues(settings);
}

void DisplayPage::setValues(const AppSettings& s)
{
    m_maintainAspect->setChecked(s.maintainAspect);
    m_integer->setChecked(s.integerScale);
    m_stretch->setChecked(s.stretch);
    m_smooth->setChecked(s.smooth);
    m_aspect->setCurrentIndex(m_aspect->findData(static_cast<int>(s.aspect)));
    m_custom = s.customPalette;
    while (m_custom.size() < kPens)
        m_custom << kBuiltin[0][m_custom.size()];
    m_palette->setCurrentIndex(m_palette->findData(static_cast<int>(s.palette)));
    m_touchCursor->setChecked(s.touchCursor);
    m_messages->setCurrentIndex(m_messages->findData(static_cast<int>(s.messages)));
    m_osdSize->setValue(s.osdSize);
    m_corner->setCurrentIndex(m_corner->findData(static_cast<int>(s.osdCorner)));
    refreshPalette();
}

void DisplayPage::applyTo(AppSettings& s) const
{
    s.maintainAspect = m_maintainAspect->isChecked();
    s.integerScale = m_integer->isChecked();
    s.stretch = m_stretch->isChecked();
    s.smooth = m_smooth->isChecked();
    s.aspect = static_cast<AspectMode>(m_aspect->currentData().toInt());
    s.palette = static_cast<PaletteChoice>(m_palette->currentData().toInt());
    s.customPalette = m_custom.mid(0, kPens);
    s.touchCursor = m_touchCursor->isChecked();
    s.messages = static_cast<MessageMode>(m_messages->currentData().toInt());
    s.osdSize = m_osdSize->value();
    s.osdCorner = static_cast<OsdCorner>(m_corner->currentData().toInt());
}

void DisplayPage::setCustomPen(int index, const QColor& color)
{
    if (index < 0 || index >= kPens || !color.isValid())
        return;
    m_custom[index] = color.name(QColor::HexRgb).toUpper();
    refreshPalette();
}

void DisplayPage::chooseCustomPen(int index)
{
    const QColor color = QColorDialog::getColor(QColor(m_custom[index]), this, QString("Pen %1 of %2").arg(index + 1).arg(kPens));
    if (color.isValid())
        setCustomPen(index, color);
}

void DisplayPage::refreshPalette()
{
    const auto choice = static_cast<PaletteChoice>(m_palette->currentData().toInt());
    QStringList shown;
    if (choice == PaletteChoice::Custom) {
        shown = m_custom;
    } else {
        const int row = choice == PaletteChoice::Greenish ? 1 : choice == PaletteChoice::Grayish ? 2 : 0;
        for (int i = 0; i < kPens; ++i)
            shown << kBuiltin[row][i];
    }
    static_cast<PaletteStrip*>(m_strip)->setColors(shown);
    for (int i = 0; i < kPens; ++i) {
        QPushButton* pen = m_pens[static_cast<std::size_t>(i)];
        pen->setText(m_custom[i]);
        pen->setIcon(QIcon(swatch(QColor(m_custom[i]))));
        pen->setEnabled(choice == PaletteChoice::Custom);
    }
    m_resetPens->setEnabled(choice == PaletteChoice::Custom);
}
