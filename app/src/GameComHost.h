#pragma once

#include <QByteArray>
#include <QImage>
#include <QString>
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>

#include "AppSettings.h"
#include "GameComCore.h"
#include "ModemBridge.h"
#include "PadButton.h"

// Qt-facing wrapper around gamecom::Core: loads games (including from a .zip), turns the shades of the LCD into
// pictures and hands the audio over, the way the emulation thread expects from any core.
//
// Everything that touches the core runs on the emulation thread (or with it stopped); the input setters are the
// exception and may be called from any thread.
class GameComHost {
public:
    struct AvInfo {
        double fps = 75.48;
        double sampleRate = gamecom::kAudioRate;
        double aspectRatio = 5.0 / 4.0;
    };

    // The image wraps host memory and is only valid during the call; copy it to keep it.
    using VideoCallback = std::function<void(const QImage&, double aspectRatio)>;
    using AudioCallback = std::function<void(const int16_t*, size_t frames)>;

    GameComHost();
    ~GameComHost();
    GameComHost(const GameComHost&) = delete;
    GameComHost& operator=(const GameComHost&) = delete;

    // The console's ROM, normally bios/boot.rom. False, with `error` set, when it is missing or not the right size.
    bool loadBios(const QString& path, QString* error);
    bool hasBios() const { return m_core.hasBios(); }

    // Loads and powers on a cartridge; `path` may be a .zip holding one .bin. Nothing is changed when it fails.
    bool loadGame(const QString& path, QString* error);
    void unloadGame();
    bool hasGame() const { return m_hasGame; }
    const gamecom::CartInfo& cartInfo() const { return m_core.cartInfo(0); }
    // Boots the BIOS with no cartridge (its own menu).
    bool bootBios(QString* error);

    // Runs one frame and delivers its picture and sound.
    void run();
    // `powerCycle` is a cold boot; otherwise a warm one that keeps the console's memory.
    void reset(bool powerCycle);

    const AvInfo& avInfo() const { return m_av; }

    // A held button; safe to call from any thread.
    void setButtons(unsigned mask) { m_buttons.store(mask, std::memory_order_relaxed); }
    // The stylus on the 200x160 screen, or lifted; safe to call from any thread.
    void setStylus(int x, int y, bool down);
    void setCursor(bool visible, int x, int y);

    void setPalette(PaletteChoice choice, const QStringList& custom);
    void setSkipVideo(bool skip) { m_skipVideo.store(skip, std::memory_order_relaxed); }
    void setVideoCallback(VideoCallback cb) { m_video = std::move(cb); }
    void setAudioCallback(AudioCallback cb) { m_audio = std::move(cb); }
    void setStopScreenSkipped(bool skipped);
    void setClock(const QDateTime& when);

    // Starts games after the BIOS animation, from a state kept for the game (see buildBootCache). Without that
    // state a game still boots the normal way.
    void setSkipBios(bool skip) { m_skipBios = skip; }
    void setBootCacheDir(const QString& dir) { m_bootCacheDir = dir; }
    // True when the state for the loaded game and BIOS is on disk.
    bool hasBootCache() const;
    // Plays the BIOS start-up once in a scratch console and keeps the state it ends in. Slow (seconds); safe to call
    // from another thread while the emulation thread is stopped. False, with rror set, when it did not work.
    bool buildBootCache(QString* error);

    // Connects the console's serial port to a virtual modem (or disconnects it): what the Internet cartridges need.
    // Call it with the emulation thread idle. Returns the phone book lines that were not understood.
    QStringList setModem(bool enabled, int baud, const QStringList& phoneBook);
    ModemBridge* modem() { return m_modem.get(); }

    // The console's 8 KB of memory the games save into.
    QByteArray saveRam() const;
    bool setSaveRam(const QByteArray& data, QString* warning);
    // A counter that changes whenever the console writes to it (cheap change detection for autosave).
    std::uint64_t saveRamWrites() const { return m_core.nvramWriteCount(); }

    bool supportsStates() const { return m_hasGame; }
    bool serialize(QByteArray* state, QString* error);
    bool unserialize(const QByteArray& state, QString* error);

    // The last picture produced, in colour (a copy; GUI thread).
    QImage lastFrame() const { return m_lastFrame; }
    // Identifies the translated model, to tell states of other builds apart.
    static QString coreVersion() { return QString::fromLatin1(gamecom::Core::modelId()); }

    gamecom::Core& core() { return m_core; }

private:
    void rebuildPalette();
    void applyInput();
    QString bootCachePath() const;
    bool applyBootCache(bool keepMemory);

    gamecom::Core m_core;
    bool m_hasGame = false;
    AvInfo m_av;
    VideoCallback m_video;
    AudioCallback m_audio;
    std::atomic<unsigned> m_buttons{0};
    std::atomic<bool> m_skipVideo{false};
    std::atomic<int> m_stylus{-1}; // packed (y << 16) | x while down, -1 when lifted
    std::atomic<int> m_cursor{-1};
    bool m_stopSkipped = false;
    bool m_skipBios = false;
    bool m_saveRamSet = false;
    QString m_bootCacheDir;
    std::vector<std::uint8_t> m_biosBytes;
    std::vector<std::uint8_t> m_cartBytes;
    QDateTime m_clock;
    std::unique_ptr<ModemBridge> m_modem;
    PaletteChoice m_paletteChoice = PaletteChoice::Kit;
    QStringList m_customPalette;
    std::array<QRgb, 8> m_colors{};
    QImage m_frame{gamecom::kScreenW, gamecom::kScreenH, QImage::Format_RGB32};
    QImage m_lastFrame;
    std::array<std::int16_t, 2048> m_audioBuffer{};
};
