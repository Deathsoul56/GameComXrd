// Copyright (c) 2026 GameComXrd contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Headless harness used during development and by the integration tests.

#include "GameComCore.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace {

constexpr int kScale = 3;

struct ButtonName {
    const char* name;
    std::uint16_t mask;
};

constexpr ButtonName kButtonNames[] = {
    {"up", gamecom::BtnUp},       {"down", gamecom::BtnDown},
    {"left", gamecom::BtnLeft},   {"right", gamecom::BtnRight},
    {"menu", gamecom::BtnMenu},   {"sound", gamecom::BtnSound},
    {"a", gamecom::BtnA},         {"b", gamecom::BtnB},
    {"c", gamecom::BtnC},         {"d", gamecom::BtnD},
    {"pause", gamecom::BtnPause}, {"power", gamecom::BtnPower},
};

std::uint16_t parseButtons(const std::string& spec, bool* ok) {
    std::uint16_t mask = 0;
    std::size_t start = 0;
    *ok = true;
    while (start <= spec.size()) {
        const std::size_t end = spec.find('+', start);
        std::string token =
            spec.substr(start, end == std::string::npos ? std::string::npos : end - start);
        std::transform(token.begin(), token.end(), token.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (!token.empty() && token != "none") {
            bool found = false;
            for (const auto& button : kButtonNames) {
                if (token == button.name) {
                    mask |= button.mask;
                    found = true;
                    break;
                }
            }
            if (!found) {
                std::fprintf(stderr, "unknown button '%s'\n", token.c_str());
                *ok = false;
            }
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return mask;
}

bool readFile(const std::string& path, std::vector<std::uint8_t>& out) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    file.seekg(0, std::ios::beg);
    out.resize(static_cast<std::size_t>(size));
    if (size > 0) file.read(reinterpret_cast<char*>(out.data()), size);
    return static_cast<bool>(file);
}

bool writeFile(const std::string& path, const std::vector<std::uint8_t>& data) {
    std::ofstream file(path, std::ios::binary);
    if (!file) return false;
    if (!data.empty())
        file.write(reinterpret_cast<const char*>(data.data()),
                   static_cast<std::streamsize>(data.size()));
    return static_cast<bool>(file);
}

void put16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value & 0xFF));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
}

void put32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int i = 0; i < 4; ++i)
        out.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF));
}

bool writeBmp(const std::string& path, const std::uint8_t* framebuffer,
              gamecom::Palette palette) {
    const auto& colors = gamecom::paletteColors(palette);
    const int width = gamecom::kScreenW * kScale;
    const int height = gamecom::kScreenH * kScale;
    const int rowBytes = width * 3;
    const int paddedRow = (rowBytes + 3) & ~3;
    const int imageSize = paddedRow * height;

    std::vector<std::uint8_t> data;
    data.reserve(static_cast<std::size_t>(54 + imageSize));
    data.push_back('B');
    data.push_back('M');
    put32(data, static_cast<std::uint32_t>(54 + imageSize));
    put16(data, 0);
    put16(data, 0);
    put32(data, 54);
    put32(data, 40);
    put32(data, static_cast<std::uint32_t>(width));
    put32(data, static_cast<std::uint32_t>(height));
    put16(data, 1);
    put16(data, 24);
    put32(data, 0);
    put32(data, static_cast<std::uint32_t>(imageSize));
    put32(data, 2835);
    put32(data, 2835);
    put32(data, 0);
    put32(data, 0);

    for (int y = height - 1; y >= 0; --y) {
        const int sy = y / kScale;
        for (int x = 0; x < width; ++x) {
            const int shade = framebuffer[sy * gamecom::kScreenW + x / kScale] & 7;
            const gamecom::Rgb& rgb = colors[std::min(shade, 4)];
            data.push_back(rgb.b);
            data.push_back(rgb.g);
            data.push_back(rgb.r);
        }
        for (int p = rowBytes; p < paddedRow; ++p) data.push_back(0);
    }
    return writeFile(path, data);
}

