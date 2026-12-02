# Building GameComXrd (Windows, MSYS2 CLANG64)

Packages: `mingw-w64-clang-x86_64-{clang,cmake,ninja,verilator,qt6-static,sdl3}` (Verilator >= 5.050, Qt 6.11, with Widgets, Svg and Network).

```powershell
& 'C:\msys64\msys2_shell.cmd' -defterm -no-start -clang64 -c 'cd /c/path/to/GameComXrd && cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build'
```

Options: `-DGAMECOM_BUILD_APP=OFF` (core + CLI only), `-DGAMECOM_BUILD_TESTS=OFF`, `-DGAMECOM_STATIC=OFF` (shared Qt/SDL),
`-DGAMECOM_PGO=GENERATE|USE` (profile-guided model; `tools/gamecom.profdata`), `-DGAMECOM_MODEL_FLAGS=...`.
Configure runs Verilator (about a minute); the model is only rebuilt when the translated files change.

Run: put the console's external BIOS (256 KB `external.bin`, CRC32 `E235A589` is the retail one) at `bios/boot.rom`.
Neither BIOS nor games are distributed.

Tests: `ctest --test-dir build` (driver: `core_fast`, `core_full` needs `GAMECOM_ROMS=<folder with Lights Out.bin>`;
frontend: `app_*`, run headless with `QT_QPA_PLATFORM=offscreen`).

CLI: `gamecom-cli --bios bios/boot.rom --cart game.bin --frames 900 --press 700:a --dump-frame 899:out.bmp --wav out.wav`.
