// Copyright (c) 2026 GameComXrd contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "GameComCore.h"

#include "VGameCom.h"
#include "verilated.h"
#include "verilated_save.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>

#ifndef GAMECOM_MODEL_ID
#define GAMECOM_MODEL_ID "unknown"
#endif

namespace gamecom {

namespace {

constexpr std::uint32_t kClockHz = Core::clockHz();
// A native frame is ~132k model ticks; give up if the video timing stalls.
constexpr std::uint64_t kMaxFrameCycles = 4u * 132480u;
constexpr std::uint32_t kStateMagic = 0x53584347;  // "GCXS"
constexpr std::uint32_t kStateVersion = 1;
constexpr std::size_t kModelIdLen = 16;

constexpr std::array<std::array<Rgb, 5>, 3> kPalettes{{
    // DEFAULT_CUSTOM_PALETTE ("Kit.com"), black to white as RGB888.
    {{{0x42, 0x4B, 0x3B}, {0x73, 0x7D, 0x5E}, {0xA7, 0xAF, 0x86},
      {0xD4, 0xD8, 0xBA}, {0xE7, 0xE8, 0xD6}}},
    // PALETTE_GREENISH.
    {{{0x4C, 0x4D, 0x3C}, {0x7A, 0x7A, 0x5F}, {0xA4, 0xA4, 0x8A},
      {0xC9, 0xC8, 0xB6}, {0xE1, 0xE0, 0xD4}}},
    // PALETTE_GRAYISH.
    {{{0x5A, 0x51, 0x41}, {0x8C, 0x80, 0x68}, {0xB9, 0xAC, 0x90},
      {0xDE, 0xD4, 0xC0}, {0xED, 0xE7, 0xD8}}},
}};

// Centres of the 12x10 touch cells in screen pixels (the video module draws
// its cursor there), used to map a pointer position back to a cell.
constexpr int kCellCenterX[kTouchCols] = {8, 25, 42, 58, 75, 92, 108, 125, 142, 158, 175, 192};

std::uint8_t toBcd(std::uint32_t value) {
    return static_cast<std::uint8_t>(((value / 10) % 10) << 4 | (value % 10));
}

bool readFile(const std::string& path, std::vector<std::uint8_t>& out, std::string* error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        if (error) *error = "cannot open '" + path + "'";
        return false;
    }
    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    if (size < 0) {
        if (error) *error = "cannot determine the size of '" + path + "'";
        return false;
    }
    file.seekg(0, std::ios::beg);
    out.resize(static_cast<std::size_t>(size));
    if (size > 0) {
        file.read(reinterpret_cast<char*>(out.data()), size);
        if (!file) {
            if (error) *error = "cannot read '" + path + "'";
            return false;
        }
    }
    return true;
}

bool writeFile(const std::string& path, const std::vector<std::uint8_t>& data,
               std::string* error) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        if (error) *error = "cannot create '" + path + "'";
        return false;
    }
    file.write(reinterpret_cast<const char*>(data.data()),
               static_cast<std::streamsize>(data.size()));
    if (!file) {
        if (error) *error = "cannot write '" + path + "'";
        return false;
    }
    return true;
}

std::uint32_t mirrorMask(std::size_t size) {
    std::uint32_t mask = 1;
    while (mask < size - 1) mask = (mask << 1) | 1u;
    return size <= 1 ? 0 : mask;
}

bool hasHeaderAt(const std::vector<std::uint8_t>& data, std::size_t offset) {
    static constexpr char kSig[] = "TigerDMGC";
    return data.size() >= offset + 9 && std::memcmp(data.data() + offset, kSig, 9) == 0;
}

// In-memory Verilator (de)serialisers.
class MemorySave final : public VerilatedSerialize {
public:
    explicit MemorySave(std::vector<std::uint8_t>* out) : m_out(out) {
        m_isOpen = true;
        m_filename = "<memory>";
        header();
    }
    ~MemorySave() override = default;
    void finish() {
        trailer();
        flush();
    }
    void flush() override {
        m_out->insert(m_out->end(), m_bufp, m_cp);
        m_cp = m_bufp;
    }
    void close() override { finish(); }

private:
    std::vector<std::uint8_t>* m_out;
};

