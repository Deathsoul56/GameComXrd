// Copyright (c) 2026 GameComXrd contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Windows helper for running Verilator.
//
// Verilator's mingw-w64 build ships with the default 1 MB stack and overflows
// it while elaborating sm8521.v.  MSYS2's `ulimit -s` only applies to Cygwin
// processes, so the only reliable fix is to raise the PE stack reserve of a
// local copy of verilator_bin.exe:
//
//   stack_launcher --patch <src.exe> <dst.exe> <reserve-bytes>
//
// On POSIX the binary below simply raises RLIMIT_STACK and execs the program:
//
//   stack_launcher <program> [args...]

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t read16(const unsigned char* p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t read32(const unsigned char* p) {
    return (uint32_t)(p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24));
}

static void write64(unsigned char* p, uint64_t value) {
    for (int i = 0; i < 8; ++i) p[i] = (unsigned char)((value >> (8 * i)) & 0xFF);
}

static int patchPe(const char* source, const char* target, uint64_t reserve) {
    FILE* file = fopen(source, "rb");
    if (!file) {
        fprintf(stderr, "stack_launcher: cannot open %s\n", source);
        return 1;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return 1;
    }
    const long size = ftell(file);
    if (size < 0x40) {
        fclose(file);
        fprintf(stderr, "stack_launcher: %s is too small\n", source);
        return 1;
    }
    rewind(file);
    unsigned char* data = (unsigned char*)malloc((size_t)size);
    if (!data || fread(data, 1, (size_t)size, file) != (size_t)size) {
        fclose(file);
        free(data);
        fprintf(stderr, "stack_launcher: cannot read %s\n", source);
        return 1;
    }
    fclose(file);

    const uint32_t peOffset = read32(data + 0x3C);
    if (peOffset + 24 > (uint32_t)size ||
        memcmp(data + peOffset, "PE\0\0", 4) != 0) {
        fprintf(stderr, "stack_launcher: %s is not a PE image\n", source);
        free(data);
        return 1;
    }
    const size_t coff = peOffset + 4;
    const size_t optional = coff + 20;
    const uint16_t magic = read16(data + optional);
    // SizeOfStackReserve sits at optional-header offset 0x48 in both formats;
    // PE32+ stores it as a 64-bit field, PE32 as a 32-bit one.
    if (magic == 0x20B) {  // PE32+
        write64(data + optional + 0x48, reserve);
    } else if (magic == 0x10B) {  // PE32
        const uint32_t value = reserve > 0xFFFFFFFFu ? 0xFFFFFFFFu
                                                     : (uint32_t)reserve;
        for (int i = 0; i < 4; ++i)
            data[optional + 0x48 + i] = (unsigned char)((value >> (8 * i)) & 0xFF);
    } else {
        fprintf(stderr, "stack_launcher: unknown optional header magic %04x\n",
                magic);
        free(data);
        return 1;
    }

    FILE* out = fopen(target, "wb");
    if (!out || fwrite(data, 1, (size_t)size, out) != (size_t)size) {
        fprintf(stderr, "stack_launcher: cannot write %s\n", target);
        if (out) fclose(out);
        free(data);
        return 1;
    }
    fclose(out);
    free(data);
    return 0;
}

int main(int argc, char** argv) {
    if (argc >= 5 && strcmp(argv[1], "--patch") == 0) {
        return patchPe(argv[2], argv[3], strtoull(argv[4], NULL, 0));
    }
    fprintf(stderr, "stack_launcher: use --patch <src> <dst> <reserve>\n");
    return 2;
}

#else  // POSIX

#include <sys/resource.h>
#include <unistd.h>

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    struct rlimit limit;
    if (getrlimit(RLIMIT_STACK, &limit) == 0) {
        const rlim_t wanted = 512u * 1024u * 1024u;
        if (limit.rlim_cur != RLIM_INFINITY && limit.rlim_cur < wanted) {
            limit.rlim_cur = (limit.rlim_max == RLIM_INFINITY ||
                              limit.rlim_max >= wanted)
                                 ? wanted
                                 : limit.rlim_max;
            setrlimit(RLIMIT_STACK, &limit);
        }
    }
    execvp(argv[1], &argv[1]);
    return 127;
}

#endif
