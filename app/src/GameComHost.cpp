#include "GameComHost.h"

#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <algorithm>

#include "ZipRead.h"

namespace {

bool isCartridgeName(const QString& name)
{
    const QString ext = QFileInfo(name).suffix().toLower();
    return ext == "bin" || ext == "tgc";
}

QRgb toRgb(const gamecom::Rgb& c)
{
    return qRgb(c.r, c.g, c.b);
}

}

GameComHost::GameComHost()
{
    m_customPalette = AppSettings().customPalette;
    rebuildPalette();
    m_frame.fill(Qt::black);
}

GameComHost::~GameComHost() = default;

bool GameComHost::loadBios(const QString& path, QString* error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QString("Cannot open the BIOS %1: %2").arg(path, file.errorString());
        return false;
    }
    const QByteArray data = file.readAll();
    std::string message;
    const std::vector<std::uint8_t> bytes(data.begin(), data.end());
    if (!m_core.loadBios(bytes, &message)) {
        if (error)
            *error = QString("%1 is not a usable BIOS: %2").arg(path, QString::fromStdString(message));
        return false;
    }
    m_biosBytes = bytes;
    return true;
}

bool GameComHost::loadGame(const QString& path, QString* error)
{
    QByteArray data;
    if (QFileInfo(path).suffix().compare("zip", Qt::CaseInsensitive) == 0) {
        for (const ZipEntry& entry : zipEntries(path)) {
            if (!isCartridgeName(entry.name))
                continue;
            if (entry.size > gamecom::kMaxCartSize) {
                if (error)
                    *error = QString("%1 in %2 is larger than a cartridge can be").arg(entry.name, path);
                return false;
            }
            data = zipReadHead(path, entry, static_cast<int>(entry.size));
            if (data.size() == static_cast<qsizetype>(entry.size))
                break;
            data.clear();
        }
        if (data.isEmpty()) {
            if (error)
                *error = QString("%1 holds no readable Game.com cartridge").arg(path);
            return false;
        }
    } else {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            if (error)
                *error = QString("Cannot open %1: %2").arg(path, file.errorString());
            return false;
        }
        data = file.readAll();
    }

    const std::vector<std::uint8_t> bytes(data.begin(), data.end());
    const gamecom::CartLoadResult result = m_core.loadCart(0, bytes);
    if (!result.ok) {
        if (error)
            *error = QString::fromStdString(result.error);
        return false;
    }
    m_hasGame = true;
    m_cartBytes = bytes;
    m_saveRamSet = false;
    return true;
}

void GameComHost::unloadGame()
{
    m_core.ejectCart(0);
    m_hasGame = false;
}

bool GameComHost::bootBios(QString* error)
{
    if (!hasBios()) {
        if (error)
            *error = "No BIOS is loaded";
        return false;
    }
    unloadGame();
    reset(true);
    return true;
}

void GameComHost::reset(bool powerCycle)
{
    m_core.setStopDisable(m_stopSkipped || m_skipBios);
    m_core.reset(!powerCycle);
    if (m_skipBios && m_hasGame)
        applyBootCache(!powerCycle || m_saveRamSet);
    m_frame.fill(Qt::black);
}

QString GameComHost::bootCachePath() const
{
    if (m_bootCacheDir.isEmpty() || !m_hasGame || !m_core.hasBios())
        return {};
    const gamecom::CartInfo& cart = m_core.cartInfo(0);
    return QString("%1/%2_%3.boot")
        .arg(m_bootCacheDir)
        .arg(m_core.biosCrc32(), 8, 16, QLatin1Char('0'))
        .arg(cart.crc32, 8, 16, QLatin1Char('0'));
}

bool GameComHost::hasBootCache() const
{
    const QString path = bootCachePath();
    return !path.isEmpty() && QFileInfo(path).size() > 0;
}