class MemoryRestore final : public VerilatedDeserialize {
public:
    MemoryRestore(const std::uint8_t* data, std::size_t size) : m_src(data), m_left(size) {
        m_isOpen = true;
        m_filename = "<memory>";
        m_cp = m_bufp;
        m_endp = m_bufp;
        header();
    }
    ~MemoryRestore() override = default;
    void finish() { trailer(); }
    void fill() override {
        std::uint8_t* rp = m_bufp;
        for (const std::uint8_t* sp = m_cp; sp < m_endp; *rp++ = *sp++) {}
        m_endp = m_bufp + (m_endp - m_cp);
        m_cp = m_bufp;
        const std::size_t room = static_cast<std::size_t>(m_bufp + bufferSize() - m_endp);
        const std::size_t take = std::min(room, m_left);
        std::memcpy(m_endp, m_src, take);
        m_src += take;
        m_left -= take;
        m_endp += take;
        while (m_endp < m_bufp + bufferSize()) *m_endp++ = 0;
    }
    std::size_t remaining() const { return m_left; }

private:
    const std::uint8_t* m_src;
    std::size_t m_left;
};

void put32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF));
}
void put64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF));
}
std::uint32_t get32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 |
           static_cast<std::uint32_t>(p[2]) << 16 | static_cast<std::uint32_t>(p[3]) << 24;
}
std::uint64_t get64(const std::uint8_t* p) {
    return static_cast<std::uint64_t>(get32(p)) | static_cast<std::uint64_t>(get32(p + 4)) << 32;
}

}  // namespace

// ------------------------------------------------------------------ helpers

const std::array<Rgb, 5>& paletteColors(Palette palette) {
    switch (palette) {
        case Palette::Greenish: return kPalettes[1];
        case Palette::Grayish: return kPalettes[2];
        case Palette::Custom:
        default: return kPalettes[0];
    }
}

