# Internet cartridges

*Game.com Internet* and *Tiger Web Link* talk to a modem through the console's serial port. GameComXrd provides a virtual
modem, with no phone network behind it: the numbers you dial are looked up in a phone book you write, and a match opens a
TCP connection (raw bytes in both directions).

1. Options > Emulation > Internet cartridges: tick *Connect the serial port to a virtual modem*, pick the same speed the
   cartridge's *Modem Setup* shows (9600 by default), and add entries, one per line: `5551234=192.168.1.100:23`.
2. In the cartridge: *Connect To Other Service* > *Connect* > *Manual Dial* (or a saved entry), and dial the number.
   Digits and the dial modifiers (`T`, `P`, commas, dashes) are ignored; only the digits are looked up.
3. A number with no entry answers `NO CARRIER`. The original online service (Delphi) no longer exists.

Without the option ticked the cartridge reports "modem no response".

Checked: the cartridge's terminal screen sends `ATZ`, gets its echo and `OK` and shows them. Not checked: a full call
through a real server (the tests cover the modem and the socket bridge against a local server, not a cartridge's
own dialling sequence).
