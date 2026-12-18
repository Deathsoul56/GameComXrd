// Copyright (c) 2026 GameComXrd contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// GameComCore - Qt-free driver around the Verilated Game.com model.
//
// The core owns the whole emulated machine: the Verilator model, the external
// BIOS image, the two cartridge slots and the 8 KB NVRAM.  The frontend only
// sees a framebuffer, 48 kHz mono audio, inputs and savestates, so the same
// driver can later be wrapped as a libretro core without touching the UI.
//
// ROM space (BIOS and cartridges) lives in host memory and is served to the
// model with the one-clock latency of the registered RAM it stands in for.
// That keeps savestates small and makes loading a cartridge instantaneous.

#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <functional>
#include <string>
#include <vector>

#include "Serial.h"

class VGameCom;
class VerilatedContext;

namespace gamecom {

inline constexpr int kScreenW = 200;
inline constexpr int kScreenH = 160;
inline constexpr std::size_t kFramebufferSize =
    static_cast<std::size_t>(kScreenW) * kScreenH;
inline constexpr std::size_t kNvramSize = 8192;
inline constexpr std::size_t kBiosSize = 262144;
inline constexpr std::size_t kMaxCartSize = 0x200000;  // 2 MB per slot
inline constexpr int kTouchCols = 12;
inline constexpr int kTouchRows = 10;
inline constexpr int kAudioRate = 48000;

// Physical button bits, matching the model's buttons input.
enum Button : std::uint16_t {
    BtnUp = 1u << 0,
    BtnDown = 1u << 1,
    BtnLeft = 1u << 2,
    BtnRight = 1u << 3,
    BtnMenu = 1u << 4,
    BtnSound = 1u << 5,
    BtnA = 1u << 6,
    BtnB = 1u << 7,
    BtnC = 1u << 8,
    BtnD = 1u << 9,
    BtnPause = 1u << 10,
    BtnPower = 1u << 11,
};

enum class Palette {
    Custom,  // Kit.com, the MiSTer default
    Greenish,
    Grayish,
};

struct Rgb {
    std::uint8_t r, g, b;
};

// The three five-pen LCD palettes from the MiSTer top level, ordered from
// shade 0 (blackest) to shade 4 (whitest).
const std::array<Rgb, 5>& paletteColors(Palette palette);

// Where a dump sits in the console's ROM window.  Dumps come in three layouts:
// padded (the 256 KB the BIOS owns is part of the file, header at 0x40005), a chip
// image (a power-of-two size, header at 0x5, mirrored through the whole window so the
// console finds the header at whichever 0x40005/0x80005/0x100005 its bank says) and
// unpadded (the console's view minus the BIOS: starts at 0x40000, header at 0x5).
struct CartInfo {
    bool present = false;
    std::size_t size = 0;
    std::uint32_t base = 0;      // console address the first byte maps to
    bool headerFound = false;    // "TigerDMGC" located at the expected offset
    std::string title;           // the 9 characters the header carries, trimmed; empty without a header
    std::uint32_t crc32 = 0;
};

struct CartLoadResult {
    bool ok = false;
    CartInfo info;
    std::string error;
};

// Inspects a dump without loading it.
CartInfo analyzeCart(const std::vector<std::uint8_t>& data);
std::uint32_t crc32(const std::uint8_t* data, std::size_t size);

class Core {
public:
    Core();
    ~Core();

    Core(const Core&) = delete;
    Core& operator=(const Core&) = delete;

    // Identifies the translated model; savestates are only valid within one.
    static const char* modelId();

    // ---------------------------------------------------------------- setup
    bool loadBios(const std::string& path, std::string* error = nullptr);
    bool loadBios(const std::vector<std::uint8_t>& data, std::string* error = nullptr);
    bool hasBios() const { return m_biosLoaded; }
    std::uint32_t biosCrc32() const { return m_biosCrc; }

    // Loads a dump into one of the two cartridge slots (0 or 1).
    CartLoadResult loadCart(int slot, const std::vector<std::uint8_t>& data);
    bool loadCartFile(int slot, const std::string& path, std::string* error = nullptr);
    void ejectCart(int slot);
    const CartInfo& cartInfo(int slot) const { return m_cart[slot].info; }
    bool cartPresent(int slot) const { return m_cart[slot].info.present; }
    const std::vector<std::uint8_t>& cartImage(int slot) const { return m_cart[slot].data; }

    // Cold or warm reset.  Must be called once after the BIOS is loaded; the
    // model stays in reset until then.
    void reset(bool warm = false);

    // ---------------------------------------------------------------- timing
    // Advances the model to the start of the next video frame (~75.47 Hz).
    void runFrame();
    // Plays the BIOS start-up (its animation and menu, tapping the cartridge icon) until it hands over to the cartridge
    // in slot 1. False if that did not happen within maxFrames of the animation, or there is no cartridge.
    bool runUntilGameStart(std::uint32_t maxFrames);
    void runCycles(std::uint64_t cycles);

    // --------------------------------------------------------------- outputs
    // 200x160 shades 0 (black) .. 4 (white); see paletteColors().
    const std::uint8_t* framebuffer() const { return m_fb.data(); }