std::uint32_t crc32(const std::uint8_t* data, std::size_t size) {
    static const auto table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < size; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

CartInfo analyzeCart(const std::vector<std::uint8_t>& data) {
    CartInfo info;
    info.present = !data.empty();
    info.size = data.size();
    info.crc32 = crc32(data.data(), data.size());
    std::size_t headerStart = 0;
    if (hasHeaderAt(data, 0x40005)) {
        info.base = 0;
        info.headerFound = true;
        headerStart = 0x40000;
    } else if (hasHeaderAt(data, 0x5)) {
        // A chip image of a power-of-two size answers at every multiple of its size, which is where the BIOS looks
        // for the header (0x40005, 0x80005, 0x100005); one cut at the end of the 256 KB the BIOS owns (as the
        // 1.75 MB dumps are) starts at 0x40000.
        const bool chipImage = (data.size() & (data.size() - 1)) == 0;
        info.base = chipImage ? 0 : 0x40000;
        info.headerFound = true;
    }
    if (info.headerFound && data.size() >= headerStart + 0x11 + 9) {
        for (std::size_t i = 0; i < 9; ++i) {
            const std::uint8_t c = data[headerStart + 0x11 + i];
            info.title.push_back(c >= 32 && c < 127 ? static_cast<char>(c) : ' ');
        }
        while (!info.title.empty() && info.title.back() == ' ') info.title.pop_back();
    }
    return info;
}

const char* Core::modelId() { return GAMECOM_MODEL_ID; }

void Core::pixelToCell(int x, int y, int* cellX, int* cellY) {
    int best = 0;
    int bestDist = 1 << 30;
    for (int i = 0; i < kTouchCols; ++i) {
        const int dist = std::abs(x - kCellCenterX[i]);
        if (dist < bestDist) {
            bestDist = dist;
            best = i;
        }
    }
    *cellX = best;
    *cellY = std::clamp(y / 16, 0, kTouchRows - 1);
}

// ------------------------------------------------------------ construction

Core::Core() {
    m_ctx = new VerilatedContext;
    m_top = new VGameCom{m_ctx};
    prepareModelDefaults();
    m_nvram.fill(0);
    setRtc(std::chrono::system_clock::now());

    // The model stays in reset until reset() is called with a BIOS present.
    m_top->reset = 1;
    for (int i = 0; i < 16; ++i) tick();
    syncRomLatch();
}

Core::~Core() {
    if (m_top) {
        m_top->final();
        delete m_top;
        m_top = nullptr;
    }
    delete m_ctx;
    m_ctx = nullptr;
}

void Core::prepareModelDefaults() {
    VGameCom* t = m_top;
    t->clk = 0;
    t->reset = 1;
    t->stop_disable = m_stopDisable ? 1 : 0;
    t->warm_boot = 0;
    t->video_60hz = 0;
    t->buttons = static_cast<SData>(m_buttons);
    t->touch_active = m_touchActive ? 1 : 0;
    t->touch_x = m_touchX;
    t->touch_y = m_touchY;
    t->cursor_enable = m_cursorVisible ? 1 : 0;
    t->cursor_x = m_cursorX;
    t->cursor_y = m_cursorY;
    t->uart_rxd = 1;
    t->uart_cts = m_serialEnabled ? 0 : 1;
    t->uart_dsr = m_serialEnabled ? 0 : 1;
    m_serial.reset();
    t->host_bios_q = 0xFF;
    t->host_cart_q = 0xFF;
    t->cart1_present = m_cart[0].info.present ? 1 : 0;
    t->cart2_present = m_cart[1].info.present ? 1 : 0;
    t->nv_addr = 0;
    t->nv_wdata = 0;
    t->nv_we = 0;
}

// -------------------------------------------------------------------- ROMs

bool Core::loadBios(const std::string& path, std::string* error) {
    std::vector<std::uint8_t> data;
    if (!readFile(path, data, error)) return false;
    return loadBios(data, error);
}

bool Core::loadBios(const std::vector<std::uint8_t>& data, std::string* error) {
    if (data.size() != kBiosSize) {
        if (error) {
            *error = "BIOS must be exactly " + std::to_string(kBiosSize) + " bytes, got " +
                     std::to_string(data.size());
        }
        return false;
    }
    m_bios = data;
    m_biosCrc = crc32(m_bios.data(), m_bios.size());
    m_biosLoaded = true;
    m_resetDone = false;
    return true;
}

CartLoadResult Core::loadCart(int slot, const std::vector<std::uint8_t>& data) {
    CartLoadResult result;
    if (slot < 0 || slot > 1) {
        result.error = "invalid cartridge slot";
        return result;
    }
    if (data.empty()) {
        result.error = "empty cartridge image";
        return result;
    }
    if (data.size() > kMaxCartSize) {
        result.error = "cartridge image is larger than 2 MB";
        return result;
    }
    Slot& s = m_cart[slot];
    s.data = data;
    s.info = analyzeCart(data);
    s.mask = mirrorMask(data.size());
    (slot == 0 ? m_top->cart1_present : m_top->cart2_present) = 1;
    syncRomLatch();
    result.ok = true;
    result.info = s.info;
    return result;
}

bool Core::loadCartFile(int slot, const std::string& path, std::string* error) {
    std::vector<std::uint8_t> data;
    if (!readFile(path, data, error)) return false;
    const CartLoadResult result = loadCart(slot, data);
    if (!result.ok) {
        if (error) *error = result.error;
        return false;
    }
    return true;
}

void Core::ejectCart(int slot) {
    if (slot < 0 || slot > 1) return;
    m_cart[slot] = Slot{};
    (slot == 0 ? m_top->cart1_present : m_top->cart2_present) = 0;
}

std::uint8_t Core::cartByte(int slot, std::uint32_t consoleAddr) const {
    const Slot& s = m_cart[slot];
    if (!s.info.present || consoleAddr < s.info.base) return 0xFF;
    const std::uint32_t offset = (consoleAddr - s.info.base) & s.mask;
    return offset < s.data.size() ? s.data[offset] : 0xFF;
}

// Mirrors the registered RAM the model used to contain: the data for the
// address seen before the last clock edge becomes visible after it.
void Core::syncRomLatch() {
    VGameCom* t = m_top;
    t->eval();
    m_biosSeen = t->host_bios_addr;
    m_cartSeen = t->host_cart_addr;
    m_cartSlot2Seen = t->host_cart_slot2 != 0;
    t->host_bios_q = m_biosLoaded ? m_bios[m_biosSeen & (kBiosSize - 1)] : 0xFF;
    t->host_cart_q = cartByte(m_cartSlot2Seen ? 1 : 0, m_cartSeen);
}

// ------------------------------------------------------------------- reset

void Core::reset(bool warm) {
    VGameCom* t = m_top;
    t->stop_disable = m_stopDisable ? 1 : 0;
    t->warm_boot = warm ? 1 : 0;
    t->reset = 1;
    for (int i = 0; i < 256; ++i) tick();
    t->reset = 0;
    if (warm) {
        // The board seeds the warm-boot NVRAM tuple right after reset.
        for (int i = 0; i < 64; ++i) tick();
        t->warm_boot = 0;
    }

    // The core latches one boot-time Power press and uses it to leave the BIOS
    // STOP state, so a short pulse is enough for cold and warm boots.
    const std::uint16_t saved = m_buttons;
    t->buttons = static_cast<SData>(saved | BtnPower);
    for (int i = 0; i < 16; ++i) tick();
    t->buttons = static_cast<SData>(saved);

    m_fb.fill(0);
    audioDiscard();
    m_totalFrames = 0;
    m_resetDone = true;
}

void Core::ensureReset() {
    if (!m_resetDone && m_biosLoaded) reset(false);
}

// ------------------------------------------------------------------ timing

void Core::tick() {
    VGameCom* t = m_top;
    t->clk = 1;
    t->eval();

    // ROM data for the address latched at this edge appears right after it.
    t->host_bios_q = m_biosLoaded ? m_bios[m_biosSeen & (kBiosSize - 1)] : 0xFF;
    t->host_cart_q = cartByte(m_cartSlot2Seen ? 1 : 0, m_cartSeen);

    if (t->cap_we) {
        const std::size_t index = static_cast<std::size_t>(t->cap_addr);
        if (index < kFramebufferSize) m_fb[index] = static_cast<std::uint8_t>(t->cap_data);
    }
    if (t->nv_core_we) {
        m_nvram[static_cast<std::size_t>(t->nv_core_addr) & (kNvramSize - 1)] =
            static_cast<std::uint8_t>(t->nv_core_wdata);
        ++m_nvramWrites;
    }

    m_audioAcc += static_cast<std::int32_t>(t->audio_pcm) - 32768;
    ++m_audioCount;
    m_audioPhase += kAudioRate;
    if (m_audioPhase >= kClockHz) {
        m_audioPhase -= kClockHz;
        const std::int32_t value = static_cast<std::int32_t>(m_audioAcc / m_audioCount);
        m_audio.push_back(static_cast<std::int16_t>(std::clamp(value, -32768, 32767)));
        m_audioAcc = 0;
        m_audioCount = 0;
    }

    ++m_totalCycles;
    if (m_trace) {
        const int state = t->dbg_cpu_state;
        if (state == 3 && m_traceState != 3) {
            InstructionTrace trace;
            trace.beat = m_totalCycles / 2;
            trace.pc = static_cast<std::uint16_t>(t->dbg_cpu_pc);
            trace.opcode = static_cast<std::uint8_t>(t->dbg_opcode);
            trace.ps0 = static_cast<std::uint8_t>(t->dbg_ps0);
            trace.ps1 = static_cast<std::uint8_t>(t->dbg_ps1);
            trace.sp = static_cast<std::uint16_t>(t->dbg_sp);
            for (int i = 0; i < 16; ++i) trace.regs[i] = static_cast<std::uint8_t>(t->dbg_regs[i / 4] >> ((i % 4) * 8));
            m_trace(trace);
        }
        m_traceState = state;
    }

    t->clk = 0;
    t->eval();
    m_biosSeen = t->host_bios_addr;
    m_cartSeen = t->host_cart_addr;
    m_cartSlot2Seen = t->host_cart_slot2 != 0;
    if (m_serialEnabled) {
        m_serial.tick(t->uart_txd != 0);
        t->uart_rxd = m_serial.rxd() ? 1 : 0;
    }
}

void Core::runCycles(std::uint64_t cycles) {
    ensureReset();
    for (std::uint64_t i = 0; i < cycles; ++i) tick();
}

void Core::runFrame() {
    ensureReset();
    const CData start = m_top->frame_toggle;
    std::uint64_t cycles = 0;
    while (m_top->frame_toggle == start) {
        tick();
        if (++cycles > kMaxFrameCycles) {
            m_lastError = "video frame timeout";
            break;
        }
    }
    ++m_totalFrames;
}

// What the BIOS does between power-on and the game, with a cartridge in the slot: a fixed animation that ends on a
// still copyright screen, then its menu, where the cartridge is started by touching its icon. Nothing in it depends
// on the game, so the console state when the game starts is one every start of that game can reuse.
bool Core::runUntilGameStart(std::uint32_t maxFrames) {
    constexpr int kStillFrames = 60;      // the animation itself changes at least every ~25 frames
    constexpr int kMenuFrames = 45;       // the menu takes a moment to accept the stylus
    constexpr int kTapFrames = 30;        // the BIOS scans the stylus now and then; a short tap can fall between two scans
    constexpr int kInsertFrames = 100;     // past the header check that comes with the tap
    constexpr int kLaunchFrames = 600;
    constexpr std::uint32_t kGameReads = 2000;  // the header checks that remain are far fewer
    constexpr int kIconX = 40, kIconY = 40;  // the cartridge icon, top left of the menu
    ensureReset();
    if (!m_cart[0].info.present) return false;

    std::uint32_t frame = 0;
    std::uint32_t previous = 0;
    int still = 0;
    bool menu = false;
    while (!menu) {
        if (frame++ >= maxFrames) return false;
        runFrame();
        if (!m_lastError.empty()) return false;
        const std::uint32_t crc = crc32(m_fb.data(), m_fb.size());
        if (frame > 1 && crc == previous) {
            ++still;
        } else {
            menu = still >= kStillFrames;
            still = 0;
        }
        previous = crc;
    }

    for (int i = 0; i < kMenuFrames; ++i) runFrame();
    const bool wasTouching = m_touchActive;
    setTouchPixel(kIconX, kIconY, true);
    for (int i = 0; i < kTapFrames; ++i) runFrame();
    setTouch(m_touchX, m_touchY, wasTouching);

    // The BIOS plays its cartridge-insertion animation, checking the cartridge header as it starts, then hands over:
    // the game starts reading its program and data from the cartridge in volume.
    for (int i = 0; i < kInsertFrames; ++i) runFrame();
    std::uint32_t reads = 0;
    for (std::uint64_t i = 0, limit = std::uint64_t(kLaunchFrames) * 132480u; i < limit && reads < kGameReads; ++i) {
        tick();
        if (m_top->dbg_cart_read) ++reads;
    }
    if (reads < kGameReads) return false;
    runFrame();
    audioDiscard();
    return true;
}
// ------------------------------------------------------------------- audio

std::size_t Core::audioAvailable() const { return m_audio.size() - m_audioRead; }

std::size_t Core::audioPull(std::int16_t* dst, std::size_t maxFrames) {
    const std::size_t count = std::min(audioAvailable(), maxFrames);
    if (count) {
        std::memcpy(dst, m_audio.data() + m_audioRead, count * sizeof(std::int16_t));
        m_audioRead += count;
    }
    if (m_audioRead == m_audio.size()) {
        m_audio.clear();
        m_audioRead = 0;
    } else if (m_audioRead > kAudioRate) {
        m_audio.erase(m_audio.begin(), m_audio.begin() + static_cast<std::ptrdiff_t>(m_audioRead));
        m_audioRead = 0;
    }
    return count;
}

void Core::audioDiscard() {
    m_audio.clear();
    m_audioRead = 0;
    m_audioAcc = 0;
    m_audioCount = 0;
}

// ------------------------------------------------------------------ inputs

void Core::setButtons(std::uint16_t mask) {
    m_buttons = mask & 0x0FFF;
    m_top->buttons = static_cast<SData>(m_buttons);
}

void Core::setTouch(int cellX, int cellY, bool pressed) {
    m_touchActive = pressed;
    m_touchX = static_cast<std::uint8_t>(std::clamp(cellX, 0, kTouchCols - 1));
    m_touchY = static_cast<std::uint8_t>(std::clamp(cellY, 0, kTouchRows - 1));
    m_top->touch_active = pressed ? 1 : 0;
    m_top->touch_x = m_touchX;
    m_top->touch_y = m_touchY;
}

void Core::setTouchPixel(int x, int y, bool pressed) {
    int cx = 0, cy = 0;
    pixelToCell(x, y, &cx, &cy);
    setTouch(cx, cy, pressed);
}

void Core::setCursor(bool visible, int cellX, int cellY) {
    m_cursorVisible = visible;
    m_cursorX = static_cast<std::uint8_t>(std::clamp(cellX, 0, kTouchCols - 1));
    m_cursorY = static_cast<std::uint8_t>(std::clamp(cellY, 0, kTouchRows - 1));
    m_top->cursor_enable = visible ? 1 : 0;
    m_top->cursor_x = m_cursorX;
    m_top->cursor_y = m_cursorY;
}

void Core::setStopDisable(bool disable) {
    m_stopDisable = disable;
    m_top->stop_disable = disable ? 1 : 0;
}

void Core::setRtc(std::chrono::system_clock::time_point now) {
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &t);
#else
    localtime_r(&t, &local);
#endif
    setRtc(local);
}

