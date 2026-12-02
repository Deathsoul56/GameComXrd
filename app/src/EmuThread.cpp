#include "EmuThread.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>

#include "AudioOutput.h"
#include "GameComHost.h"

namespace {

// Longest wait for the audio device to drain before the frame is run anyway (device stalled or unplugged).
constexpr int kMaxWaitFrames = 4;
// Lateness, in frames, beyond which the clock timeline restarts instead of running a burst to catch up.
constexpr int kResyncFrames = 4;

}

EmuThread::EmuThread(GameComHost& core, AudioOutput* audio, InputPoller pollInput)
    : m_core(core)
    , m_audio(audio && audio->isOpen() ? audio : nullptr)
    , m_pollInput(std::move(pollInput))
{
}

EmuThread::~EmuThread()
{
    stop();
}

void EmuThread::setSpeed(const SpeedConfig& speed)
{
    std::lock_guard<std::mutex> lock(m_speedMutex);
    m_speed = speed;
}

SpeedConfig EmuThread::speed() const
{
    std::lock_guard<std::mutex> lock(m_speedMutex);
    return m_speed;
}

void EmuThread::start()
{
    if (m_thread.joinable())
        return;
    m_stop = false;
    m_thread = std::thread([this] { loop(); });
}

void EmuThread::stop()
{
    {
        std::lock_guard<std::mutex> lock(m_pauseMutex);
        m_stop = true;
    }
    m_pauseChanged.notify_all();
    if (m_thread.joinable())
        m_thread.join();
}

void EmuThread::setPaused(bool paused)
{
    if (m_audio && paused)
        m_audio->setPaused(true);
    {
        std::lock_guard<std::mutex> lock(m_pauseMutex);
        m_paused = paused;
    }
    if (m_audio && !paused && m_audioStarted)
        m_audio->setPaused(false);
    m_pauseChanged.notify_all();
}

void EmuThread::stepFrame()
{
    {
        std::lock_guard<std::mutex> lock(m_pauseMutex);
        m_step = true;
    }
    m_pauseChanged.notify_all();
}

void EmuThread::sleepUntil(int64_t deadlineNs)
{
    const int64_t remaining = deadlineNs - static_cast<int64_t>(SDL_GetTicksNS());
    if (remaining > 0)
        SDL_DelayPrecise(static_cast<Uint64>(remaining));
}

void EmuThread::waitForAudioDrain(int targetBytes, int64_t frameNs)
{
    const int64_t giveUp = static_cast<int64_t>(SDL_GetTicksNS()) + frameNs * kMaxWaitFrames;
    while (!m_stop && !m_paused && m_audio->queuedBytes() >= targetBytes
           && static_cast<int64_t>(SDL_GetTicksNS()) < giveUp) {
        SDL_DelayNS(500'000);
    }
}

void EmuThread::loop()
{
    const GameComHost::AvInfo av = m_core.avInfo();
    const int64_t baseFrameNs = static_cast<int64_t>(1e9 / av.fps);
    int64_t nextNs = static_cast<int64_t>(SDL_GetTicksNS());
    uint64_t frameIndex = 0;
    bool behind = false;
    float audioRatio = 1.0f;
    // How long the emulation itself takes per frame (waiting excluded): when it cannot keep up with the speed asked
    // for, the sound is slowed to what it can deliver instead of running dry and crackling.
    double emulationNs = static_cast<double>(baseFrameNs);

    while (!m_stop) {
        bool stepping = false;
        if (m_paused) {
            std::unique_lock<std::mutex> lock(m_pauseMutex);
            m_pauseChanged.wait(lock, [this] { return m_stop || !m_paused || m_step; });
            if (m_stop)
                break;
            if (m_paused) {
                m_step = false;
                stepping = true;
            }
            nextNs = static_cast<int64_t>(SDL_GetTicksNS());
        }

        const SpeedConfig cfg = speed();
        const bool fastForward = m_fastForward && !stepping;

        // Fast-forward draws one frame in (ratio): the rest are only emulated.
        bool skipVideo = false;
        if (fastForward)
            skipVideo = frameIndex % static_cast<uint64_t>(std::max(1.0, cfg.fastForwardRatio)) != 0;
        // A single step exists to be seen.
        m_core.setSkipVideo(skipVideo && !stepping);
        const uint64_t pushedBefore = m_audio ? m_audio->pushedBytes() : 0;
        m_stepping = stepping;
        const int64_t emulationStart = static_cast<int64_t>(SDL_GetTicksNS());
        {
            std::lock_guard<std::mutex> lock(m_coreMutex);
            if (m_pollInput)
                m_pollInput();
            m_core.run();
            if (m_frameHook)
                m_frameHook();
        }
        if (!stepping)
            emulationNs += (static_cast<double>(static_cast<int64_t>(SDL_GetTicksNS()) - emulationStart) - emulationNs) * 0.1;
        ++frameIndex;
        ++m_frames;
        ++m_fpsFrames;
        if (stepping)
            continue;

        const double ratio = cfg.ratio;
        // Fast-forward plays the sound faster too (higher pitched) unless the frontend drops it.
        float wantedAudio = fastForward ? static_cast<float>(cfg.fastForwardRatio) : static_cast<float>(ratio);
        const float achievable = static_cast<float>(static_cast<double>(baseFrameNs) / std::max(emulationNs, 1.0));
        if (achievable < wantedAudio * 0.95f)
            wantedAudio = std::max(0.2f, std::round(achievable * 0.95f * 50.0f) / 50.0f);
        if (m_audio && audioRatio != wantedAudio) {
            audioRatio = wantedAudio;
            m_audio->setSpeedRatio(audioRatio);
        }

        // A core that produced no audio this frame (or whose audio is being dropped, as in fast-forward or rewind)
        // cannot be paced by the audio clock.
        const bool audioPaced = cfg.method == SpeedMethod::SoundSync && !fastForward && m_audio
            && m_audio->pushedBytes() != pushedBefore;
        if (audioPaced) {
            const int targetBytes = std::max(static_cast<int>(av.sampleRate / av.fps * 4),
                                             static_cast<int>(av.sampleRate * 4 * (cfg.bufferMs / 2.0) / 1000.0));
            // The device stays paused until the queue is primed, so playback never starts on an empty buffer.
            if (!m_audioStarted && m_audio->queuedBytes() >= targetBytes) {
                m_audioStarted = true;
                if (!m_paused)
                    m_audio->setPaused(false);
            }
            if (m_audioStarted)
                waitForAudioDrain(targetBytes, baseFrameNs);
            nextNs = static_cast<int64_t>(SDL_GetTicksNS());
            behind = false;
        } else if (cfg.method == SpeedMethod::Unlimited) {
            nextNs = static_cast<int64_t>(SDL_GetTicksNS());
            behind = false;
        } else {
            const double speedUp = fastForward ? cfg.fastForwardRatio : std::max(0.05, ratio);
            const int64_t frameNs = static_cast<int64_t>(double(baseFrameNs) / speedUp);
            nextNs += frameNs;
            sleepUntil(nextNs);
            const int64_t late = static_cast<int64_t>(SDL_GetTicksNS()) - nextNs;
            behind = late >= frameNs;
            if (late > frameNs * kResyncFrames)
                nextNs = static_cast<int64_t>(SDL_GetTicksNS());
        }
    }
}
