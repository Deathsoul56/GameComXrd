# Native machine ("fast core")

Goal: a machine that runs a Game.com game at several times real time, so that fast-forward works. The Verilated RTL
(`gamecom_core`) runs at 0.2-0.4x on a fast PC and cannot be made much quicker without changing what it is, so this is a
second implementation of the console, written as an instruction interpreter with per-instruction cycle counts, kept
honest by comparing it with the RTL. The RTL stays as the reference and the exact mode.

## Sources

* CPU instruction set, flag behaviour and (most) cycle counts: the MAME `sm8500` core (`sm8500.cpp`, `sm85ops.h`,
  BSD-3-Clause, Wilbert Pol). The RTL's own timing tables were tuned against MAME's, which is why they mostly agree.
* Memory map, SFRs and peripherals: the RTL (`rtl/sm8521.v`, `sm8521_timers.v`, `sm8521_sound.v`, `gamecom_video.v` ...).

## Method: lockstep traces

`gamecom-cli --trace-cpu FILE N` writes the first N instructions the RTL executes (beat, PC, opcode, PS0, PS1, SP and the
16 visible registers). `build/tests/fast_trace` writes the same for the native machine and `tools/compare_traces.ps1`
compares them, stopping at the first state difference and (with `-Timing`) listing the instructions whose duration differs.

```powershell
gamecom-cli --bios bios/boot.rom --fixed-rtc --frames 40 --trace-cpu rtl.txt 400000 --quiet
fast_trace --count 400000 > fast.txt
pwsh tools/compare_traces.ps1 -Rtl rtl.txt -Fast fast.txt -Timing
```

## Status

| Piece | State |
|---|---|
| CPU, all opcodes, memory map (internal ROM stub, SFR, IRAM, MMU windows, VRAM write-only, NVRAM, FFxx) | done; identical state to the RTL for the first 18 433 BIOS instructions |
| Instruction timing | matches the RTL except: `STOP` (RTL waits ~16 k beats for the oscillator), narrow-SP stack timings not checked, interrupt entry not modelled |
| Interrupts, timers (`sm8521_timers.v`), watchdog, RTC mirror at IRAM 0124-0129 | not yet (the BIOS stops at the first `HALT`) |
| LCDC, DMA blitter, VRAM scan-out / frame rendering | not yet |
| Sound (`sm8521_sound.v`), ports / keys / touch, UART | not yet |
| Savestates, NVRAM, frontend selection | not yet |

## Known RTL timing found by the traces

* `MOV R,(RR)+` / `MOV (RR)+,R` take 8 beats, the absolute `@ww` forms of the 0x30-0x39 family 11 and the indexed ones 15
  (MAME has these two the other way round).
* `PUSH R` and `POP R` take 10 beats and `CALL ad16` 13, with the 16-bit stack pointer the BIOS uses.