void Core::setRtc(const std::tm& localTime) {
    std::uint64_t bits = 0;
    bits |= toBcd(static_cast<std::uint32_t>(std::clamp(localTime.tm_sec, 0, 59)));
    bits |= static_cast<std::uint64_t>(toBcd(static_cast<std::uint32_t>(
                std::clamp(localTime.tm_min, 0, 59)))) << 8;
    bits |= static_cast<std::uint64_t>(toBcd(static_cast<std::uint32_t>(
                std::clamp(localTime.tm_hour, 0, 23)))) << 16;
    bits |= static_cast<std::uint64_t>(toBcd(static_cast<std::uint32_t>(
                std::clamp(localTime.tm_mday, 1, 31)))) << 24;
    bits |= static_cast<std::uint64_t>(toBcd(static_cast<std::uint32_t>(
                std::clamp(localTime.tm_mon + 1, 1, 12)))) << 32;
    bits |= static_cast<std::uint64_t>(toBcd(static_cast<std::uint32_t>(
                std::clamp(localTime.tm_year + 1900, 0, 9999) % 100))) << 40;

    m_rtcToggle = !m_rtcToggle;
    m_top->rtc[0] = static_cast<IData>(bits & 0xFFFFFFFFu);
    m_top->rtc[1] = static_cast<IData>(bits >> 32);
    m_top->rtc[2] = m_rtcToggle ? 1 : 0;
}

