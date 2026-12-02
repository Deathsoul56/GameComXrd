# Compatibility

Checked on 2026-12-02 with the headless harness: BIOS start-up, a stylus tap on the BIOS menu's cartridge icon, then the game
for 1700 frames (about 22 s of console time), and with the *Skip the BIOS start-up animation* option. "Boots" means the
game's own screens appear and change. Nothing here says a game is playable end to end: that needs a person with a stylus.

A game does not start by itself: the BIOS shows its menu after the animation and the cartridge is started by touching its icon
(the *Cartridge* icon, top left). Pressing A only highlights it. The *Skip the BIOS start-up animation* option does all of
this once per game and keeps the result (see "Skipping the BIOS" in ARCHITECTURE.md).

| Game | Dump layout | Result |
|---|---|---|
| Batman & Robin | padded | boots, plays |
| CastleVania - Symphony of the Night | padded | boots, title screen |
| Centipede | padded | boots, title screen |
| Duke Nukem 3D | padded | boots, legal screen |
| Fighters Megamix | padded | boots, legal screen |
| Frogger | padded | boots, title screen |
| Game.com Internet | mixed | boots to the Internet Terminal; the modem answers (see docs/INTERNET.md) |
| Henry | chip image (2 MB) | boots, title screen |
| Indy 500 | chip image (2 MB) | boots, title screen |
| Jeopardy! | chip image (1 MB) | boots, title screen |
| Lights Out | chip image (32 KB) | boots, plays (the title and the grid) |
| Lost World, The - Jurassic Park | padded | boots, title screen |
| Monopoly | padded | boots, title screen |
| Mortal Kombat Trilogy | padded | boots, title screen |
| Quiz Wiz - Cyber Trivia | chip image (2 MB) | boots, title screen |
| Resident Evil 2 | padded | boots, title screen |
| Scrabble | padded | boots, title screen |
| Sonic Jam | padded | boots, title screen |
| Tiger Casino | unpadded (1.75 MB) | boots, title screen |
| Tiger Web Link | padded | boots, title screen |
| Wheel of Fortune | chip image (2 MB) | boots, title screen |
| Wheel of Fortune 2 | chip image (2 MB) | boots, title screen |
| Williams Arcade Classics | chip image (2 MB) | boots with the skip option (title screen); not part of the 1700-frame run |

Not games, and correctly not started: BITMAP2.BIN and BLANK.BIN (data files with no cartridge header).

## Speed

The emulation runs the translated RTL of the console cycle by cycle. On the development machine (i7-12700KF) it runs at
about 0.4x of real time (30 of the console's 75.5 frames per second), so every game plays slower than on the real console
and fast-forward cannot exceed that. See "Performance" in ARCHITECTURE.md for what was tried.
