#include "FastMachine.h"

#include <algorithm>
#include <cstring>

namespace gamecom::fast {

namespace {

constexpr std::uint8_t kC = 0x80, kZ = 0x40, kS = 0x20, kV = 0x10, kD = 0x08, kH = 0x04, kB = 0x02, kI = 0x01;
constexpr std::uint8_t kPairBase[8] = {0, 8, 2, 10, 4, 12, 6, 14};

// The 4 KB internal boot ROM is a tiny stub (the open reimplementation in the RTL); the BIOS proper is external.
constexpr std::uint8_t kBootRom[9][16] = {
    {0x10, 0x85, 0x10, 0x6A, 0x10, 0x85, 0x10, 0x6D, 0x10, 0x70, 0x10, 0x85, 0x10, 0x85, 0x10, 0x73},
    {0x10, 0x85, 0x10, 0x76, 0x10, 0x85, 0x10, 0x79, 0x10, 0x85, 0x10, 0x7C, 0x10, 0x7F, 0x10, 0x82},
    {0xFF, 0xFF, 0xFF, 0xFE, 0x2E, 0x00, 0x00, 0x10, 0x00, 0x11, 0x00, 0x20, 0x58, 0x46, 0x19, 0x4B},
    {0x1C, 0x03, 0xC0, 0x58, 0x02, 0x25, 0x58, 0x04, 0x26, 0x58, 0x03, 0x28, 0x7A, 0x10, 0x61, 0x7C},
    {0x20, 0x2F, 0xC1, 0x09, 0x38, 0x42, 0x30, 0x44, 0xDE, 0x13, 0x71, 0xF8, 0x38, 0x80, 0x20, 0xF0},
    {0x31, 0x80, 0x25, 0x80, 0x31, 0x80, 0x40, 0x00, 0xDE, 0x03, 0x98, 0x20, 0x54, 0xFE, 0x98, 0x10},
    {0x5E, 0x54, 0x69, 0x67, 0x65, 0x72, 0x20, 0x44, 0x4D, 0x47, 0x98, 0x20, 0x39, 0x98, 0x20, 0x3C},
    {0x98, 0x20, 0x3F, 0x98, 0x20, 0x42, 0x98, 0x20, 0x45, 0x98, 0x20, 0x48, 0x98, 0x20, 0x4B, 0x98},
    {0x20, 0x4E, 0x98, 0x20, 0x51, 0xF9, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF},
};

std::uint8_t bootRom(std::uint16_t addr) {
    const unsigned offset = addr & 0x0FFF;
    const unsigned line = offset >> 4;
    return line < 9 ? kBootRom[line][offset & 15] : 0xFF;
}

}  // namespace

Machine::Machine() { reset(); }

void Machine::reset() {
    m_pc = 0x1020;
    m_sp = 0;
    m_ps0 = m_ps1 = m_sys = m_ckc = 0;
    m_ie0 = m_ie1 = m_ir0 = m_ir1 = 0;
    m_halted = m_stopped = false;
    m_mmu0Enabled = false;
    m_mmu.fill(0);
    m_regs.fill(0);
    m_sfr.fill(0);
    m_iram.fill(0);
    m_io.fill(0);
    m_vram0.fill(0);
    m_vram1.fill(0);
    m_sfr[0x14] = 0;
    m_sfr[0x2B] = 0xFF;
    m_sfr[0x2D] = 0x02;
    m_sfr[0x30] = 0xB0;
    m_sfr[0x31] = 0x07;
    m_sfr[0x32] = 0x27;
    m_sfr[0x5F] = 0x38;
    m_beats = 0;
}

// ------------------------------------------------------------------ memory

std::uint32_t Machine::physical(std::uint16_t addr) const {
    switch (addr >> 13) {
        case 0: return (static_cast<std::uint32_t>(m_mmu[0]) << 13) | (addr & 0x1FFF);
        case 1: return (static_cast<std::uint32_t>(m_mmu[1]) << 13) | (addr & 0x1FFF);
        case 2: return (static_cast<std::uint32_t>(m_mmu[2]) << 13) | (addr & 0x1FFF);
        case 3: return (static_cast<std::uint32_t>(m_mmu[3]) << 13) | (addr & 0x1FFF);
        case 4: return (static_cast<std::uint32_t>(m_mmu[4]) << 13) | (addr & 0x1FFF);
        default: return addr;
    }
}

std::uint8_t Machine::readExternal(std::uint16_t addr) {
    if ((addr >> 8) == 0xFF) return m_io[addr & 0xFF];
    if ((addr >> 13) <= 4) {
        const std::uint32_t phys = physical(addr);
        if (phys < kBiosSize) return m_roms.bios ? m_roms.bios[phys] : 0xFF;
        return m_roms.cart ? m_roms.cart(m_roms.cartCtx, phys) : 0xFF;
    }
    return m_roms.nvram ? m_roms.nvram[addr & 0x1FFF] : 0xFF;
}

void Machine::writeExternal(std::uint16_t addr, std::uint8_t value) {
    if ((addr >> 8) == 0xFF) {
        m_io[addr & 0xFF] = value;
        return;
    }
    if ((addr >> 13) > 4 && m_roms.nvram) m_roms.nvram[addr & 0x1FFF] = value;
    // Writes to the ROM windows go nowhere.
}

std::uint8_t Machine::read(std::uint16_t addr) {
    if (addr < 0x10) return m_regs[(m_ps0 & 0xF8) + addr];
    if (addr < 0x80) return readSfr(static_cast<std::uint8_t>(addr));
    if (addr < 0x400) return m_iram[addr];
    if (addr < 0x1000) return 0;
    if (addr < 0x2000 && !m_mmu0Enabled) return bootRom(addr);
    if (addr >= 0xA000 && addr < 0xE000) return 0;  // VRAM is write-only for the CPU
    return readExternal(addr);
}

void Machine::write(std::uint16_t addr, std::uint8_t value) {
    if (addr < 0x10) {
        m_regs[(m_ps0 & 0xF8) + addr] = value;
        return;
    }
    if (addr < 0x80) {
        writeSfr(static_cast<std::uint8_t>(addr), value);
        return;
    }
    if (addr < 0x400) {
        m_iram[addr] = value;
        return;
    }
    if (addr < 0x1000) return;
    if (addr >= 0xA000 && addr < 0xE000) {
        (addr & 0x4000 ? m_vram1 : m_vram0)[addr & 0x1FFF] = value;
        return;
    }
    writeExternal(addr, value);
}

std::uint8_t Machine::readSfr(std::uint8_t addr) {
    switch (addr) {
        case 0x10: return m_ie0;
        case 0x11: return m_ie1;
        case 0x12: return m_ir0;
        case 0x13: return m_ir1;
        case 0x19: return m_sys;
        case 0x1A: return m_ckc;
        case 0x1C: return static_cast<std::uint8_t>(m_sp >> 8);
        case 0x1D: return static_cast<std::uint8_t>(m_sp);
        case 0x1E: return m_ps0;
        case 0x1F: return m_ps1;
        case 0x24: case 0x25: case 0x26: case 0x27: case 0x28: return m_mmu[addr - 0x24];
        default: return m_sfr[addr];
    }
}

void Machine::writeSfr(std::uint8_t addr, std::uint8_t value) {
    switch (addr) {
        case 0x10: m_ie0 = value & 0xD9; return;
        case 0x11: m_ie1 = value & 0x54; return;
        case 0x12: m_ir0 = value & 0xD9; return;
        case 0x13: m_ir1 = value & 0x54; return;
        case 0x19: m_sys = value; return;
        case 0x1A: m_ckc = value; return;
        case 0x1C: m_sp = static_cast<std::uint16_t>((m_sp & 0x00FF) | (value << 8)); return;
        case 0x1D: m_sp = static_cast<std::uint16_t>((m_sp & 0xFF00) | value); return;
        case 0x1E: m_ps0 = value; return;
        case 0x1F: m_ps1 = value; return;
        case 0x24: m_mmu[0] = value; m_mmu0Enabled = true; return;
        case 0x25: case 0x26: case 0x27: case 0x28: m_mmu[addr - 0x24] = value; return;
        default: m_sfr[addr] = value; return;
    }
}

// ------------------------------------------------------------------ stack

void Machine::push8(std::uint8_t value) {
    --m_sp;
    if (!(m_sys & 0x40)) m_sp &= 0xFF;
    write(m_sp, value);
}

std::uint8_t Machine::pop8() {
    const std::uint8_t value = read(m_sp);
    ++m_sp;
    if (!(m_sys & 0x40)) m_sp &= 0xFF;
    return value;
}

bool Machine::condition(std::uint8_t op) const {
    const bool c = m_ps1 & kC, z = m_ps1 & kZ, s = m_ps1 & kS, v = m_ps1 & kV;
    switch (op & 0x0F) {
        case 0x0: return false;
        case 0x1: return s != v;
        case 0x2: return (s && !v) || (s && v && z) || (!s && (z || v));
        case 0x3: return z || c;
        case 0x4: return v;
        case 0x5: return s;
        case 0x6: return z;
        case 0x7: return c;
        case 0x8: return true;
        case 0x9: return s == v;
        case 0xA: return !z && ((s && v) || (!s && !v));
        case 0xB: return !(z || c);
        case 0xC: return !v;
        case 0xD: return !s;
        case 0xE: return !z;
        default: return !c;
    }
}

// ------------------------------------------------------------------ ALU

namespace {

struct Alu {
    std::uint8_t& ps1;