// The state is the console right when the BIOS hands over to the game. The game's own memory, when it has a save or
// the console is only being reset, is put back over it so nothing of the player's progress is lost.
bool GameComHost::applyBootCache(bool keepMemory)
{
    const QString path = bootCachePath();
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray data = file.readAll();
    file.close();

    const std::array<std::uint8_t, gamecom::kNvramSize> memory = m_core.nvram();
    const std::vector<std::uint8_t> blob(data.begin(), data.end());
    if (!m_core.loadState(blob, nullptr)) {
        QFile::remove(path);
        return false;
    }
    if (keepMemory)
        m_core.setNvram(memory.data(), memory.size());
    if (m_clock.isValid())
        setClock(m_clock);
    return true;
}

bool GameComHost::buildBootCache(QString* error)
{
    const QString path = bootCachePath();
    if (path.isEmpty() || m_biosBytes.empty() || m_cartBytes.empty()) {
        if (error)
            *error = "No game or BIOS to prepare a start for";
        return false;
    }

    gamecom::Core scratch;
    std::string message;
    if (!scratch.loadBios(m_biosBytes, &message) || !scratch.loadCart(0, m_cartBytes).ok) {
        if (error)
            *error = QString::fromStdString(message);
        return false;
    }
    scratch.setStopDisable(true);
    scratch.reset(false);
    if (!scratch.runUntilGameStart(1500)) {
        if (error)
            *error = "The end of the BIOS start-up was not recognised";
        return false;
    }

    const std::vector<std::uint8_t> blob = scratch.saveState();
    QDir().mkpath(m_bootCacheDir);
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)
        || out.write(reinterpret_cast<const char*>(blob.data()), static_cast<qint64>(blob.size())) != static_cast<qint64>(blob.size())
        || !out.commit()) {
        if (error)
            *error = QString("Cannot write %1: %2").arg(path, out.errorString());
        return false;
    }
    return true;
}

void GameComHost::setStopScreenSkipped(bool skipped)
{
    m_stopSkipped = skipped;
    m_core.setStopDisable(skipped);
}

QStringList GameComHost::setModem(bool enabled, int baud, const QStringList& phoneBook)
{
    QStringList rejected;
    if (enabled) {
        if (!m_modem)
            m_modem = std::make_unique<ModemBridge>();
        rejected = m_modem->setPhoneBook(phoneBook);
        m_modem->setBaud(baud);
        m_core.setSerialBaud(baud);
        m_core.setSerialEnabled(true);
        m_modem->attach(m_core);
    } else {
        if (m_modem)
            m_modem->detach(m_core);
        m_core.setSerialEnabled(false);
        m_modem.reset();
    }
    return rejected;
}

void GameComHost::setClock(const QDateTime& when)
{
    m_clock = when;
    const QDateTime local = when.toLocalTime();
    std::tm tm{};
    tm.tm_year = local.date().year() - 1900;
    tm.tm_mon = local.date().month() - 1;
    tm.tm_mday = local.date().day();
    tm.tm_hour = local.time().hour();
    tm.tm_min = local.time().minute();
    tm.tm_sec = local.time().second();
    m_core.setRtc(tm);
}

void GameComHost::setStylus(int x, int y, bool down)
{
    m_stylus.store(down ? ((y & 0xFFFF) << 16) | (x & 0xFFFF) : -1, std::memory_order_relaxed);
}

void GameComHost::setCursor(bool visible, int x, int y)
{
    m_cursor.store(visible ? ((y & 0x7FFF) << 16) | (x & 0xFFFF) : -1, std::memory_order_relaxed);
}

void GameComHost::applyInput()
{
    m_core.setButtons(static_cast<std::uint16_t>(m_buttons.load(std::memory_order_relaxed)));

    const int stylus = m_stylus.load(std::memory_order_relaxed);
    if (stylus >= 0)
        m_core.setTouchPixel(stylus & 0xFFFF, (stylus >> 16) & 0xFFFF, true);
    else
        m_core.setTouch(0, 0, false);

    const int cursor = m_cursor.load(std::memory_order_relaxed);
    if (cursor >= 0) {
        int cx = 0, cy = 0;
        gamecom::Core::pixelToCell(cursor & 0xFFFF, (cursor >> 16) & 0x7FFF, &cx, &cy);
        m_core.setCursor(true, cx, cy);
    } else {
        m_core.setCursor(false, 0, 0);
    }
}