bool writeWav(const std::string& path, const std::vector<std::int16_t>& samples) {
    const std::uint32_t dataBytes =
        static_cast<std::uint32_t>(samples.size() * sizeof(std::int16_t));
    std::vector<std::uint8_t> out;
    out.reserve(44 + dataBytes);
    out.insert(out.end(), {'R', 'I', 'F', 'F'});
    put32(out, 36 + dataBytes);
    out.insert(out.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    put32(out, 16);
    put16(out, 1);  // PCM
    put16(out, 1);  // mono
    put32(out, gamecom::kAudioRate);
    put32(out, gamecom::kAudioRate * 2);
    put16(out, 2);
    put16(out, 16);
    out.insert(out.end(), {'d', 'a', 't', 'a'});
    put32(out, dataBytes);
    for (std::int16_t sample : samples) put16(out, static_cast<std::uint16_t>(sample));
    return writeFile(path, out);
}

double nowSeconds() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
}

struct Span {
    int first = 0;
    int last = 0;
    std::uint16_t buttons = 0;
    int x = -1;
    int y = -1;
};

struct Options {
    std::string bios = "bios/boot.rom";
    std::string cart;
    std::string cart2;
    std::string nvram;
    std::string wav;
    std::string stateSave;
    std::string stateLoad;
    std::string dumpPrefix;
    int frames = 120;
    int dumpEvery = 0;
    bool stopFree = false;
    bool warm = false;
    bool serial = false;
    std::string traceCpu;
    long traceCount = 0;
    int serialBaud = 9600;
    bool skipBios = false;
    bool quiet = false;
    bool crc = false;
    bool fixedRtc = false;
    std::vector<Span> spans;
    std::map<int, std::string> dumps;
};

void printUsage() {
    std::printf(
        "usage: gamecom-cli [options]\n"
        "  --bios PATH          external BIOS (default bios/boot.rom)\n"
        "  --cart PATH          cartridge in slot 1\n"
        "  --cart2 PATH         cartridge in slot 2\n"
        "  --frames N           frames to run (default 120)\n"
        "  --press F:buttons    press buttons for frame F (e.g. 700:a)\n"
        "  --hold F-N:buttons   hold buttons from frame F to frame N\n"
        "                       buttons: up,down,left,right,menu,sound,a,b,c,d,pause,power\n"
        "  --touch F-N:X,Y      hold the stylus at screen pixel X,Y from frame F to N\n"
        "  --dump-frame N:PATH  write frame N as a BMP\n"
        "  --dump-every N       write a BMP every N frames (needs --dump-prefix)\n"
        "  --dump-prefix PATH   prefix for --dump-every files\n"
        "  --wav PATH           write all audio to a WAV file\n"
        "  --nvram PATH         load/save the 8 KB NVRAM\n"
        "  --state-save PATH    save a state at the end\n"
        "  --state-load PATH    load a state before running\n"
        "  --stop-free          skip the BIOS STOP screen\n"
        "  --warm               warm boot\n"
        "  --serial             connect the console's serial port to a virtual modem and log what it says\n"
        "  --serial-baud N      the modem's baud rate (default 9600)\n"
        "  --trace-cpu FILE N   write the first N instructions the RTL executes (pc, opcode, PS, SP, R0-R15)\n"
        "  --skip-bios          start the cartridge through the BIOS at full speed first\n"
        "  --fixed-rtc          use a fixed clock (deterministic runs)\n"
        "  --crc                print a CRC of every frame\n"
        "  --quiet              only print the final summary\n");
}