    void sub8(std::uint32_t a, std::uint32_t b, std::uint32_t& res, std::uint8_t keep, bool borrowIn = false, bool full = false) {
        res = a - b - (borrowIn ? 1 : 0);
        ps1 = ps1 & keep;
        if (res > 0xFF) ps1 |= kC;
        if ((res & 0xFF) == 0) ps1 |= kZ;
        if (res & 0x80) ps1 |= kS;
        if (((b ^ a) & (res ^ a)) & 0x80) ps1 |= kV;
        if (full) {
            ps1 |= kD;
            if ((a ^ b ^ res) & 0x10) ps1 |= kH;
        }
    }
    void sub16(std::uint32_t a, std::uint32_t b, std::uint32_t& res, std::uint8_t keep, bool borrowIn = false, bool full = false) {
        res = a - b - (borrowIn ? 1 : 0);
        ps1 = ps1 & keep;
        if (res > 0xFFFF) ps1 |= kC;
        if ((res & 0xFFFF) == 0) ps1 |= kZ;
        if (res & 0x8000) ps1 |= kS;
        if (((b ^ a) & (res ^ a)) & 0x8000) ps1 |= kV;
        if (full) {
            ps1 |= kD;
            if ((a ^ b ^ res) & 0x10) ps1 |= kH;
        }
    }
    std::uint32_t cmp8(std::uint32_t a, std::uint32_t b) { std::uint32_t r; sub8(a, b, r, kB | kI | kH | kD); return r; }
    std::uint32_t sub8f(std::uint32_t a, std::uint32_t b) { std::uint32_t r; sub8(a, b, r, kB | kI, false, true); return r; }
    std::uint32_t sbc8(std::uint32_t a, std::uint32_t b) { std::uint32_t r; sub8(a, b, r, kB | kI, (ps1 & kC) != 0, true); return r; }
    std::uint32_t cmp16(std::uint32_t a, std::uint32_t b) { std::uint32_t r; sub16(a, b, r, kB | kI | kH | kD); return r; }
    std::uint32_t sub16f(std::uint32_t a, std::uint32_t b) { std::uint32_t r; sub16(a, b, r, kB | kI, false, true); return r; }
    std::uint32_t sbc16(std::uint32_t a, std::uint32_t b) { std::uint32_t r; sub16(a, b, r, kB | kI, (ps1 & kC) != 0, true); return r; }

    std::uint32_t add8(std::uint32_t a, std::uint32_t b, bool carry = false, bool adc = false) {
        const std::uint32_t res = a + b + (carry ? 1 : 0);
        ps1 &= kB | kI;
        if (res > 0xFF) ps1 |= kC;
        if ((res & 0xFF) == 0) ps1 |= kZ;
        if (res & 0x80) ps1 |= kS;
        // The MAME ADD8 overflow term differs from ADC8 (kept as it is; the RTL follows the same).
        const bool overflow = adc ? (((b ^ a) & (res ^ a)) & 0x80) != 0 : (((b ^ a ^ 0x80) & (res ^ a)) & 0x80) != 0;
        if (overflow) ps1 |= kV;
        if ((a ^ b ^ res) & 0x10) ps1 |= kH;
        return res;
    }
    std::uint32_t add16(std::uint32_t a, std::uint32_t b, bool carry = false) {
        const std::uint32_t res = a + b + (carry ? 1 : 0);
        ps1 &= kB | kI;
        if (res > 0xFFFF) ps1 |= kC;
        if ((res & 0xFFFF) == 0) ps1 |= kZ;
        if (res & 0x8000) ps1 |= kS;
        if (((b ^ a) & (res ^ a)) & 0x8000) ps1 |= kV;
        if ((a ^ b ^ res) & 0x10) ps1 |= kH;
        return res;
    }

