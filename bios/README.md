# BIOS images

GameComXrd does not ship the Game.com BIOS.  Place a 256 KB dump of the
external BIOS here as `boot.rom`:

```
bios/boot.rom        262144 bytes
```

The internal 4 KB boot ROM is already embedded in the RTL
(`rtl/sm8521_boot_rom.v`), so `internal.bin` is not needed.

`bios/boot.rom` and any other `*.bin` / `*.rom` file in this directory are
ignored by git; only this README is tracked.