// ----------------------------------------------------------------- storage

void Core::writeNvramToModel() {
    VGameCom* t = m_top;
    for (std::size_t i = 0; i < kNvramSize; ++i) {
        t->nv_addr = static_cast<SData>(i);
        t->nv_wdata = m_nvram[i];
        t->nv_we = 1;
        tick();
    }
    t->nv_we = 0;
}

void Core::setNvram(const std::uint8_t* data, std::size_t size) {
    m_nvram.fill(0);
    std::memcpy(m_nvram.data(), data, std::min(size, kNvramSize));
    writeNvramToModel();
}

// ------------------------------------------------------------------ states

std::vector<std::uint8_t> Core::saveState() {
    std::vector<std::uint8_t> blob;
    put32(blob, kStateMagic);
    put32(blob, kStateVersion);
    std::string id = modelId();
    id.resize(kModelIdLen, '\0');
    blob.insert(blob.end(), id.begin(), id.end());

    std::vector<std::uint8_t> model;
    {
        MemorySave os(&model);
        os << *m_top;
        os.finish();
    }
    put64(blob, model.size());
    blob.insert(blob.end(), model.begin(), model.end());
    blob.insert(blob.end(), m_nvram.begin(), m_nvram.end());
    blob.push_back(m_rtcToggle ? 1 : 0);
    return blob;
}