    std::uint32_t neg8(std::uint32_t a) {
        const std::uint32_t res = static_cast<std::uint32_t>(-static_cast<std::int32_t>(a));
        ps1 &= kD | kH | kB | kI;
        if ((res & 0xFF) == 0) ps1 |= kC | kZ;
        if (res & 0x80) ps1 |= kS;
        if ((res & 0xFF) == 0x80) ps1 |= kV;
        return res;
    }
    std::uint32_t com8(std::uint32_t a) {
        const std::uint32_t res = ~a;
        ps1 &= kC | kD | kH | kB | kI;
        if ((res & 0xFF) == 0) ps1 |= kZ;
        if (res & 0x80) ps1 |= kS;
        return res;
    }
    std::uint32_t rr8(std::uint32_t d) {
        std::uint32_t res = d >> 1;
        if (d & 1) res |= 0x80;
        ps1 &= kD | kH | kB | kI;
        if (d & 1) ps1 |= kC;
        if ((res & 0xFF) == 0) ps1 |= kZ;
        if (res & 0x80) ps1 |= kS;
        if (((d ^ res) & 0x80) && !(res & 0x80)) ps1 |= kV;
        return res;
    }
    std::uint32_t rl8(std::uint32_t d) {
        std::uint32_t res = d << 1;
        if (d & 0x80) res |= 1;
        ps1 &= kD | kH | kB | kI;
        if (d & 0x80) ps1 |= kC;
        if ((res & 0xFF) == 0) ps1 |= kZ;
        if (res & 0x80) ps1 |= kS;
        if ((d ^ res) & 0x80) ps1 |= kV;
        return res;
    }
    std::uint32_t rrc8(std::uint32_t d) {
        std::uint32_t res = d >> 1;
        if (ps1 & kC) res |= 0x80;
        ps1 &= kD | kH | kB | kI;
        if (d & 1) ps1 |= kC;
        if ((res & 0xFF) == 0) ps1 |= kZ;
        if (res & 0x80) ps1 |= kS;
        if (((d ^ res) & 0x80) && !(res & 0x80)) ps1 |= kV;
        return res;
    }
    std::uint32_t rlc8(std::uint32_t d) {
        std::uint32_t res = d << 1;
        if (ps1 & kC) res |= 1;
        ps1 &= kD | kH | kB | kI;
        if (d & 0x80) ps1 |= kC;
        if ((res & 0xFF) == 0) ps1 |= kZ;
        if (res & 0x80) ps1 |= kS;
        if ((d ^ res) & 0x80) ps1 |= kV;
        return res;
    }
    std::uint32_t srl8(std::uint32_t d) {
        const std::uint32_t res = d >> 1;
        ps1 &= kD | kH | kB | kI;
        if (d & 1) ps1 |= kC;
        if ((res & 0xFF) == 0) ps1 |= kZ;
        return res;
    }
    std::uint32_t sra8(std::uint32_t d) {
        std::uint32_t res = d >> 1;
        if (d & 0x80) res |= 0x80;
        ps1 &= kD | kH | kB | kI;
        if (d & 1) ps1 |= kC;
        if ((res & 0xFF) == 0) ps1 |= kZ;
        if (res & 0x80) ps1 |= kS;
        return res;
    }
    std::uint32_t sll8(std::uint32_t d) {
        const std::uint32_t res = d << 1;
        ps1 &= kD | kH | kB | kI;
        if (d & 0x80) ps1 |= kC;
        if ((res & 0xFF) == 0) ps1 |= kZ;
        if (res & 0x80) ps1 |= kS;
        return res;
    }
    std::uint32_t inc8(std::uint32_t d) {
        const std::uint32_t res = d + 1;
        ps1 &= kC | kD | kH | kB | kI;
        if ((res & 0xFF) == 0) ps1 |= kZ;
        if (res & 0x80) ps1 |= kS;
        if (((d ^ res) & 0x80) && !(res & 0x80)) ps1 |= kV;
        return res;
    }
    std::uint32_t inc16(std::uint32_t d) {
        const std::uint32_t res = d + 1;
        ps1 &= kC | kD | kH | kB | kI;
        if ((res & 0xFFFF) == 0) ps1 |= kZ;
        if (res & 0x8000) ps1 |= kS;
        if (((d ^ res) & 0x8000) && !(res & 0x8000)) ps1 |= kV;
        return res;
    }
    std::uint32_t dec8(std::uint32_t d) {
        const std::uint32_t res = d - 1;
        ps1 &= kC | kD | kH | kB | kI;
        if ((res & 0xFF) == 0) ps1 |= kZ;
        if (res & 0x80) ps1 |= kS;
        if (((d ^ res) & 0x80) && (res & 0x80)) ps1 |= kV;
        return res;
    }
    std::uint32_t dec16(std::uint32_t d) {
        const std::uint32_t res = d - 1;
        ps1 &= kC | kD | kH | kB | kI;
        if ((res & 0xFFFF) == 0) ps1 |= kZ;
        if (res & 0x8000) ps1 |= kS;
        if (((d ^ res) & 0x8000) && (res & 0x8000)) ps1 |= kV;
        return res;
    }
    std::uint32_t and8(std::uint32_t a, std::uint32_t b) {
        const std::uint32_t res = a & b;
        ps1 &= kB | kC | kI | kH | kD;
        if ((res & 0xFF) == 0) ps1 |= kZ;
        if (res & 0x80) ps1 |= kS;
        return res;
    }
    std::uint32_t or8(std::uint32_t a, std::uint32_t b) {
        const std::uint32_t res = a | b;
        ps1 &= kB | kC | kI | kH | kD;
        if ((res & 0xFF) == 0) ps1 |= kZ;
        if (res & 0x80) ps1 |= kS;
        return res;
    }
    std::uint32_t xor8(std::uint32_t a, std::uint32_t b) {
        const std::uint32_t res = a ^ b;
        ps1 &= kB | kC | kI | kH | kD;
        if ((res & 0xFF) == 0) ps1 |= kZ;
        if (res & 0x80) ps1 |= kS;
        return res;
    }
    std::uint32_t and16(std::uint32_t a, std::uint32_t b) {
        const std::uint32_t res = a & b;
        ps1 &= kC | kS | kB | kI | kH | kD;
        if ((res & 0xFFFF) == 0) ps1 |= kZ;
        return res;
    }
    std::uint32_t or16(std::uint32_t a, std::uint32_t b) {
        const std::uint32_t res = a | b;
        ps1 &= kB | kI | kH | kD | kC | kS;
        if ((res & 0xFFFF) == 0) ps1 |= kZ;
        return res;
    }
    std::uint32_t xor16(std::uint32_t a, std::uint32_t b) {
        const std::uint32_t res = a ^ b;
        ps1 &= kB | kI | kH | kD | kC | kS;
        if ((res & 0xFFFF) == 0) ps1 |= kZ;
        return res;
    }
    std::uint32_t da8(std::uint32_t d) {
        std::uint32_t res = d;
        if (ps1 & kD) {
            if (ps1 & kC) res += (ps1 & kH) ? 0x9A : 0xA0;
            else if (ps1 & kH) res += 0xFA;
        } else if (ps1 & kC) {
            if (ps1 & kH) res += 0x66;
            else res += ((res & 0x0F) < 10) ? 0x60 : 0x66;
        } else if (ps1 & kH) {
            if ((res & 0xF0) < 0xA0) {
                res += 0x06;
            } else {
                res += 0x66;
                ps1 |= kC;
            }
        } else if ((res & 0x0F) < 10) {
            if ((res & 0xF0) >= 0xA0) {
                res += 0x60;
                ps1 |= kC;
            }
        } else if ((res & 0xF0) < 0x90) {
            res += 0x06;
        } else {
            res += 0x66;
            ps1 |= kC;
        }
        ps1 &= static_cast<std::uint8_t>(~(kZ | kS));
        if ((res & 0xFF) == 0) ps1 |= kZ;
        if (res & 0x80) ps1 |= kS;
        return res;
    }
    static std::uint32_t swap8(std::uint32_t d) { return (d << 4) | (d >> 4); }
};

}  // namespace

// ------------------------------------------------------------------ execution

std::uint32_t Machine::run(std::uint32_t beats) {
    std::uint32_t used = 0;
    while (used < beats) used += static_cast<std::uint32_t>(step());
    return used;
}

int Machine::step() {
    if (m_halted) {
        m_beats += 4;
        return 4;
    }
    const std::uint8_t op = read(m_pc++);
    if (m_trace) {
        Trace t{};
        t.beat = m_beats;
        t.pc = m_pc;
        t.opcode = op;
        t.ps0 = m_ps0;
        t.ps1 = m_ps1;
        t.sp = m_sp;
        for (int i = 0; i < 16; ++i) t.regs[i] = m_regs[(m_ps0 & 0xF8) + i];
        t.next = read(m_pc);
        m_trace(t);
    }
    const int cycles = execute(op);
    m_beats += static_cast<std::uint64_t>(cycles);
    return cycles;
}

int Machine::execute(std::uint8_t op) {
    Alu alu{m_ps1};
    int cycles = 0;
    const bool wideSp = (m_sys & 0x40) != 0;

    // Addressing modes shared by many opcodes (MAME's ARG_ macros).
    struct Rmb { std::uint8_t reg; std::uint8_t desc; std::uint16_t addr; };
    const auto rmb = [&]() {
        Rmb r{};
        const std::uint8_t d = fetch8();
        r.desc = d;
        r.reg = (d >> 3) & 7;
        std::uint16_t s = 0;
        switch (d & 0xC0) {
            case 0x00: s = read(d & 7); break;
            case 0x40: s = read(d & 7); write(d & 7, static_cast<std::uint8_t>(s + 1)); break;
            case 0x80:
                s = fetch8();
                if (d & 7) s = static_cast<std::uint16_t>(s + read(d & 7));
                break;
            default: s = read(d & 7); write(d & 7, static_cast<std::uint8_t>(s - 1)); break;
        }
        r.addr = s;
        return r;
    };
    const auto rmbCycles = [&](const Rmb& r, int a, int b, int c, int d, int e) {
        switch (r.desc & 0xC0) {
            case 0x00: return a;
            case 0x40: return b;
            case 0x80: return (r.desc & 7) ? d : c;
            default: return e;
        }
    };
    const auto rmw = [&]() {
        Rmb r{};
        const std::uint8_t d = fetch8();
        r.desc = d;
        r.reg = (d >> 3) & 7;
        std::uint16_t s = 0;
        switch (d & 0xC0) {
            case 0x00: s = read16(kPairBase[d & 7]); break;
            case 0x40: s = read16(kPairBase[d & 7]); write16(kPairBase[d & 7], static_cast<std::uint16_t>(s + 1)); break;
            case 0x80:
                s = fetch16();
                if (d & 7) s = static_cast<std::uint16_t>(s + read16(kPairBase[d & 7]));
                break;
            default:
                s = static_cast<std::uint16_t>(read16(kPairBase[d & 7]) - 1);
                write16(kPairBase[d & 7], s);
                break;
        }
        r.addr = s;
        return r;
    };
    // RTL timing (rmw_fetch_resume_cycles): the absolute form is the cheaper of the two 16-bit-address forms, and
    // MOV R,(RR)+ / MOV (RR)+,R overlap the pointer update with the access.
    const auto rmwCycles = [&](const Rmb& r, bool move) {
        switch (r.desc & 0xC0) {
            case 0x00: return 8;
            case 0x40: return move ? 8 : 13;
            case 0x80: return (r.desc & 7) ? 15 : 11;
            default: return 13;
        }
    };
    const auto smw = [&]() {
        Rmb r{};
        const std::uint8_t d = fetch8();
        r.desc = d;
        r.reg = kPairBase[(d >> 3) & 7];
        std::uint16_t s = 0;
        switch (d & 0xC0) {
            case 0x00: s = read16(kPairBase[d & 7]); break;
            case 0x40: s = read16(kPairBase[d & 7]); write16(kPairBase[d & 7], static_cast<std::uint16_t>(s + 2)); break;
            case 0x80:
                s = fetch16();
                if (d & 7) s = static_cast<std::uint16_t>(s + read16(kPairBase[d & 7]));
                break;
            default:
                s = static_cast<std::uint16_t>(read16(kPairBase[d & 7]) - 2);
                write16(kPairBase[d & 7], s);
                break;
        }
        r.addr = s;
        return r;
    };

    const auto byteOp = [&](std::uint8_t sub, std::uint32_t a, std::uint32_t b, std::uint32_t& out) -> bool {
        // sub is op & 7 for the 0x10/0x20/0x30/0x40/0x50 families: CMP ADD SUB ADC SBC AND OR XOR.
        switch (sub) {
            case 0: alu.cmp8(a, b); return false;
            case 1: out = alu.add8(a, b); return true;
            case 2: out = alu.sub8f(a, b); return true;
            case 3: out = alu.add8(a, b, (m_ps1 & kC) != 0, true); return true;
            case 4: out = alu.sbc8(a, b); return true;
            case 5: out = alu.and8(a, b); return true;
            case 6: out = alu.or8(a, b); return true;
            default: out = alu.xor8(a, b); return true;
        }
    };
    const auto wordOp = [&](std::uint8_t sub, std::uint32_t a, std::uint32_t b, std::uint32_t& out) -> bool {
        switch (sub) {
            case 0: alu.cmp16(a, b); return false;
            case 1: out = alu.add16(a, b); return true;
            case 2: out = alu.sub16f(a, b); return true;
            case 3: out = alu.add16(a, b, (m_ps1 & kC) != 0); return true;
            case 4: out = alu.sbc16(a, b); return true;
            case 5: out = alu.and16(a, b); return true;
            case 6: out = alu.or16(a, b); return true;
            default: out = alu.xor16(a, b); return true;
        }
    };
    const auto unary = [&](std::uint8_t kind, std::uint32_t v) -> std::uint32_t {
        switch (kind) {
            case 0: return alu.neg8(v);
            case 1: return alu.com8(v);
            case 2: return alu.rr8(v);
            case 3: return alu.rl8(v);
            case 4: return alu.rrc8(v);
            case 5: return alu.rlc8(v);
            default: return alu.srl8(v);
        }
    };

    std::uint32_t res = 0;
    switch (op) {
        // ---- 00-0F: direct single operand
        case 0x00: { const auto r = fetch8(); write(r, 0); return 4; }
        case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07:
        case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D: {
            const auto r = fetch8();
            const std::uint32_t v = read(r);
            switch (op) {
                case 0x01: res = alu.neg8(v); cycles = 5; break;
                case 0x02: res = alu.com8(v); cycles = 4; break;
                case 0x03: res = alu.rr8(v); cycles = 4; break;
                case 0x04: res = alu.rl8(v); cycles = 4; break;
                case 0x05: res = alu.rrc8(v); cycles = 4; break;
                case 0x06: res = alu.rlc8(v); cycles = 4; break;
                case 0x07: res = alu.srl8(v); cycles = 4; break;
                case 0x08: res = alu.inc8(v); cycles = 4; break;
                case 0x09: res = alu.dec8(v); cycles = 4; break;
                case 0x0A: res = alu.sra8(v); cycles = 4; break;
                case 0x0B: res = alu.sll8(v); cycles = 4; break;
                case 0x0C: res = alu.da8(v); cycles = 4; break;
                default: res = Alu::swap8(v); cycles = 7; break;
            }
            write(r, static_cast<std::uint8_t>(res));
            return cycles;
        }
        case 0x0E: { const auto r = fetch8(); push8(read(r)); return 10; }
        case 0x0F: { const auto r = fetch8(); write(r, pop8()); return 10; }
        // ---- 10-17: Rr,Rs compact
        case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: case 0x15: case 0x16: case 0x17: {
            std::uint8_t r1 = fetch8();
            std::uint8_t r2 = 0;
            if ((r1 & 0xC0) == 0) {
                r2 = r1 & 7;
                r1 = (r1 >> 3) & 7;
            }
            if (byteOp(op & 7, read(r1), read(r2), res)) write(r1, static_cast<std::uint8_t>(res));
            return 5;
        }
        case 0x18: { const auto r = fetch8(); write16(r, static_cast<std::uint16_t>(alu.inc16(read16(r)))); return 8; }
        case 0x19: { const auto r = fetch8(); write16(r, static_cast<std::uint16_t>(alu.dec16(read16(r)))); return 8; }
        case 0x1A: {
            std::uint8_t r1 = fetch8();
            std::uint8_t r2 = 0;
            if ((r1 & 0xC0) == 0) {
                r2 = r1 & 7;
                r1 = (r1 >> 3) & 7;
            }
            const std::uint8_t ptr = read(r1);
            if (r2 == 0) {
                res = 0;
                cycles = 7;
            } else {
                res = unary(r2, read(ptr));
                cycles = r2 == 1 ? 8 : (r2 == 7 ? 6 : 7);
            }
            write(ptr, static_cast<std::uint8_t>(res));
            return cycles;
        }
        case 0x1B: {
            std::uint8_t r1 = fetch8();
            std::uint8_t r2 = 0;
            if ((r1 & 0xC0) == 0) {
                r2 = r1 & 7;
                r1 = (r1 >> 3) & 7;
            }
            const std::uint8_t ptr = read(r1);
            switch (r2) {
                case 0: write(ptr, static_cast<std::uint8_t>(alu.inc8(read(ptr)))); return 7;
                case 1: write(ptr, static_cast<std::uint8_t>(alu.dec8(read(ptr)))); return 7;
                case 2: write(ptr, static_cast<std::uint8_t>(alu.sra8(read(ptr)))); return 6;
                case 3: write(ptr, static_cast<std::uint8_t>(alu.sll8(read(ptr)))); return 6;
                case 4: write(ptr, static_cast<std::uint8_t>(alu.da8(read(ptr)))); return 7;
                case 5: write(ptr, static_cast<std::uint8_t>(Alu::swap8(read(ptr)))); return 9;
                case 6: push8(read(ptr)); return wideSp ? 13 : 8;
                default: write(ptr, pop8()); return wideSp ? 12 : 11;
            }
        }
        case 0x1C: case 0x1D: {
            const std::uint8_t r1 = fetch8();
            const std::uint8_t mask = static_cast<std::uint8_t>(1u << (r1 & 7));
            std::uint16_t d = fetch8();
            std::uint16_t addr;
            if (r1 & 0x38) addr = static_cast<std::uint16_t>(d + read((r1 >> 3) & 7));
            else addr = static_cast<std::uint16_t>(0xFF00 + d);
            const std::uint8_t v = read(addr);
            write(addr, op == 0x1C ? static_cast<std::uint8_t>(v & ~mask) : static_cast<std::uint8_t>(v | mask));
            return (r1 & 0x38) ? 8 : 12;
        }
        case 0x1E: { const auto r = fetch8(); push8(read(static_cast<std::uint16_t>(r + 1))); push8(read(r)); return wideSp ? 12 : 9; }
        case 0x1F: {
            const auto r = fetch8();
            write(r, pop8());
            write(static_cast<std::uint16_t>(r + 1), pop8());
            return wideSp ? 12 : 13;
        }
        // ---- 20-29: Rr,@r and friends
        case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: {
            const Rmb m = rmb();
            if (byteOp(op & 7, read(m.reg), read(m.addr), res)) write(m.reg, static_cast<std::uint8_t>(res));
            return rmbCycles(m, 7, 8, 10, 8, 9);
        }
        case 0x28: { const Rmb m = rmb(); write(m.reg, read(m.addr)); return rmbCycles(m, 6, 7, 10, 7, 8); }
        case 0x29: { const Rmb m = rmb(); write(m.addr, read(m.reg)); return rmbCycles(m, 8, 8, 10, 9, 9); }
        case 0x2A: case 0x2B: {
            const std::uint8_t r1 = fetch8();
            const std::uint8_t mask = static_cast<std::uint8_t>(1u << (r1 & 7));
            std::uint16_t d = fetch8();
            std::uint16_t addr = (r1 & 0x38) ? static_cast<std::uint16_t>(d + read((r1 >> 3) & 7)) : static_cast<std::uint16_t>(0xFF00 + d);
            const std::uint8_t rel = fetch8();
            const bool set = (read(addr) & mask) != 0;
            // BBC (2A) branches when the bit is clear, BBS (2B) when it is set.
            // MAME reads (addr, rel) in the order operand, offset; offset d1 is the third byte.
            (void)d;
            const bool take = (op == 0x2B) ? set : !set;
            if (take) m_pc = static_cast<std::uint16_t>(m_pc + static_cast<std::int8_t>(rel));
            int c = take ? 14 : 10;
            if ((r1 & 0x38) == 0) c += 2;
            return c;
        }
        case 0x2C: {
            const auto r = fetch8();
            std::uint16_t v = read16(r);
            v = (v & 0x80) ? static_cast<std::uint16_t>(v | 0xFF00) : static_cast<std::uint16_t>(v & 0x00FF);
            write16(r, v);
            return 6;
        }
        case 0x2D: return 4;
        case 0x2E: m_ps0 = fetch8(); return 4;
        case 0x2F: {
            const std::uint8_t r = fetch8();
            const std::uint8_t mask = fetch8();
            m_ps1 &= static_cast<std::uint8_t>(~kV);
            if ((read(r) & mask) == 0) m_ps1 |= kZ;
            else m_ps1 &= static_cast<std::uint8_t>(~kZ);
            return 6;
        }
        // ---- 30-3B: Rr,@rr family
        case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x35: case 0x36: case 0x37: {
            const Rmb m = rmw();
            if (byteOp(op & 7, read(m.reg), read(m.addr), res)) write(m.reg, static_cast<std::uint8_t>(res));
            return rmwCycles(m, false);
        }
        case 0x38: { const Rmb m = rmw(); write(m.reg, read(m.addr)); return rmwCycles(m, true); }
        case 0x39: { const Rmb m = rmw(); write(m.addr, read(m.reg)); return rmwCycles(m, true); }
        case 0x3A: {
            const Rmb m = smw();
            write16(m.reg, read16(m.addr));
            switch (m.desc & 0xC0) {
                case 0x00: return 11;
                case 0x40: return 16;
                case 0x80: return (m.desc & 7) ? 18 : 14;
                default: return 16;
            }
        }
        case 0x3B: {
            const Rmb m = smw();
            write16(m.addr, read16(m.reg));
            switch (m.desc & 0xC0) {
                case 0x00: return 11;
                case 0x40: return 16;
                case 0x80: return (m.desc & 7) ? 18 : 14;
                default: return 16;
            }
        }
        case 0x3C: {
            std::uint8_t r1 = fetch8();
            std::uint8_t r2 = 0;
            if ((r1 & 0xC0) == 0) {
                r2 = kPairBase[r1 & 7];
                r1 = kPairBase[(r1 >> 3) & 7];
            }
            write16(r1, read16(r2));
            return 7;
        }
        case 0x3D: return 4;
        case 0x3E: case 0x3F: {
            const std::uint8_t r1 = fetch8();
            std::uint16_t s = 0;
            switch (r1 & 0xC0) {
                case 0x00: s = read16(kPairBase[r1 & 7]); break;
                case 0x40:
                    s = fetch16();
                    if (r1 & 0x38) s = static_cast<std::uint16_t>(s + read((r1 >> 3) & 7));
                    s = read16(s);
                    break;
                default: break;
            }
            if (op == 0x3F) {
                push8(static_cast<std::uint8_t>(m_pc));
                push8(static_cast<std::uint8_t>(m_pc >> 8));
            }
            m_pc = s;
            if (op == 0x3E) {
                switch (r1 & 0xC0) {
                    case 0x00: return 7;
                    case 0x40: return (r1 & 0x38) ? 19 : 15;
                    default: return 4;
                }
            }
            switch (r1 & 0xC0) {
                case 0x00: return wideSp ? 14 : 11;
                case 0x40: return (r1 & 0x38) ? (wideSp ? 26 : 23) : (wideSp ? 22 : 19);
                default: return 4;
            }
        }
        // ---- 40-48: Rr,Rs full
        case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47: {
            const std::uint8_t r2 = fetch8();
            const std::uint8_t r1 = fetch8();
            if (byteOp(op & 7, read(r1), read(r2), res)) write(r1, static_cast<std::uint8_t>(res));
            return 6;
        }
        case 0x48: { const std::uint8_t r2 = fetch8(); const std::uint8_t r1 = fetch8(); write(r1, read(r2)); return 6; }
        case 0x49: {
            const std::uint16_t target = fetch16();
            push8(static_cast<std::uint8_t>(m_pc));
            push8(static_cast<std::uint8_t>(m_pc >> 8));
            m_pc = target;
            return wideSp ? 13 : 10;
        }
        case 0x4A: { const std::uint8_t r2 = fetch8(); const std::uint8_t r1 = fetch8(); write16(r1, read16(r2)); return 8; }
        case 0x4B: { const std::uint8_t r1 = fetch8(); const std::uint16_t w = fetch16(); write16(r1, w); return 9; }
        case 0x4C: {
            const std::uint8_t r2 = fetch8();
            const std::uint8_t r1 = fetch8();
            res = (static_cast<std::uint32_t>(read(r1 | 1)) * read(r2)) & 0xFFFF;
            write16(r1, static_cast<std::uint16_t>(res));
            m_ps1 &= static_cast<std::uint8_t>(~(kZ | kV));
            if (res == 0) m_ps1 |= kZ;
            return 24;
        }
        case 0x4D: {
            const std::uint8_t imm = fetch8();
            const std::uint8_t r1 = fetch8();
            res = (static_cast<std::uint32_t>(read(r1 | 1)) * imm) & 0xFFFF;
            write16(r1, static_cast<std::uint16_t>(res));
            m_ps1 &= static_cast<std::uint8_t>(~(kZ | kV));
            if (res == 0) m_ps1 |= kZ;
            return 24;
        }
        case 0x4E: {
            const std::uint8_t r2 = fetch8();
            const std::uint8_t r1 = fetch8();
            switch (r2 & 0xC0) {
                case 0x40: {
                    std::uint32_t v = read(r1);
                    v = (m_ps1 & kB) ? (v | (1u << (r2 & 7))) : (v & ~(1u << (r2 & 7)));
                    write(r1, static_cast<std::uint8_t>(v));
                    break;
                }
                case 0x00:
                    m_ps1 &= kC | kS | kD | kH | kI;
                    if (read(r1) & (1u << (r2 & 7))) m_ps1 |= kB;
                    else m_ps1 |= kZ;
                    break;
                default: break;
            }
            return 6;
        }
        case 0x4F: {
            const std::uint8_t r2 = fetch8();
            const std::uint8_t r1 = fetch8();
            const std::uint32_t s1 = read(r1) & (1u << (r2 & 7));
            const std::uint32_t s2 = ((m_ps1 & kB) >> 1) << (r2 & 7);
            switch (r2 & 0xC0) {
                case 0x00:
                    m_ps1 &= static_cast<std::uint8_t>(~(kZ | kV));
                    if (s1 == s2) m_ps1 |= kZ;
                    break;
                case 0x40:
                    m_ps1 &= static_cast<std::uint8_t>(~(kZ | kV | kB));
                    m_ps1 |= (s1 & s2) ? kB : kZ;
                    break;
                case 0x80:
                    m_ps1 &= static_cast<std::uint8_t>(~(kZ | kV | kB));
                    m_ps1 |= (s1 | s2) ? kB : kZ;
                    break;
                default:
                    m_ps1 &= static_cast<std::uint8_t>(~(kZ | kV | kB));
                    m_ps1 |= (s1 ^ s2) ? kB : kZ;
                    break;
            }
            return 6;
        }
        // ---- 50-58: Rr,#i
        case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57: {
            const std::uint8_t imm = fetch8();
            const std::uint8_t r1 = fetch8();
            if (byteOp(op & 7, read(r1), imm, res)) write(r1, static_cast<std::uint8_t>(res));
            return 6;
        }
        case 0x58: { const std::uint8_t imm = fetch8(); const std::uint8_t r1 = fetch8(); write(r1, imm); return 6; }
        case 0x59: return 2;
        case 0x5A: {
            const std::uint8_t mode = fetch8();
            std::uint8_t imm = fetch8();
            int extra = 0;
            switch (mode & 0xC0) {
                case 0x00: alu.cmp8(read(read(mode & 7)), imm); break;
                case 0x40: {
                    const std::uint8_t pr = mode & 7;
                    const std::uint8_t p = read(pr);
                    alu.cmp8(read(p), imm);
                    write(pr, static_cast<std::uint8_t>(p + 1));
                    break;
                }
                case 0x80: {
                    const std::uint16_t addr = static_cast<std::uint16_t>(imm + read(mode & 7));
                    imm = fetch8();
                    alu.cmp8(read(addr), imm);
                    extra = 4;
                    break;
                }
                default: {
                    const std::uint8_t pr = mode & 7;
                    const std::uint16_t p = static_cast<std::uint16_t>(read(pr) - 1);
                    write(pr, static_cast<std::uint8_t>(p));
                    alu.cmp8(read(p), imm);
                    break;
                }
            }
            return 7 + extra;
        }
        case 0x5B: {
            const std::uint8_t mode = fetch8();
            std::uint8_t imm = fetch8();
            int extra = 0;
            switch (mode & 0xC0) {
                case 0x00: write(read(read(mode & 7)), imm); break;
                case 0x40: {
                    const std::uint8_t pr = mode & 7;
                    const std::uint8_t p = read(pr);
                    write(p, imm);
                    write(pr, static_cast<std::uint8_t>(p + 1));
                    break;
                }
                case 0x80: {
                    const std::uint16_t addr = static_cast<std::uint16_t>(imm + read(mode & 7));
                    imm = fetch8();
                    write(read(addr), imm);
                    extra = 4;
                    break;
                }
                default: {
                    const std::uint8_t pr = mode & 7;
                    const std::uint16_t p = static_cast<std::uint16_t>(read(pr) - 1);
                    write(pr, static_cast<std::uint8_t>(p));
                    write(read(p), imm);
                    break;
                }
            }
            return 6 + extra;
        }        case 0x5C: {
            const std::uint8_t r2 = fetch8();
            const std::uint8_t r1 = fetch8();
            m_ps1 &= static_cast<std::uint8_t>(~(kZ | kV));
            const std::uint32_t divisor = read(static_cast<std::uint16_t>(r2 + 1));
            if (divisor) {
                const std::uint16_t dividend = read16(r1);
                res = dividend / divisor;
                write(r2, static_cast<std::uint8_t>(dividend % divisor));
                write16(r1, static_cast<std::uint16_t>(res));
                if (res == 0) m_ps1 |= kZ;
            } else {
                m_ps1 |= kV;
            }
            return 47;
        }
        case 0x5D: {
            const std::uint8_t imm = fetch8();
            const std::uint8_t r1 = fetch8();
            m_ps1 &= static_cast<std::uint8_t>(~(kZ | kV));
            if (imm) {
                res = read16(r1) / imm;
                write16(r1, static_cast<std::uint16_t>(res));
                if (res == 0) m_ps1 |= kZ;
            } else {
                m_ps1 |= kV;
            }
            return 44;
        }
        case 0x5E: {
            const std::uint8_t r2 = fetch8();
            const std::uint8_t mask = fetch8();
            const std::uint8_t r1 = fetch8();
            write(r1, static_cast<std::uint8_t>((read(r1) & mask) | read(r2)));
            return 9;
        }
        case 0x5F: {
            const std::uint8_t imm = fetch8();
            const std::uint8_t mask = fetch8();
            const std::uint8_t r1 = fetch8();
            write(r1, static_cast<std::uint8_t>((read(r1) & mask) | imm));
            return 8;
        }
        // ---- 60-6F: word ops
        case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: case 0x66: case 0x67: {
            const std::uint8_t r2 = fetch8();
            const std::uint8_t r1 = fetch8();
            if (wordOp(op & 7, read16(r1), read16(r2), res)) write16(r1, static_cast<std::uint16_t>(res));
            return (op & 7) == 0 ? 9 : ((op & 7) >= 5 ? 14 : 10);
        }
        case 0x68: case 0x69: case 0x6A: case 0x6B: case 0x6C: case 0x6D: case 0x6E: case 0x6F: {
            const std::uint8_t r1 = fetch8();
            const std::uint16_t w = fetch16();
            if (wordOp(op & 7, read16(r1), w, res)) write16(r1, static_cast<std::uint16_t>(res));
            return (op & 7) == 0 ? 9 : ((op & 7) >= 5 ? 13 : 10);
        }
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77: {
            const std::int8_t rel = static_cast<std::int8_t>(fetch8());
            const std::uint16_t target = static_cast<std::uint16_t>(m_pc + rel);
            const std::uint8_t v = static_cast<std::uint8_t>(read(op & 7) - 1);
            write(op & 7, v);
            if (v != 0) {
                m_pc = target;
                return 10;
            }
            return 6;
        }
        case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F: {
            const std::uint16_t w = fetch16();
            write16(kPairBase[op & 7], w);
            return 6;
        }
        // ---- 80-8F: BBC/BBS R,#b,rel
        case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: case 0x85: case 0x86: case 0x87:
        case 0x88: case 0x89: case 0x8A: case 0x8B: case 0x8C: case 0x8D: case 0x8E: case 0x8F: {
            const std::uint8_t r1 = fetch8();
            const std::int8_t rel = static_cast<std::int8_t>(fetch8());
            const std::uint16_t target = static_cast<std::uint16_t>(m_pc + rel);
            const bool set = (read(r1) & (1u << (op & 7))) != 0;
            const bool take = (op < 0x88) ? !set : set;
            if (take) {
                m_pc = target;
                return 10;
            }
            return 6;
        }
        case 0x90: case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97:
        case 0x98: case 0x99: case 0x9A: case 0x9B: case 0x9C: case 0x9D: case 0x9E: case 0x9F: {
            const std::uint16_t target = fetch16();
            if (condition(op)) m_pc = target;
            return 6;
        }
        case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xA4: case 0xA5: case 0xA6: case 0xA7: {
            const std::uint8_t r = fetch8();
            write(r, static_cast<std::uint8_t>(read(r) & ~(1u << (op & 7))));
            return 4;
        }
        case 0xA8: case 0xA9: case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF: {
            const std::uint8_t r = fetch8();
            write(r, static_cast<std::uint8_t>(read(r) | (1u << (op & 7))));
            return 4;
        }
        case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7: {
            const std::uint8_t r2 = fetch8();
            write(op & 7, read(r2));
            return 4;
        }
        case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF: {
            const std::uint8_t r2 = fetch8();
            write(r2, read(op & 7));
            return 4;
        }
        case 0xC0: case 0xC1: case 0xC2: case 0xC3: case 0xC4: case 0xC5: case 0xC6: case 0xC7: {
            write(op & 7, fetch8());
            return 4;
        }
        case 0xC8: case 0xC9: case 0xCA: case 0xCB: case 0xCC: case 0xCD: case 0xCE: case 0xCF: {
            write(static_cast<std::uint16_t>(0x10 + (op & 7)), fetch8());
            return 4;
        }
        case 0xD0: case 0xD1: case 0xD2: case 0xD3: case 0xD4: case 0xD5: case 0xD6: case 0xD7:
        case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF: {
            const std::int8_t rel = static_cast<std::int8_t>(fetch8());
            if (condition(op)) {
                m_pc = static_cast<std::uint16_t>(m_pc + rel);
                return 8;
            }
            return 4;
        }
        case 0xE0: case 0xE1: case 0xE2: case 0xE3: case 0xE4: case 0xE5: case 0xE6: case 0xE7:
        case 0xE8: case 0xE9: case 0xEA: case 0xEB: case 0xEC: case 0xED: case 0xEE: case 0xEF: {
            const std::uint8_t r1 = fetch8();
            const std::uint16_t target = static_cast<std::uint16_t>(0x1000 + ((op & 0x0F) << 8) + r1);
            push8(static_cast<std::uint8_t>(m_pc));
            push8(static_cast<std::uint8_t>(m_pc >> 8));
            m_pc = target;
            return wideSp ? 12 : 9;
        }
        case 0xF0: return 2;  // STOP: clock changes are not modelled yet
        case 0xF1: m_halted = true; return 2;
        case 0xF8: {
            const std::uint8_t hi = pop8();
            const std::uint8_t lo = pop8();
            m_pc = static_cast<std::uint16_t>((hi << 8) | lo);
            return wideSp ? 10 : 8;
        }
        case 0xF9: {
            m_ps1 = pop8();
            const std::uint8_t hi = pop8();
            const std::uint8_t lo = pop8();
            m_pc = static_cast<std::uint16_t>((hi << 8) | lo);
            return wideSp ? 12 : 10;
        }
        case 0xFA: m_ps1 &= static_cast<std::uint8_t>(~kC); return 2;
        case 0xFB: m_ps1 ^= kC; return 2;
        case 0xFC: m_ps1 |= kC; return 2;
        case 0xFD: m_ps1 |= kI; return 2;
        case 0xFE: m_ps1 &= static_cast<std::uint8_t>(~kI); return 2;
        default: return 2;
    }
}

}  // namespace gamecom::fast