    // 48 kHz mono signed samples produced since the last pull.
    std::size_t audioAvailable() const;
    std::size_t audioPull(std::int16_t* dst, std::size_t maxFrames);
    void audioDiscard();

    // ---------------------------------------------------------------- inputs
    void setButtons(std::uint16_t mask);
    std::uint16_t buttons() const { return m_buttons; }
    // Stylus on the 12x10 touch grid.
    void setTouch(int cellX, int cellY, bool pressed);
    // Same, from a position on the 200x160 screen.
    void setTouchPixel(int x, int y, bool pressed);
    // Cursor overlay drawn by the video module on a touch cell.
    void setCursor(bool visible, int cellX, int cellY);
    static void pixelToCell(int x, int y, int* cellX, int* cellY);
    void setStopDisable(bool disable);

    // The serial port the Internet cartridges talk through. Off, the pins idle (nothing is listening).
    void setSerialEnabled(bool enabled);
    bool serialEnabled() const { return m_serialEnabled; }
    void setSerialBaud(int baud);
    SerialLine& serial() { return m_serial; }
    // The console's DTR output (high when it wants the modem on the line).
    bool serialDtr() const;
    bool stopDisable() const { return m_stopDisable; }
    void setRtc(std::chrono::system_clock::time_point now);
    void setRtc(const std::tm& localTime);

    // --------------------------------------------------------------- storage
    // Host mirror of the console's 8 KB NVRAM, kept current while running.
    const std::array<std::uint8_t, kNvramSize>& nvram() const { return m_nvram; }
    // Replaces the NVRAM contents (e.g. from a .sav file).
    void setNvram(const std::uint8_t* data, std::size_t size);
    // Incremented on every console write to NVRAM; cheap dirty detection.
    std::uint64_t nvramWriteCount() const { return m_nvramWrites; }

    // ------------------------------------------------------------ savestates
    // The blob covers the whole model plus the NVRAM mirror, but not ROM data.
    std::vector<std::uint8_t> saveState();
    bool loadState(const std::vector<std::uint8_t>& blob, std::string* error = nullptr);
    bool saveStateFile(const std::string& path, std::string* error = nullptr);
    bool loadStateFile(const std::string& path, std::string* error = nullptr);

    // ------------------------------------------------------------- diagnostics
    std::uint64_t totalCycles() const { return m_totalCycles; }
    std::uint64_t totalFrames() const { return m_totalFrames; }
    // Model clock ticks per second of emulated time.
    static constexpr std::uint32_t clockHz() { return 10000000; }
    std::string lastError() const { return m_lastError; }

    struct DebugState {
        std::uint16_t pc = 0;
        std::uint8_t cpuState = 0;
        bool stopped = false;
        bool halted = false;
        bool displayOn = false;
    };
    DebugState debugState() const;

    // One call per instruction the RTL starts to execute (its decode beat). Used to compare the native core with the model.
    struct InstructionTrace {
        std::uint64_t beat = 0;      // phi0 beats since power-on
        std::uint16_t pc = 0;        // address after the opcode byte
        std::uint8_t opcode = 0;
        std::uint8_t ps0 = 0, ps1 = 0;
        std::uint16_t sp = 0;
        std::uint8_t regs[16] = {};  // R0..R15 of the active bank
    };
    void setInstructionTrace(std::function<void(const InstructionTrace&)> trace) { m_trace = std::move(trace); }

private:
    struct Slot {
        CartInfo info;
        std::vector<std::uint8_t> data;
        std::uint32_t mask = 0;
    };

    void tick();
    void prepareModelDefaults();
    SerialLine m_serial;
    bool m_serialEnabled = false;
    std::function<void(const InstructionTrace&)> m_trace;
    int m_traceState = 0;
    void ensureReset();
    void syncRomLatch();
    std::uint8_t cartByte(int slot, std::uint32_t consoleAddr) const;
    void writeNvramToModel();

    VGameCom* m_top = nullptr;
    VerilatedContext* m_ctx = nullptr;

    std::array<std::uint8_t, kFramebufferSize> m_fb{};
    std::array<std::uint8_t, kNvramSize> m_nvram{};
    std::uint64_t m_nvramWrites = 0;

    std::vector<std::int16_t> m_audio;
    std::size_t m_audioRead = 0;
    std::int64_t m_audioAcc = 0;
    std::uint32_t m_audioCount = 0;
    std::uint32_t m_audioPhase = 0;

    std::uint16_t m_buttons = 0;
    bool m_stopDisable = false;
    bool m_touchActive = false;
    std::uint8_t m_touchX = 0;
    std::uint8_t m_touchY = 0;
    bool m_cursorVisible = false;
    std::uint8_t m_cursorX = 0;
    std::uint8_t m_cursorY = 0;
    bool m_rtcToggle = false;

    std::array<Slot, 2> m_cart{};
    std::vector<std::uint8_t> m_bios;
    std::uint32_t m_biosCrc = 0;
    bool m_biosLoaded = false;
    bool m_resetDone = false;

    // Address the ROM latch captured before the last clock edge.
    std::uint32_t m_biosSeen = 0;
    std::uint32_t m_cartSeen = 0;
    bool m_cartSlot2Seen = false;

    std::uint64_t m_totalCycles = 0;
    std::uint64_t m_totalFrames = 0;
    std::string m_lastError;
};

}  // namespace gamecom
