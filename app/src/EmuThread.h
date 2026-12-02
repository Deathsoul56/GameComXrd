#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>

#include "AppSettings.h"

class AudioOutput;
class GameComHost;

// How fast and how smoothly the emulation runs.
struct SpeedConfig {
    SpeedMethod method = SpeedMethod::SoundSync;
    double ratio = 1.0; // speed relative to the console's own rate
    double fastForwardRatio = 4.0; // speed while fast-forward is held; one frame in (ratio) is drawn
    int bufferMs = 64; // sound synchronization: how much audio is kept queued is half of this
};

// Runs the console on its own thread so menus, window moves and painting on the GUI thread can never stall
// emulation. Pacing follows the audio device clock; without audio, or when the user asks for it, it falls back to the
// system clock. Also runs single frames while paused.
class EmuThread {
public:
    using InputPoller = std::function<void()>;

    EmuThread(GameComHost& core, AudioOutput* audio, InputPoller pollInput);
    ~EmuThread();
    EmuThread(const EmuThread&) = delete;
    EmuThread& operator=(const EmuThread&) = delete;

    // Called on this thread after every frame the console runs, with it idle. Set before start().
    void setFrameHook(std::function<void()> hook) { m_frameHook = std::move(hook); }
    void start();
    void stop();
    void setPaused(bool paused);
    bool paused() const { return m_paused; }
    // Runs one frame while paused.
    void stepFrame();
    // True while the frame being run is a single step, so the audio callback can treat it differently.
    bool stepping() const { return m_stepping; }

    void setSpeed(const SpeedConfig& speed);
    void setFastForward(bool on) { m_fastForward = on; }
    bool fastForward() const { return m_fastForward; }

    // Runs fn while the emulation thread is between frames, for operations that touch the console.
    template <class F>
    void withCore(F&& fn)
    {
        std::lock_guard<std::mutex> lock(m_coreMutex);
        fn();
    }

    // Frames emulated since the previous call; the two counters are independent so --stats and the frame rate
    // overlay do not steal from each other.
    int takeFrameCount() { return m_frames.exchange(0); }
    int takeFpsFrames() { return m_fpsFrames.exchange(0); }

private:
    void loop();
    void waitForAudioDrain(int targetBytes, int64_t frameNs);
    void sleepUntil(int64_t deadlineNs);
    SpeedConfig speed() const;

    GameComHost& m_core;
    AudioOutput* m_audio;
    InputPoller m_pollInput;
    std::function<void()> m_frameHook;

    std::thread m_thread;
    std::mutex m_coreMutex;
    std::mutex m_pauseMutex;
    mutable std::mutex m_speedMutex;
    std::condition_variable m_pauseChanged;
    SpeedConfig m_speed;
    std::atomic<bool> m_stop{false};
    std::atomic<bool> m_paused{false};
    std::atomic<bool> m_step{false};
    std::atomic<bool> m_stepping{false};
    std::atomic<bool> m_fastForward{false};
    std::atomic<bool> m_audioStarted{false};
    std::atomic<int> m_frames{0};
    std::atomic<int> m_fpsFrames{0};
};
