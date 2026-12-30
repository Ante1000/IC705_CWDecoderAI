# Network trial (not part of the firmware)

Solar data from hamqsl.com and a QRZ XML lookup over the radio's Wi-Fi. Settings, names and passwords are in
`IC-705/NET.TXT` on the card (example in `sdcard/`). The Wi-Fi function addresses were read from BI1BIF's
`HFE04.APP`.

`gcc -fsanitize=address,undefined test.c net.c -o t && ./t` tests the logic on a computer.

## State
- `net.c` (settings, HTTPS request, XML tags, both services): host test passes, 3000 random splits.
- ARM size: about 2.8 KB, of it `radio.c` 0.25 KB. Stack below 1 KB.
- Nothing has run on a radio. The emulator has no Wi-Fi.

## Open problems
1. QRZ needs its root certificate stored in the Wi-Fi unit's own memory. Writing it there is not done, so
   `qrz_lookup` refuses to send the password. `HFE04.APP` does it for hamqsl and has to be read further.
2. Checking a certificate needs the date in the Wi-Fi unit. Whether it is set is unknown.
3. The name lookup (DNS) blocks. It needs a thread of its own, started like the decoder's (4 KB of heap).
   Not written.
4. Not written: the thread, the hourly timer, the display, filling Name and QTH.
5. Sharing the Wi-Fi unit with Icom's remote control and time setting is untested.
6. Names with letters outside ASCII and XML entities (`&amp;`) are passed through as they come.
7. Room in the firmware: needs the `Voice TX` screen's space, or has to be a module on the card.