int parseSpan(const std::string& spec, bool touch, Span* span) {
    const std::size_t colon = spec.find(':');
    if (colon == std::string::npos) return 0;
    const std::string range = spec.substr(0, colon);
    const std::string rest = spec.substr(colon + 1);
    const std::size_t dash = range.find('-');
    span->first = std::stoi(range.substr(0, dash));
    span->last = dash == std::string::npos ? span->first : std::stoi(range.substr(dash + 1));
    if (touch) {
        const std::size_t comma = rest.find(',');
        if (comma == std::string::npos) return 0;
        span->x = std::stoi(rest.substr(0, comma));
        span->y = std::stoi(rest.substr(comma + 1));
        return 1;
    }
    bool ok = false;
    span->buttons = parseButtons(rest, &ok);
    return ok ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    Options options;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "missing value for %s\n", arg.c_str());
                std::exit(2);
            }
            return argv[++i];
        };

        if (arg == "--bios") options.bios = next();
        else if (arg == "--cart") options.cart = next();
        else if (arg == "--cart2") options.cart2 = next();
        else if (arg == "--frames") options.frames = std::stoi(next());
        else if (arg == "--wav") options.wav = next();
        else if (arg == "--nvram") options.nvram = next();
        else if (arg == "--dump-prefix") options.dumpPrefix = next();
        else if (arg == "--dump-every") options.dumpEvery = std::stoi(next());
        else if (arg == "--state-save") options.stateSave = next();
        else if (arg == "--state-load") options.stateLoad = next();
        else if (arg == "--stop-free") options.stopFree = true;
        else if (arg == "--warm") options.warm = true;
        else if (arg == "--serial") options.serial = true;
        else if (arg == "--serial-baud") options.serialBaud = std::stoi(next());
        else if (arg == "--trace-cpu") {
            options.traceCpu = next();
            options.traceCount = std::stol(next());
        }
        else if (arg == "--skip-bios") options.skipBios = true;
        else if (arg == "--fixed-rtc") options.fixedRtc = true;
        else if (arg == "--quiet") options.quiet = true;
        else if (arg == "--crc") options.crc = true;
        else if (arg == "--dump-frame") {
            const std::string spec = next();
            const std::size_t colon = spec.find(':');
            if (colon == std::string::npos) {
                std::fprintf(stderr, "expected FRAME:PATH\n");
                return 2;
            }
            options.dumps[std::stoi(spec.substr(0, colon))] = spec.substr(colon + 1);
        } else if (arg == "--press" || arg == "--hold" || arg == "--touch") {
            Span span;
            if (!parseSpan(next(), arg == "--touch", &span)) {
                std::fprintf(stderr, "bad %s specification\n", arg.c_str());
                return 2;
            }
            options.spans.push_back(span);
        } else if (arg == "--help" || arg == "-h") {
            printUsage();
            return 0;
        } else {
            std::fprintf(stderr, "unknown option %s\n", arg.c_str());
            printUsage();
            return 2;
        }
    }

    gamecom::Core core;
    if (options.fixedRtc) {
        std::tm tm{};
        tm.tm_year = 126;  // 2026
        tm.tm_mon = 0;
        tm.tm_mday = 1;
        tm.tm_hour = 12;
        core.setRtc(tm);
    }

    std::string error;
    if (!core.loadBios(options.bios, &error)) {
        std::fprintf(stderr, "BIOS: %s\n", error.c_str());
        return 1;
    }
    if (!options.cart.empty() && !core.loadCartFile(0, options.cart, &error)) {
        std::fprintf(stderr, "cart: %s\n", error.c_str());
        return 1;
    }
    if (!options.cart2.empty() && !core.loadCartFile(1, options.cart2, &error)) {
        std::fprintf(stderr, "cart2: %s\n", error.c_str());
        return 1;
    }

    if (!options.nvram.empty()) {
        std::vector<std::uint8_t> data;
        if (readFile(options.nvram, data) && data.size() == gamecom::kNvramSize)
            core.setNvram(data.data(), data.size());
    }

    core.setStopDisable(options.stopFree);
    if (!options.stateLoad.empty()) {
        if (!core.loadStateFile(options.stateLoad, &error)) {
            std::fprintf(stderr, "state: %s\n", error.c_str());
            return 1;
        }
    } else {
        core.reset(options.warm);
    }
    if (options.skipBios) {
        const std::uint64_t before = core.totalCycles();
        const bool reached = core.runUntilGameStart(1500);
        if (!options.quiet || !reached)
            std::printf("skip-bios: %s after %.1f frames\n", reached ? "game started" : "game did not start",
                        double(core.totalCycles() - before) / 132480.0);
        if (!options.quiet) {
            const auto dbg = core.debugState();
            std::printf("skip-bios: pc=%04X state=%02X\n", dbg.pc, dbg.cpuState);
        }
    }

    // A modem that logs the calls it is asked to make, to see what a cartridge says to its serial port.
    struct LoggingLink : gamecom::ModemLink {
        bool dial(const std::string& number) override {
            std::printf("[modem] dialling %s\n", number.c_str());
            return false;
        }
        void write(const std::uint8_t*, std::size_t) override {}
        void hangup() override { std::printf("[modem] hang up\n"); }
    } link;
    gamecom::HayesModem modem(&link);
    std::string consoleSaid;
    if (options.serial) {
        modem.setBaud(options.serialBaud);
        core.setSerialBaud(options.serialBaud);
        core.setSerialEnabled(true);
        core.serial().setReceiver([&](std::uint8_t byte) {
            consoleSaid.push_back(static_cast<char>(byte));
            std::printf("[serial] console -> modem 0x%02X '%c'\n", byte, byte >= 32 && byte < 127 ? byte : '.');
            modem.fromConsole(byte);
        });
    }

    std::FILE* traceFile = nullptr;
    long traced = 0;
    if (!options.traceCpu.empty()) {
        traceFile = std::fopen(options.traceCpu.c_str(), "w");
        core.setInstructionTrace([&](const gamecom::Core::InstructionTrace& t) {
            if (!traceFile || traced >= options.traceCount) return;
            ++traced;
            std::fprintf(traceFile, "%llu %04X %02X %02X %02X %04X", static_cast<unsigned long long>(t.beat), t.pc, t.opcode, t.ps0, t.ps1, t.sp);
            for (int i = 0; i < 16; ++i) std::fprintf(traceFile, " %02X", t.regs[i]);
            std::fprintf(traceFile, "\n");
        });
    }

    std::vector<std::int16_t> audio;
    const double startTime = nowSeconds();
    const std::uint64_t startCycles = core.totalCycles();

    for (int frame = 0; frame < options.frames; ++frame) {
        std::uint16_t buttons = 0;
        bool touching = false;
        int touchX = 0, touchY = 0;
        for (const Span& span : options.spans) {
            if (frame < span.first || frame > span.last) continue;
            buttons |= span.buttons;
            if (span.x >= 0) {
                touching = true;
                touchX = span.x;
                touchY = span.y;
            }
        }
        core.setButtons(buttons);
        core.setTouchPixel(touchX, touchY, touching);

        core.runFrame();
        if (options.serial) {
            modem.advance(1.0 / 75.48);
            while (!modem.output().empty()) {
                core.serial().send(modem.output().front());
                modem.output().pop_front();
            }
        }

        std::int16_t buffer[4096];
        std::size_t got;
        while ((got = core.audioPull(buffer, 4096)) > 0)
            audio.insert(audio.end(), buffer, buffer + got);

        if (options.crc) {
            const auto dbg = core.debugState();
            std::printf("frame %d crc %08X pc=%04X st=%02X stopped=%d halted=%d disp=%d\n", frame,
                        gamecom::crc32(core.framebuffer(), gamecom::kFramebufferSize), dbg.pc,
                        dbg.cpuState, dbg.stopped ? 1 : 0, dbg.halted ? 1 : 0,
                        dbg.displayOn ? 1 : 0);
        }

        const auto dump = options.dumps.find(frame);
        if (dump != options.dumps.end()) {
            writeBmp(dump->second, core.framebuffer(), gamecom::Palette::Custom);
            if (!options.quiet) std::printf("wrote %s (frame %d)\n", dump->second.c_str(), frame);
        }
        if (options.dumpEvery > 0 && !options.dumpPrefix.empty() &&
            frame % options.dumpEvery == 0) {
            char name[512];
            std::snprintf(name, sizeof(name), "%s_%05d.bmp", options.dumpPrefix.c_str(), frame);
            writeBmp(name, core.framebuffer(), gamecom::Palette::Custom);
        }
    }

    const double elapsed = nowSeconds() - startTime;
    const std::uint64_t cycles = core.totalCycles() - startCycles;

    if (!options.nvram.empty()) {
        const auto& nv = core.nvram();
        if (!writeFile(options.nvram, std::vector<std::uint8_t>(nv.begin(), nv.end())))
            std::fprintf(stderr, "could not write %s\n", options.nvram.c_str());
    }
    if (!options.wav.empty()) {
        if (!writeWav(options.wav, audio)) {
            std::fprintf(stderr, "could not write %s\n", options.wav.c_str());
        } else if (!options.quiet) {
            std::printf("wrote %s (%zu samples, %.2f s)\n", options.wav.c_str(), audio.size(),
                        audio.size() / static_cast<double>(gamecom::kAudioRate));
        }
    }
    if (!options.stateSave.empty() && !core.saveStateFile(options.stateSave, &error))
        std::fprintf(stderr, "state: %s\n", error.c_str());

    if (elapsed > 0.0) {
        const double emulated = static_cast<double>(cycles) / gamecom::Core::clockHz();
        std::printf("frames=%d crc=%08X nvram_writes=%llu\n  %.2f fps  %.2fx realtime\n",
                    options.frames, gamecom::crc32(core.framebuffer(), gamecom::kFramebufferSize),
                    static_cast<unsigned long long>(core.nvramWriteCount()),
                    options.frames / elapsed, emulated / elapsed);
    }
    return 0;
}
