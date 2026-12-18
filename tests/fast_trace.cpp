// Runs the native machine on the BIOS and prints an instruction trace in the format of `gamecom-cli --trace-cpu`, to
// compare the two while the native machine is being built.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "fast/FastMachine.h"

namespace {

std::vector<std::uint8_t> readAll(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

struct Cart {
    std::vector<std::uint8_t> data;
    std::uint32_t base = 0, mask = 0;
};

std::uint8_t cartByte(const void* ctx, std::uint32_t phys) {
    const Cart& c = *static_cast<const Cart*>(ctx);
    if (c.data.empty() || phys < c.base) return 0xFF;
    const std::uint32_t offset = (phys - c.base) & c.mask;
    return offset < c.data.size() ? c.data[offset] : 0xFF;
}

}  // namespace

int main(int argc, char** argv) {
    std::string bios = "bios/boot.rom", cartPath;
    long count = 1000;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--bios") && i + 1 < argc) bios = argv[++i];
        else if (!std::strcmp(argv[i], "--cart") && i + 1 < argc) cartPath = argv[++i];
        else if (!std::strcmp(argv[i], "--count") && i + 1 < argc) count = std::atol(argv[++i]);
    }
    const auto biosData = readAll(bios);
    if (biosData.size() != gamecom::fast::Machine::kBiosSize) {
        std::fprintf(stderr, "bad BIOS %s\n", bios.c_str());
        return 1;
    }
    Cart cart;
    if (!cartPath.empty()) cart.data = readAll(cartPath);
    std::uint32_t pow2 = 1;
    while (pow2 < cart.data.size()) pow2 *= 2;
    cart.mask = pow2 - 1;
    const bool chip = !cart.data.empty() && (cart.data.size() & (cart.data.size() - 1)) == 0;
    cart.base = chip ? 0 : 0x40000;
    if (cart.data.size() > 0x4000E && std::memcmp(cart.data.data() + 0x40005, "TigerDMGC", 9) == 0) cart.base = 0;
    std::vector<std::uint8_t> nvram(8192, 0);

    gamecom::fast::Machine machine;
    machine.setRoms({biosData.data(), cartByte, &cart, nvram.data()});
    machine.reset();
    long traced = 0;
    std::uint64_t first = 0;
    machine.setTrace([&](const gamecom::fast::Machine::Trace& t) {
        if (traced >= count) return;
        if (traced == 0) first = t.beat;
        ++traced;
        std::printf("%llu %04X %02X %02X %02X %04X", static_cast<unsigned long long>(t.beat - first), t.pc, t.opcode, t.ps0, t.ps1, t.sp);
        for (int i = 0; i < 16; ++i) std::printf(" %02X", t.regs[i]);
        std::printf(" %02X\n", t.next);
    });
    while (traced < count && !machine.halted()) machine.run(64);
    return 0;
}