void GameComHost::setPalette(PaletteChoice choice, const QStringList& custom)
{
    m_paletteChoice = choice;
    if (custom.size() == AppSettings::kCustomPaletteColors)
        m_customPalette = custom;
    rebuildPalette();
}

void GameComHost::rebuildPalette()
{
    std::array<QRgb, 5> pens{};
    if (m_paletteChoice == PaletteChoice::Custom) {
        for (int i = 0; i < 5; ++i)
            pens[static_cast<std::size_t>(i)] = QColor(m_customPalette.value(i)).rgb();
    } else {
        const gamecom::Palette palette = m_paletteChoice == PaletteChoice::Greenish ? gamecom::Palette::Greenish
            : m_paletteChoice == PaletteChoice::Grayish                              ? gamecom::Palette::Grayish
                                                                                     : gamecom::Palette::Custom;
        const auto& colors = gamecom::paletteColors(palette);
        for (std::size_t i = 0; i < 5; ++i)
            pens[i] = toRgb(colors[i]);
    }
    for (std::size_t i = 0; i < m_colors.size(); ++i)
        m_colors[i] = pens[std::min<std::size_t>(i, 4)];
}

void GameComHost::run()
{
    applyInput();
    m_core.runFrame();
    if (m_modem)
        m_modem->pump(m_core, 1.0 / m_av.fps);

    if (!m_skipVideo.load(std::memory_order_relaxed)) {
        const std::uint8_t* shades = m_core.framebuffer();
        for (int y = 0; y < gamecom::kScreenH; ++y) {
            QRgb* row = reinterpret_cast<QRgb*>(m_frame.scanLine(y));
            const std::uint8_t* source = shades + static_cast<std::size_t>(y) * gamecom::kScreenW;
            for (int x = 0; x < gamecom::kScreenW; ++x)
                row[x] = m_colors[source[x] & 7];
        }
        if (m_video)
            m_video(m_frame, m_av.aspectRatio);
    }

    std::size_t got;
    while ((got = m_core.audioPull(m_audioBuffer.data(), m_audioBuffer.size())) > 0) {
        if (m_audio)
            m_audio(m_audioBuffer.data(), got);
    }
}

QByteArray GameComHost::saveRam() const
{
    const auto& nv = m_core.nvram();
    return QByteArray(reinterpret_cast<const char*>(nv.data()), static_cast<qsizetype>(nv.size()));
}

bool GameComHost::setSaveRam(const QByteArray& data, QString* warning)
{
    if (static_cast<std::size_t>(data.size()) > gamecom::kNvramSize && warning)
        *warning = QString("The save file is %1 bytes, longer than the console's %2; the rest is ignored")
                       .arg(data.size())
                       .arg(gamecom::kNvramSize);
    m_core.setNvram(reinterpret_cast<const std::uint8_t*>(data.constData()), static_cast<std::size_t>(data.size()));
    m_saveRamSet = !data.isEmpty();
    return true;
}

bool GameComHost::serialize(QByteArray* state, QString* error)
{
    if (!m_hasGame) {
        if (error)
            *error = "No game is running";
        return false;
    }
    const std::vector<std::uint8_t> blob = m_core.saveState();
    *state = QByteArray(reinterpret_cast<const char*>(blob.data()), static_cast<qsizetype>(blob.size()));
    return true;
}

bool GameComHost::unserialize(const QByteArray& state, QString* error)
{
    const std::vector<std::uint8_t> blob(state.begin(), state.end());
    std::string message;
    if (!m_core.loadState(blob, &message)) {
        if (error)
            *error = QString::fromStdString(message);
        return false;
    }
    return true;
}