bool Core::loadState(const std::vector<std::uint8_t>& blob, std::string* error) {
    auto fail = [&](const char* message) {
        if (error) *error = message;
        return false;
    };
    constexpr std::size_t kHeader = 4 + 4 + kModelIdLen + 8;
    if (blob.size() < kHeader) return fail("savestate is truncated");
    if (get32(blob.data()) != kStateMagic) return fail("not a GameComXrd savestate");
    if (get32(blob.data() + 4) != kStateVersion) return fail("unsupported savestate version");
    if (std::memcmp(blob.data() + 8, modelId(), std::min(std::strlen(modelId()), kModelIdLen)) != 0) {
        return fail("savestate was made by a different build of the emulator core");
    }
    const std::uint64_t modelSize = get64(blob.data() + 8 + kModelIdLen);
    if (blob.size() != kHeader + modelSize + kNvramSize + 1) return fail("savestate is truncated");

    const std::uint8_t* modelData = blob.data() + kHeader;
    {
        MemoryRestore is(modelData, static_cast<std::size_t>(modelSize));
        is >> *m_top;
        is.finish();
    }
    std::memcpy(m_nvram.data(), modelData + modelSize, kNvramSize);
    m_rtcToggle = blob[kHeader + modelSize + kNvramSize] != 0;

    // Inputs travel with the model; put the live values back.
    prepareModelDefaults();
    m_top->reset = 0;
    m_rtcToggle = (m_top->rtc[2] & 1) != 0;
    m_resetDone = true;
    syncRomLatch();
    audioDiscard();
    return true;
}

