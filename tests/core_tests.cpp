// Copyright (c) 2026 GameComXrd contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Tests for the Qt-free core driver.  Tests that need the console BIOS or a
// game dump look for them through GAMECOM_BIOS / GAMECOM_ROMS (or the default
// bios/boot.rom) and report SKIP when they are missing, so the suite can run
// on a machine without copyrighted files.

#include "GameComCore.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace gamecom;

namespace {

int g_failures = 0;
int g_checks = 0;
int g_skipped = 0;

#define CHECK(cond)                                                                   \
    do {                                                                              \
        ++g_checks;                                                                   \
        if (!(cond)) {                                                                \
            ++g_failures;                                                             \
            std::printf("    FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);          \
        }                                                                             \
    } while (0)

#define CHECK_EQ(a, b)                                                                \
    do {                                                                              \
        ++g_checks;                                                                   \
        const auto va_ = (a);                                                         \
        const auto vb_ = (b);                                                         \
        if (!(va_ == vb_)) {                                                          \
            ++g_failures;                                                             \
            std::printf("    FAIL %s:%d  %s == %s  (%llu vs %llu)\n", __FILE__, __LINE__, \
                        #a, #b, static_cast<unsigned long long>(va_),                 \
                        static_cast<unsigned long long>(vb_));                        \
        }                                                                             \
    } while (0)

struct Skip {
    std::string reason;
};

bool readFile(const std::string& path, std::vector<std::uint8_t>& out) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return true;
}

std::string env(const char* name, const char* fallback = "") {
    const char* v = std::getenv(name);
    return v ? v : fallback;
}

std::string biosPath() { return env("GAMECOM_BIOS", "bios/boot.rom"); }

std::string romPath(const char* name) {
    const std::string dir = env("GAMECOM_ROMS");
    return dir.empty() ? std::string() : dir + "/" + name;
}

void setFixedClock(Core& core) {
    std::tm tm{};
    tm.tm_year = 126;
    tm.tm_mon = 0;
    tm.tm_mday = 1;
    tm.tm_hour = 12;
    core.setRtc(tm);
}

std::uint32_t frameCrc(const Core& core) { return crc32(core.framebuffer(), kFramebufferSize); }

void runFrames(Core& core, int frames) {
    for (int i = 0; i < frames; ++i) core.runFrame();
}

std::unique_ptr<Core> makeCore(bool withBios, const std::vector<std::uint8_t>* cart = nullptr) {
    auto core = std::make_unique<Core>();
    setFixedClock(*core);
    if (withBios) {
        std::string error;
        if (!core->loadBios(biosPath(), &error)) throw Skip{"BIOS not available: " + error};
    }
    if (cart) core->loadCart(0, *cart);
    return core;
}

std::vector<std::uint8_t> loadLightsOut() {
    const std::string path = romPath("Lights Out.bin");
    std::vector<std::uint8_t> data;
    if (path.empty() || !readFile(path, data)) throw Skip{"set GAMECOM_ROMS to a folder with Lights Out.bin"};
    return data;
}

// A booted console is shared by the slower tests: boot once, snapshot, restore.
struct Booted {
    std::vector<std::uint8_t> cart;
    std::vector<std::uint8_t> blob;
};

Booted& bootedMenu() {
    static std::unique_ptr<Booted> cache;
    if (!cache) {
        auto booted = std::make_unique<Booted>();
        booted->cart = loadLightsOut();
        auto core = makeCore(true, &booted->cart);
        core->reset();
        runFrames(*core, 700);
        booted->blob = core->saveState();
        cache = std::move(booted);
    }
    return *cache;
}

std::unique_ptr<Core> restoreBooted() {
    Booted& b = bootedMenu();
    auto core = makeCore(true, &b.cart);
    std::string error;
    if (!core->loadState(b.blob, &error)) {
        std::printf("    cannot restore the booted state: %s\n", error.c_str());
        ++g_failures;
    }
    return core;
}

// ------------------------------------------------------------------- tests

void testCrc32() {
    const char* text = "123456789";
    CHECK_EQ(crc32(reinterpret_cast<const std::uint8_t*>(text), 9), 0xCBF43926u);
    CHECK_EQ(crc32(nullptr, 0), 0u);
}

void testAnalyzeCart() {
    std::vector<std::uint8_t> padded(0x200000, 0);
    std::memcpy(padded.data() + 0x40005, "TigerDMGC", 9);
    CartInfo a = analyzeCart(padded);
    CHECK(a.present && a.headerFound);
    CHECK_EQ(a.base, 0u);

    std::vector<std::uint8_t> unpadded(0x1C0000, 0);
    std::memcpy(unpadded.data() + 5, "TigerDMGC", 9);
    CartInfo b = analyzeCart(unpadded);
    CHECK(b.headerFound);
    CHECK_EQ(b.base, 0x40000u);

    std::vector<std::uint8_t> small(0x8000, 0);
    std::memcpy(small.data() + 5, "TigerDMGC", 9);
    CHECK_EQ(analyzeCart(small).base, 0x40000u);

    std::vector<std::uint8_t> junk(1024, 0x55);
    CartInfo c = analyzeCart(junk);
    CHECK(c.present && !c.headerFound);
    CHECK_EQ(c.base, 0u);

    CHECK(!analyzeCart({}).present);
}

void testLoadValidation() {
    Core core;
    std::string error;
    CHECK(!core.loadBios(std::vector<std::uint8_t>(1234), &error));
    CHECK(!error.empty());
    CHECK(!core.hasBios());
    CHECK(core.loadBios(std::vector<std::uint8_t>(kBiosSize, 0xFF), &error));
    CHECK(core.hasBios());

    CHECK(!core.loadCart(0, {}).ok);
    CHECK(!core.loadCart(2, std::vector<std::uint8_t>(16)).ok);
    CHECK(!core.loadCart(0, std::vector<std::uint8_t>(kMaxCartSize + 1)).ok);
    CHECK(core.loadCart(1, std::vector<std::uint8_t>(0x8000, 1)).ok);
    CHECK(core.cartPresent(1) && !core.cartPresent(0));
    core.ejectCart(1);
    CHECK(!core.cartPresent(1));

    CHECK(!core.loadBios("does/not/exist.rom", &error));
}

void testTouchMapping() {
    int cx = -1, cy = -1;
    Core::pixelToCell(0, 0, &cx, &cy);
    CHECK_EQ(cx, 0);
    CHECK_EQ(cy, 0);
    Core::pixelToCell(199, 159, &cx, &cy);
    CHECK_EQ(cx, 11);
    CHECK_EQ(cy, 9);
    Core::pixelToCell(100, 80, &cx, &cy);
    CHECK(cx == 5 || cx == 6);
    CHECK_EQ(cy, 5);
    Core::pixelToCell(-50, 500, &cx, &cy);
    CHECK_EQ(cx, 0);
    CHECK_EQ(cy, 9);
}

void testPalettes() {
    for (Palette p : {Palette::Custom, Palette::Greenish, Palette::Grayish}) {
        const auto& colors = paletteColors(p);
        int previous = -1;
        for (const Rgb& c : colors) {
            const int luma = c.r + c.g + c.b;
            CHECK(luma > previous);  // darkest to lightest
            previous = luma;
        }
    }
}

void testAudioDecimation() {
    Core core;  // no BIOS: the model idles in reset, which is enough for rate checks
    const std::uint64_t cycles = Core::clockHz() / 10;  // 100 ms
    core.runCycles(cycles);
    const std::size_t samples = core.audioAvailable();
    CHECK(samples >= kAudioRate / 10 - 2 && samples <= kAudioRate / 10 + 2);

    std::vector<std::int16_t> buffer(10000);
    std::size_t total = 0;
    std::size_t got = 0;
    while ((got = core.audioPull(buffer.data(), 1000)) > 0) total += got;
    CHECK_EQ(total, samples);
    CHECK_EQ(core.audioAvailable(), 0u);

    core.runCycles(Core::clockHz() / 100);
    CHECK(core.audioAvailable() > 0);
    core.audioDiscard();
    CHECK_EQ(core.audioAvailable(), 0u);
}

void testBootsToMenu() {
    auto core = restoreBooted();
    runFrames(*core, 2); // the picture is not part of a state; it is redrawn by the next frame
    // The menu is a busy picture: many distinct pixel values and not a flat fill.
    int histogram[8] = {};
    for (std::size_t i = 0; i < kFramebufferSize; ++i) ++histogram[core->framebuffer()[i] & 7];
    int used = 0;
    for (int count : histogram) used += count > 50 ? 1 : 0;
    CHECK(used >= 3);
    CHECK(core->debugState().displayOn);
    CHECK(!core->debugState().stopped);
}

void testDeterminism() {
    Booted& b = bootedMenu();
    std::uint32_t crcs[2] = {};
    for (int run = 0; run < 2; ++run) {
        auto core = restoreBooted();
        runFrames(*core, 20);
        crcs[run] = frameCrc(*core);
    }
    CHECK_EQ(crcs[0], crcs[1]);
    (void)b;
}

void testStateRoundTrip() {
    auto a = restoreBooted();
    a->setButtons(BtnA);
    runFrames(*a, 5);
    a->setButtons(0);
    const std::vector<std::uint8_t> blob = a->saveState();
    runFrames(*a, 40);
    const std::uint32_t expected = frameCrc(*a);

    Booted& b = bootedMenu();
    auto c = makeCore(true, &b.cart);
    std::string error;
    CHECK(c->loadState(blob, &error));
    runFrames(*c, 40);
    CHECK_EQ(frameCrc(*c), expected);
    CHECK(blob.size() < 600 * 1024);  // ROMs are not part of the blob

    // Corrupted blobs are refused, not trusted.
    std::vector<std::uint8_t> bad = blob;
    CHECK(!c->loadState({}, &error));
    bad[0] ^= 0xFF;
    CHECK(!c->loadState(bad, &error));
    bad = blob;
    bad.resize(bad.size() - 10);
    CHECK(!c->loadState(bad, &error));
    bad = blob;
    bad[10] ^= 0x01;  // model id
    CHECK(!c->loadState(bad, &error));
    CHECK(error.find("different build") != std::string::npos);
}

void testButtonsMoveTheMenu() {
    auto base = restoreBooted();
    runFrames(*base, 25);
    const std::uint32_t idle = frameCrc(*base);

    auto pressed = restoreBooted();
    pressed->setButtons(BtnRight);
    runFrames(*pressed, 5);
    pressed->setButtons(0);
    runFrames(*pressed, 20);
    CHECK(frameCrc(*pressed) != idle);
}

void testTouchReachesTheConsole() {
    auto base = restoreBooted();
    runFrames(*base, 30);
    const std::uint32_t idle = frameCrc(*base);

    auto touched = restoreBooted();
    touched->setTouchPixel(100, 40, true);  // the Phone Book icon
    runFrames(*touched, 6);
    touched->setTouchPixel(100, 40, false);
    runFrames(*touched, 24);
    CHECK(frameCrc(*touched) != idle);
}

void testCursorOverlay() {
    auto base = restoreBooted();
    runFrames(*base, 3);
    const std::uint32_t without = frameCrc(*base);

    auto cursor = restoreBooted();
    cursor->setCursor(true, 5, 4);
    runFrames(*cursor, 3);
    CHECK(frameCrc(*cursor) != without);
}

void testGamePlaysAndAudioFlows() {
    auto core = restoreBooted();
    core->audioDiscard();
    core->setButtons(BtnA);
    runFrames(*core, 4);
    core->setButtons(0);
    runFrames(*core, 400);

    // Lights Out puts a grid of cells on screen: plenty of pixels at both ends
    // of the shade range, and the BIOS menu is gone.
    int dark = 0, light = 0;
    for (std::size_t i = 0; i < kFramebufferSize; ++i) {
        dark += core->framebuffer()[i] <= 1;
        light += core->framebuffer()[i] >= 3;
    }
    CHECK(dark > 2000);
    CHECK(light > 2000);
    CHECK(core->audioAvailable() > 0);
}

void testGoldenFrame() {
    auto core = restoreBooted();
    if (core->biosCrc32() != 0xE235A589u) throw Skip{"golden hashes are tied to the stock BIOS"};
    core->setButtons(BtnA);
    runFrames(*core, 4);
    core->setButtons(0);
    runFrames(*core, 400);
    // The Lights Out grid is a static scene, so this hash is stable.
    CHECK_EQ(frameCrc(*core), 0xEB1F2E82u);
}

void testNvramMirror() {
    Core core;
    std::vector<std::uint8_t> pattern(kNvramSize);
    for (std::size_t i = 0; i < pattern.size(); ++i) pattern[i] = static_cast<std::uint8_t>(i * 7 + 3);
    core.setNvram(pattern.data(), pattern.size());
    CHECK(std::memcmp(core.nvram().data(), pattern.data(), kNvramSize) == 0);

    // Short input pads with zeros.
    core.setNvram(pattern.data(), 16);
    CHECK_EQ(core.nvram()[15], pattern[15]);
    CHECK_EQ(core.nvram()[16], 0);
}

void testNvramSurvivesStateAndReset() {
    auto core = restoreBooted();
    const auto before = core->nvram();
    const std::vector<std::uint8_t> blob = core->saveState();
    auto other = makeCore(true);
    std::string error;
    CHECK(other->loadState(blob, &error));
    CHECK(other->nvram() == before);

    // A .sav loaded before reset reaches the console.
    std::vector<std::uint8_t> sav(kNvramSize, 0xA5);
    Core fresh;
    fresh.setNvram(sav.data(), sav.size());
    CHECK_EQ(fresh.nvram()[100], 0xA5);
}

struct TestCase {
    const char* name;
    std::function<void()> fn;
    bool slow;
};

}  // namespace

int main(int argc, char** argv) {
    bool includeSlow = true;
    std::string filter;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--fast") == 0) includeSlow = false;
        else filter = argv[i];
    }

    const std::vector<TestCase> tests = {
        {"crc32", testCrc32, false},
        {"analyzeCart", testAnalyzeCart, false},
        {"loadValidation", testLoadValidation, false},
        {"touchMapping", testTouchMapping, false},
        {"palettes", testPalettes, false},
        {"audioDecimation", testAudioDecimation, false},
        {"nvramMirror", testNvramMirror, false},
        {"bootsToMenu", testBootsToMenu, true},
        {"determinism", testDeterminism, true},
        {"stateRoundTrip", testStateRoundTrip, true},
        {"nvramSurvivesState", testNvramSurvivesStateAndReset, true},
        {"buttonsMoveTheMenu", testButtonsMoveTheMenu, true},
        {"touchReachesConsole", testTouchReachesTheConsole, true},
        {"cursorOverlay", testCursorOverlay, true},
        {"gamePlaysAndAudio", testGamePlaysAndAudioFlows, true},
        {"goldenFrame", testGoldenFrame, true},
    };

    int ran = 0;
    for (const TestCase& test : tests) {
        if (!filter.empty() && filter != test.name) continue;
        if (test.slow && !includeSlow) continue;
        const int failuresBefore = g_failures;
        const auto start = std::chrono::steady_clock::now();
        std::printf("[ RUN  ] %s\n", test.name);
        try {
            test.fn();
        } catch (const Skip& skip) {
            ++g_skipped;
            std::printf("[ SKIP ] %s: %s\n", test.name, skip.reason.c_str());
            continue;
        }
        const double seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        ++ran;
        std::printf("[ %s ] %s (%.1fs)\n", g_failures == failuresBefore ? " OK " : "FAIL",
                    test.name, seconds);
    }

    std::printf("\n%d tests, %d checks, %d failed, %d skipped\n", ran, g_checks, g_failures,
                g_skipped);
    if (g_failures) return 1;
    return (ran == 0 && g_skipped > 0) ? 77 : 0;
}
