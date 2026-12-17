# Comparison with the 1998 reference emulator

`tools/reference_compare.ps1` runs James McKay's **GAMECOM.EXE (29/12/1998)** and GameComXrd on the same cartridge and
compares their pictures pixel by pixel. It is a Windows-only, interactive test: the reference is a GUI program and the
script drives its real windows (menus, file dialogs, F4/F12, the mouse). It is not part of the headless test suite.

Nothing from the reference emulator, its kernel or a ROM is copied into the repository. The script copies what it needs
into a working directory (`build/reference`, ignored by git) together with the captures.

## Run

```powershell
cmake --build build --target gamecom-cli reference_compare
pwsh -NoProfile -File tools/reference_compare.ps1 -OldRoot E:\asdf\GameCom -Scene all
```

* `-OldRoot` contains `GAMECOM.EXE` and `Roms/`; the kernel files (`MAIN.HEX`, `MAIN0S.HEX`, `BITMAP2.BIN`) may be beside
  the executable or inside `Roms/`.
* `-Rom` chooses another cartridge (Sonic Jam by default); any layout GameComXrd accepts works.
* `-Scene logo|menu|game|all` selects what is compared.
* `-WorkDir` changes where the old emulator and the captures go.
* `-CaptureCount` / `-CaptureInterval` set how many pictures of the old emulator are taken, and how many seconds apart.
* `-KeepOldRunning` leaves the reference window open. `tools/pcx_to_png.ps1` turns a capture into a PNG to look at.

## How the comparison works

The two programs run at unrelated speeds, so a moment of one has no fixed counterpart in the other. The script therefore
photographs the old emulator every couple of seconds (F12 with `F12PCX=Single` writes a native 8-bit PCX of the 200x160
LCD) and requires every scene of ours to be found, within a tolerance, among those photographs.

1. **logo**: the Tiger copyright screen (our frames 300-580). Tolerance 0.
2. **menu**: the BIOS menu (frames 600-780); its icons wobble, so several of our frames are tried. Tolerance 0.5 %.
3. **game**: the Cartridge icon is touched in both emulators (the old one at the 1x1 size, where the picture is the screen,
   using the client origin of its window) and the game's first screens are compared (frames 1100-1500). Tolerance 0.5 %.

Shades are compared by luminance rank, because the reference writes a grey palette and GameComXrd uses its LCD colours.
The comparator is `tests/reference_compare.cpp`: it reads the old PCX and our BMP directly, so no image tool is needed.
`--crop X Y W H` restricts a check and `--diff-ppm file.ppm` writes a difference map.

The cartridge is converted to the old emulator's flat physical memory at `0x40000` (the old padded dumps are *not* loaded at
zero, which would overwrite its BIOS; power-of-two chip images are mirrored across the window like the real chip).

## Results (2026-12-17)

BIOS scenes, Sonic Jam: **logo 0.000 %** and **menu 0.000 %** different (identical pixels; the 15-20 % seen at first was just
a different animation phase).

Game scene, first game screens after touching the Cartridge icon:

| Cartridge | Layout | Result |
|---|---|---|
| Sonic Jam | padded | 0.000 % different (SEGA legal screen) |
| Resident Evil 2 | padded | 0.000 % different |
| Frogger | padded, 1 MB | 0.000 % different |
| Tiger Casino | unpadded, 1.75 MB | 0.000 % different |
| Lights Out, Henry, Jeopardy!, Indy 500, Wheel of Fortune, Williams Arcade Classics | power-of-two chip images | **inconclusive** |

For the chip images the old emulator's own kernel (`MAIN0S.HEX`, not the retail BIOS) stops on a screen that shows the
cartridge's box art twice (its 100-pixel picture drawn into the 200-pixel screen) and never reaches the game, within
the 60 s sampled, so there is nothing to compare our game screens with. Our emulator starts all of them (see
`COMPATIBILITY.md`). This is a limit of the reference, not evidence about ours either way.

This is evidence that the translated RTL and the hand-written 1998 emulator agree on what the BIOS and the first game
screens look like. It says nothing about speed, sound or later gameplay.
## CTest entry

Opt-in, because the reference is a proprietary GUI program that cannot be redistributed:

```powershell
cmake -B build -DGAMECOM_REFERENCE_ROOT=E:/asdf/GameCom
cmake --build build
ctest --test-dir build -R reference_old_emulator --output-on-failure
```
