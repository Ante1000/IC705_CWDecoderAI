# Network code

Notes on `src/net.c` (solar data, MUF and QRZ over Wi-Fi). Settings, names and passwords are in
`IC-705/NET.TXT` on the card (example in `sdcard/`). The Wi-Fi function addresses were read from BI1BIF's
`HFE04.APP`.

`gcc -fsanitize=address,undefined -Isrc net/test.c src/net.c -o t && ./t` (from the top folder) tests the logic on a computer.

## State
- `src/net.c` (settings, HTTPS request, XML tags, both services): host test passes, 3000 random splits.
- In the firmware (`src/netui.c`, `src/radio.c`): a thread per job, run in the emulator against a pretend Wi-Fi unit and server.
- Nothing has run on a radio.

## Open
1. Whether the Wi-Fi function addresses and the certificate handling are right: only a radio can tell.
2. A certificate for QRZ stored in the Wi-Fi unit is not written by this firmware.
3. Sharing the Wi-Fi unit with Icom's remote control and time setting is untested.
4. Letters outside ASCII in names are dropped; XML entities are passed through as they come.