bool Core::saveStateFile(const std::string& path, std::string* error) {
    return writeFile(path, saveState(), error);
}

bool Core::loadStateFile(const std::string& path, std::string* error) {
    std::vector<std::uint8_t> blob;
    if (!readFile(path, blob, error)) return false;
    return loadState(blob, error);
}

// ------------------------------------------------------------- diagnostics

void Core::setSerialEnabled(bool enabled) {
    m_serialEnabled = enabled;
    m_serial.reset();
    m_top->uart_rxd = 1;
    // The modem's handshake lines are active low: with a modem on the line the cartridges find it, without one they
    // report that the modem does not respond.
    m_top->uart_dsr = enabled ? 0 : 1;
    m_top->uart_cts = enabled ? 0 : 1;
}

void Core::setSerialBaud(int baud) {
    // The UART in the RTL counts 1920 model ticks to a bit at 9600 baud (an 18.432 MHz clock), whatever the video and
    // CPU timing the model is paced by.
    m_serial.setTicksPerBit(18432000.0 / std::max(baud, 50));
}

bool Core::serialDtr() const { return m_top->uart_dtr != 0; }

Core::DebugState Core::debugState() const {
    DebugState state;
    state.pc = static_cast<std::uint16_t>(m_top->dbg_cpu_pc);
    state.cpuState = static_cast<std::uint8_t>(m_top->dbg_cpu_state);
    state.stopped = m_top->dbg_cpu_stopped != 0;
    state.halted = m_top->dbg_cpu_halted != 0;
    state.displayOn = m_top->dbg_display_on != 0;
    return state;
}

}  // namespace gamecom
