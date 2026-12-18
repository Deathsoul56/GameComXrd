// A native model of the Game.com's SM8521: the CPU, its memory map and the on-chip peripherals, executing one
// instruction at a time instead of simulating the translated RTL tick by tick.
//
// The instruction set, flag behaviour and cycle counts follow the MAME `sm8500` core (BSD-3-Clause, Wilbert Pol), which
// the RTL's timing was itself tuned against; the memory map and peripherals follow the RTL. See docs/FAST_CORE.md.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace gamecom::fast {

// What the machine needs from outside: the two ROM images (BIOS 256 KB at physical 0, the cartridge above) and the
// console's battery RAM. All are borrowed.
struct RomSpace {
    const std::uint8_t* bios = nullptr;      // 256 KB
    std::uint8_t (*cart)(const void* ctx, std::uint32_t physAddr) = nullptr;
    const void* cartCtx = nullptr;
    std::uint8_t* nvram = nullptr;           // 8 KB at E000-FFFF
};

class Machine {
public:
    static constexpr std::size_t kBiosSize = 256 * 1024;

    Machine();

    void setRoms(const RomSpace& roms) { m_roms = roms; }
    void reset();

    // Runs whole instructions until at least `beats` phi0 beats have elapsed (a beat is one cycle of the 5 MHz phi0).
    // Returns the beats actually used.
    std::uint32_t run(std::uint32_t beats);
    std::uint64_t totalBeats() const { return m_beats; }

    // Instruction trace in the format of Core::InstructionTrace, so the two can be compared.
    struct Trace {
        std::uint64_t beat;
        std::uint16_t pc;       // after the opcode byte
        std::uint8_t opcode, ps0, ps1;
        std::uint16_t sp;
        std::uint8_t regs[16];
        std::uint8_t next;      // the byte after the opcode (a descriptor for many instructions), for timing analysis
    };
    void setTrace(std::function<void(const Trace&)> trace) { m_trace = std::move(trace); }

    // Memory as the CPU sees it.
    std::uint8_t read(std::uint16_t addr);
    void write(std::uint16_t addr, std::uint8_t value);

    // For tests and the frontend.
    std::uint16_t pc() const { return m_pc; }
    bool halted() const { return m_halted; }

private:
    std::uint8_t readSfr(std::uint8_t addr);
    void writeSfr(std::uint8_t addr, std::uint8_t value);
    std::uint8_t readExternal(std::uint16_t addr);
    void writeExternal(std::uint16_t addr, std::uint8_t value);
    std::uint32_t physical(std::uint16_t addr) const;

    std::uint16_t read16(std::uint16_t addr) { return static_cast<std::uint16_t>((read(addr) << 8) | read(static_cast<std::uint16_t>(addr + 1))); }
    void write16(std::uint16_t addr, std::uint16_t value) {
        write(addr, static_cast<std::uint8_t>(value >> 8));
        write(static_cast<std::uint16_t>(addr + 1), static_cast<std::uint8_t>(value));
    }

    std::uint8_t fetch8() { return read(m_pc++); }
    std::uint16_t fetch16() {
        const std::uint16_t hi = fetch8();
        return static_cast<std::uint16_t>((hi << 8) | fetch8());
    }

    void push8(std::uint8_t value);
    std::uint8_t pop8();
    int step();            // one instruction; returns its beats
    int execute(std::uint8_t op);

    bool condition(std::uint8_t op) const;

    RomSpace m_roms;
    std::function<void(const Trace&)> m_trace;
    std::uint64_t m_beats = 0;

    // CPU
    std::uint16_t m_pc = 0x1020;
    std::uint16_t m_sp = 0;
    std::uint8_t m_ps0 = 0, m_ps1 = 0;
    std::uint8_t m_sys = 0, m_ckc = 0;
    std::uint8_t m_ie0 = 0, m_ie1 = 0, m_ir0 = 0, m_ir1 = 0;
    bool m_halted = false, m_stopped = false;
    bool m_mmu0Enabled = false;
    std::array<std::uint8_t, 5> m_mmu{};

    // Memory
    std::array<std::uint8_t, 0x108> m_regs{};      // the banked register file (a 16 byte window at PS0 & F8)
    std::array<std::uint8_t, 0x80> m_sfr{};        // SFR storage for registers with no model yet
    std::array<std::uint8_t, 0x400> m_iram{};
    std::array<std::uint8_t, 256> m_io{};          // FFxx
    std::array<std::uint8_t, 8192> m_vram0{}, m_vram1{};
};

}  // namespace gamecom::fast
