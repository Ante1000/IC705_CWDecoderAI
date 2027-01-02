#     IC705_CWDecoderAI
Custom firmware for Icom IC-705 including CW decoder and transmitter - private repo.
The Icom firmware is copyrighted. You can only download my changes (patches) in order to improve the original firmware.
## DISCLAIMER
These patches are provided for personal, non-commercial use only. I am not affiliated with, endorsed by, or the owner of the original firmware or hardware.
THE PATCHES AND ANY RESULTING MODIFIED FIRMWARE ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND. USE ENTIRELY AT YOUR OWN RISK. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DAMAGES, INCLUDING BUT NOT LIMITED TO BRICKED DEVICES, HARDWARE FAILURE, DATA LOSS, OR VOIDED WARRANTIES.


## NEW FEATURES ADDED BY MY PATCHES:

The IC-705 gets a CW decoder that reads the contact for you: it fills in call sign, name, QTH and reports, corrects the text while it arrives, and answers with a touch. Current version: **CWL6.8.8t11** (a test version) for the **E140** radios (Europe/USA), built on Icom firmware **1.40**. It does not fit the Japanese version (J140).

![Band page with the 60 m tile, and the CW decoder](docs/screens.png)

*Pictures from an emulator.*

### Next version (source only, no patch yet)
Tested in an emulator, not yet on a radio:

- **Medium band, 500 to 900 Hz,** for the decoder: hold the audio spectrum for 1 s, and again for the usual band.
- **`FIL` follows the width:** usual `FIL1`, medium `FIL2`, `Narrow` `FIL3`.
- **`SD LOG`:** the received text on the card, raw and corrected.
- **`MULTI` held** no longer stops at `kHz`.

### New in CWL6.8.8t11
Tested in a simulator and an emulator, not yet on a radio; keep a version you trust in the other slot. Against `t10` only the correction of the received text (`AIF+AC`) has changed:

- **Nothing received is dropped** by the second reading any more, except noise: it corrects. A word still arriving is not touched until it is complete. Letters that vanish from the screen at usual signals: 2 to 4 % instead of 4 to 6 %. In 384 simulated contacts not used for tuning, call signs shown right and then split or changed: 19 instead of 28 (`HIGH`), 17 instead of 30 (`MID`), 10 instead of 34 (`LOW`), of some 2,600; right words and right call signs are 0.3 to 1.8 points more. The price: on very weak signals `MID` and `LOW` show more junk (some 45 % of the words instead of 31 %); `HIGH` stays cleaner.
- **A call sign received before is protected:** neither the lists nor the second reading change it any more, and its pieces are joined. A new one is no longer cut by a word of the lists (`E73T DX`) where the pause is even.
- **The correction runs in the background** with a lower priority. Live letters, display and touch go first.

The files on the card are the same as for `t10`.

### New in CWL6.8.8t10
Against `t9`:

- **Second reading:** the threshold follows fast fading, static is limited, and a heavy hand (long dots) is read. The pause between words is fitted to the sender. The word lists overrule less of what was heard. [Measured](#rules-that-protect-text-already-read): 93 % of the words right instead of 71 % in `t9`, in simulated signals.
- **Call signs** shown right hardly ever change any more; a dot lost in a fade comes back (`SP6MQO`, not `I6MQO`).
- **Fields:** unusual calls behind `DE`, `CQ` or `TEST`, fewer wrong names, `FQ` before a call becomes `CQ`; more names in `NAMES.TXT` (copy the new file to the card).
- **`TX` of the `FUNCTION` screen** ends with `EXIT` or a push of `MULTI` too.
- **Temperature** reads one degree higher.

### Decoder screen
- For the first 4 s after power on the backlight is at 25 % at most; then your brightness setting applies.
- In the other modes `MENU` has a tile with the picture of Icom's `DECODE` in the place of `VOICE`: it switches to `CW` and opens this screen.
- `MENU > KEYER` opens this screen: it takes the place of Icom's `KEYER` screen. Icom's keyer settings (`CW-KEY SET`: paddle, key type, side tone ...) open from page `< 3 >`.
- Opens by itself in CW: at power-on, on entering CW, after a band change and on leaving the menu. `EXIT` closes it until the next band or mode change. Can be switched off on page `< 3 >`.
- **The decoder listens to the receiver's intermediate frequency** (12 kHz), with its own band of 250 to 1250 Hz (medium: 500 to 900 Hz, see [BW key](#bw-key)). The radio's filters (`FIL1`-`FIL3`, passband tuning), `NR`, `NB` and the notch do not change what it reads; `RF GAIN`, `P.AMP` and `ATT` do. What you hear is not affected.
- One line shows **call sign, name, QTH, report received (green), report sent (orange)** and the speed, for example `20 wpm`. Speed and threshold always adjust themselves.
- Text appears at once. A word is then read once more and stays as it is. Call signs are orange, your own transmission has its own colour and line.
- **Prosigns** (signs sent without letter gaps) are shown as two **yellow** letters: `AR`, `KN`, `SK`, `AS`, `SN`, `KA`, `BK`. `BT` is a yellow `=`. `~` is left for signs that are nothing known. In `AIF` a prosign must stand apart: with a pause shorter than 3 dots before or behind it, it is shown as the two letters it is made of (`CARL`, not `C` `AR` `L`).
- Small audio waterfall (four pictures a second, which leaves the processor time to the text); touch it to set the filter there (in `Narrow` the touch ends `Narrow`).
- Tuning more than ±100 Hz clears the fields and starts a new line. So does a pause after `SK` or `73`, for the line only.
- The bottom row: `< 1 >` (next page), `QRZ`, the correction level, `MEM1` and `BW`.
- While a menu or window of the radio is open over the decoder, the decoder takes no touch. Beside the small boxes at the sides (`RF GAIN`/`SQL`, `MULTI`) it keeps working.

### RX window
| Touch | What it does |
|---|---|
| short | **HOLD:** the text stands still and an orange frame shows around the RX window. Touch again to go on; what was received meanwhile appears |
| on a word, kept for 0.3 s | puts the word into the call sign field |
| kept for 1 s, anywhere | **CLR:** clears the text and the fields |

### Correction levels
The third key of the bottom row steps through:

| Key | What it does |
|---|---|
| `NO AI` | plain decoder text, fields stay empty |
| `AIF` | corrects the spacing and fills the fields; letters are not changed |
| `AIF+AC` | two readings: the first shows the text at once, the second replaces it a moment later. Fields and log come from the second |

The level is kept on the SD card and is still set after power-off.

The **second reading** goes back over the last seconds of sound. It finds the exact pitch, fits its filter to the speed of the station and lets the threshold follow the fading: the tone's level is its recent peak, which falls with a time of 0.5 s. Static is limited before that (no 5 ms sample stays stronger than nine of ten in the piece are), and when the short marks come out clearly longer than the gaps inside a letter (a heavy hand), the piece is read once more with a higher threshold. The pause that ends a word is fitted to the sender: normally 5 dots, up to 9 for one that sends its letters far apart (learned from the last 16 pauses, forgotten with the next station). The steadier the sending, the less the word lists may cut or join words against the pauses heard (`NIKOLAOS`, not `NIKOLA OS`; `R R`, not `RR`). Dots, dashes and pauses then go to a small statistical reader with word lists. Where it finds only noise, the characters of the first reading disappear. It works with the `Auto` and `CW PITCH` widths and in `Narrow`, not with `Wide`. All of it runs in the radio.

In simulated difficult signals (weak, fading, uneven keying) the share of correctly read words was 70 % with the first reading and correction (`AIF`), and 93 % with both readings (`AIF+AC`). On the air it can be lower. **Check the call sign before you answer.**

The **first reading** listens through a window of 30 ms. For a weak signal of up to about 26 WPM the window is 50 ms long, which lets less noise through. In simulated signals this raised the share of correct words in `AIF` from 54 % to 63 % for weak and fading ones; strong and fast ones are read as with the short window.

**What was read right stays.** A word is read a second time as soon as the first reading has given all its letters, and then it is final. Of several words read together, the last is read once more with the next one. How this works in detail: [below](#rules-that-protect-text-already-read).

**Short words are not made up.** In `AI CORR` `HIGH` and `MID` a word of the lists with up to three letters (`DE`, `UR`, `TU`) is taken when it was heard exactly so; no letter is changed to make one, because chance clusters would do that all the time. Reports and numbers (`599`, `5NN`, `73`) are exempt.

**A lost dot comes back.** In a fade the second reading may miss a dot that the first one heard, and `S` turns into `I`. Such a dot is taken over from the first reading.

**Noise stays out of the text.** What only the second reading hears is shown when it holds at least two letters other than `E`, `T`, `I` (`CQ`, `DE`, `TU`, `BK`, `K` and `73` always), and no dictionary words are made out of a run of very short letters. In `AIF+AC`, `FQ` or `EQ` before a call, `CQ`, `DE` or `TEST` is shown as `CQ`, also several in a row (`FQ FQ FQ DE`); the change comes when the word behind it has arrived.

**Calls that run together** are separated: `E70NE70NK` gives `E70N`, and `S58MUPSEK` gives `S58MU` if that call has just been read or stands behind `DE` or `CQ`.

**A word touched in the RX window for 0.3 s** becomes the call sign. Only letters, digits and `/` are taken; signs such as `~` for an unread letter and prosigns are left out. It counts more than what the decoder finds by itself and stays until the fields are cleared (`CQ`, tuning more than 100 Hz, a new contact).

### Filling in the fields
- **Call sign:** at once after `DE` or with `/P` and the like; unusual ones such as `D4C`, `K1A`, `T2AA` or `3DA0AA` only behind `DE`, `CQ` or `TEST`, or by a touch of the word (a new caller who sends `DE` and the call twice takes the place of the one before); otherwise (after `CQ`, `TEST`, `DX`, `QRZ`) when it has been heard twice. A single copy that differs in one letter from a call heard three times is ignored the first time. Portable calls such as `EA/F6ABC`, `SP9ABC/P`, `EA/F6ABC/P` (up to 12 characters). `/P`, `/M`, `/MM`, `/AM`, `/A` and `/QRP` make the radio look for the call right before the slash, even when it was sent in pieces.
- **Name:** after `NAME` or `OP`. The name behind `TNX`, `GM`, `DR` and the like is that of the station addressed, so it is not taken. A word of the QSO language or another English word (`OP IS STILL HERE`) is a name only when sent twice, unless it is listed in `NAMES.TXT` (`MIKE` is left out there: it is the microphone). Until a name is known the field shows `OM` in grey.
- **QTH:** place or locator; until then the country from the prefix, in grey. Places that begin with a short word (`ST MALO`, `LA ROCHELLE`) are read whole. A locator counts after `LOC`, `GRID`, `QRA` or `QTH`, or when sent twice.
- **Report received:** `599`, `5NN`, `57N`, `5 N N`, `5NN5NN` ..., after `RST`, `UR` or `RPRT`, or on its own as in `5NN TU`; shown in figures. A report that nothing announces is taken at once when it is `599`, any other (`559`) only when sent twice, because noise makes them.
- **Report sent:** from the S-meter, averaged while the station is being received, and corrected for a reduced RF gain (see [below](#main-screen)). The `RST` button sends `599` if there is no value yet. Page `< 3 >` shows the S-meter smoothed, so the figure can be read.
- **Typed by you:** a short touch of the call sign, name or QTH field opens it for editing. What you type stays; the decoder does not overwrite it.
- **Regular stations:** name and QTH from your own list on the card.

### Sending
**Hold a button or a field for 0.4 s** to send its text once; touch again to stop. BK-IN decides, as usual, whether the radio transmits or only the sidetone is heard. A **short touch** opens the text in a small window with the keyboard under it, to change it on the radio.

| Button | Sends, as in the sample file | In `BUTTONS.TXT` |
|---|---|---|
| call sign field | `SP9ABC DE MYCALL MYCALL PSE K` | `CALL` |
| name field | `R TNX PETER K` (no name: `R TNX OM K`) | `NAME` |
| QTH field | `R QTH LYON K` (empty field: nothing) | `QTH` |
| `CQ` | `CQ CQ DE MYCALL MYCALL K` (also clears the fields) | tile 1 |
| `RST` | `SP9ABC DE MYCALL UR 579 579 K` | tile 2 |
| `INFO` | `NAME ... QTH ... K` (nothing until your name or QTH is entered) | tile 3 |
| `73` | `SP9ABC DE MYCALL TU 73 SK` | tile 4 |

**The key under the buttons** goes through three pages: `MEM1` (the ones above), `MEM2` and `MEM3`. They always start with `MEM1`. The four names of a page are written in one size, smaller if one of them is long (up to 5 characters). In the sample file:

| `MEM2` | Sends |
|---|---|
| `AGN?` | `PSE AGN AGN K` |
| `QRZ?` | `QRZ? DE MYCALL K` |
| `QSL` | `SP9ABC DE MYCALL R R QSL TNX K` |
| `RIG` | `RIG IC705 K` |

| `MEM3` | Sends |
|---|---|
| `TU` | `SP9ABC DE MYCALL TU 73 E E` |
| `NAME?` | `SP9ABC DE MYCALL PSE NAME? KN` |
| `QTH?` | `SP9ABC DE MYCALL PSE QTH? KN` |
| `QRL?` | `QRL? DE MYCALL` |

**All names and texts are on the card**, in `IC-705/CWDICT/BUTTONS.TXT`; the program holds none. One `NAME=TEXT` in each line; you can edit the texts there or on the radio, the names there.

- `CALL=`, `NAME=` and `QTH=` are the three buttons of the line above the RX window. Their names are fixed.
- Every other line is the next tile: 1-4 are `MEM1`, 5-8 `MEM2`, 9-12 `MEM3`. A tile without a name (`=TEXT`, or no line) shows its number, 1 to 12.
- **Tile 1 starts a new contact** (it clears the fields) and **tile 4 ends it** (the question to save it to the log), whatever their names are.
- **Without the file or without a card** the tiles show their numbers and nothing is sent. A text typed on the radio writes the file.

In a text these signs are replaced:

| Sign | Is replaced by |
|---|---|
| `*` `&` `!` | the station's call sign, name (`OM` if unknown), QTH |
| `@` `$` `%` | your call sign, name, QTH |
| `#` | the report sent |

**`SEND SPEED`** on page `< 3 >`: `KEY SPEED` as set on the radio, or `AS RECEIVED`: the buttons then send at the speed of the station (8-40 WPM; `CQ` always at `KEY SPEED`). The radio's own `KEY SPEED` setting is not changed.

**`RX SPEED MIN`** and **`RX SPEED MAX`** on page `< 3 >`: `Auto`, or limits (10-25 and 20-40 WPM) for the speed that the decoder accepts, with 10 % to spare. A station outside the limits is not read. While a limit is set, the speed in the strip is orange.

**Noise is rejected by itself** in `AIF` and `AIF+AC`: text made of noise (`ME E E T T A EE TE T M`) is hidden, and there is nothing to set. The decoder counts how much of what the **first reading** hears is junk, over about 20 s, and every 5 s moves its threshold one step of three: up above 18 %, down below 10 %. A higher step asks for a cleaner rhythm of the dots and dashes, and above the lowest step any run of three or more such letters that holds no word of the lists is hidden too. The first reading does not depend on the threshold, so a high one cannot hide the junk that would lower it.

**The rhythm is judged word by word.** A word that is badly out of rhythm is dropped even if the rest is good, and a word with a clean rhythm is kept even if the piece around it has none.

**`E E` after `K` or `TU`** is a farewell and stays: where the first reading hears it, a word apart, the text ends with just `E E`, however the second reading read it.

**In pauses** the second reading may see letters in noise. A word of `E`, `T`, `I`, `S`, `A`, `N`, `M` in which the first reading has not found a single letter is dropped, and so are such letters stuck to the `K` or `TU` at the end of an over (`PSE KEEE` becomes `PSE K`). This holds at every step.

MYCALL comes from `SET > My Station`; while it is missing, a sending touch opens page `< 3 >`. Your own name and QTH are entered on page `< 3 >` (press key `< 1 >` twice) with a QWERTY keyboard.

### BW key
In `Auto` the decoder looks for the tone of the station, then follows it in steps of 10 Hz. Pauses do not move the cursor; it goes to another station only if that one is clearly stronger, or after 10 s without the first. Once a call has been read `Lock` is shown: the cursor stays with the tone of that station, and noise and a stronger station beside it are ignored. It has no time limit, because the station may send again.

**The partner of that station** often sends 50 to 120 Hz beside it. With `Lock` on it is read as well: when the station has been silent for 0.4 s and a tone begins within 120 Hz that was not there while it was sending, the cursor goes to it, and back at once when the station sends again, or after 10 s of silence. The second reading starts anew at each change, from the end of the last signal, so the first letter is not lost. Its signal does not enter the averaged S-meter value. A stranger who sends all the time that close can still get letters into the text.

The lock ends, and `Auto` is shown again, as soon as the VFO is turned, with `CQ` and when the width is changed with `BW`. After a turn of the VFO it returns when the call has been read once more.

- **Short:** `Auto` or a fixed narrow filter. The fixed filter **freezes the frequency that `Auto` is on** and shows it in Hz; if `Auto` has no tone yet, it uses your `CW PITCH`. After a turn of the VFO by more than 100 Hz, or a touch of the spectrum scope, it is `Auto` again.
- **Held 0.5 s: `Narrow`:** the decoder's own filter, about 200 Hz wide, listens at `CW PITCH`, and the VFO is retuned so that the station sits exactly there. From a fixed filter only the station under the cursor is taken (within 50 Hz); with none there the filter listens at the cursor's own tone, never at a neighbour's. Touching `BW` or leaving the decoder returns to the previous width; touching the audio waterfall returns to `Auto`.
- **Held on (1.5 s), or held again while in `Narrow`: `Wide`,** with no filter in the decoder. When you keep holding from the start, the VFO goes back to where it was before `Narrow` retuned it. A short touch returns to `Auto`.
- **The audio spectrum held for 1 s: the medium band,** 500 to 900 Hz instead of 250 to 1250 Hz; held again, back. `Auto`, `Lock`, `Wide` and a fixed tone work in it as usual. A short touch sets the fixed filter to that tone, when the finger is lifted. In `Narrow` holding does the same as a short touch. `CALL/DR` held opens the decoder with the usual band.
- **The radio's own filter goes with it,** for your ear: usual band `FIL1`, medium `FIL2`, `Narrow` `FIL3`. It is set when the width changes and after a change of band; in between you can choose another one by hand.

### Front keys

| Key | Short | Held |
|---|---|---|
| `MPAD` | band up, 1.8-50 MHz | writes to the memo pad (as before) |
| `SCAN` | band down, 1.8-50 MHz | the `Edge` in use is copied to `P00`, then the scan menu |
| `SPEECH/LOCK` | tuning step (the `▼` of the kHz digits) on or off | dial lock (as before) |
| `CALL/DR` | next of the three band stacking registers | the decoder on or off. On: CW mode with `FIL1`, small spectrum scope above it in `FIX` mode with `EDGE 1` (`EDGE 4` on 60 m), `Auto` width |

Holding `CALL/DR` replaces a full-screen scope by the small one and switches the small one on if there was none.

In memory mode, in DR, while scanning and while transmitting `MPAD`, `SCAN` and `CALL/DR` work as Icom made them. `SPEECH` speaks only in DR and while the dial is locked.

A **short touch of the frequency digits** does not switch the tuning step, so it cannot happen by accident. Holding the kHz digits still opens the list of steps, holding the Hz digits still selects 1 Hz. In the build this is `TOUCH_TS` in [`build/build.py`](build/build.py).

### Main screen
- `RIT` and its value are red while RIT is on, `⊿TX` and its value yellow.
- While receiving the corner shows a green `RX`. Outside the amateur bands its frame is dotted. While the squelch is closed the same sign is darker (40 %). Transmitting shows Icom's filled red `TX`.
- The places of the indicators above the frequency are keys, also with the decoder open and also while the indicator is off:

| Touch | Short | Held |
|---|---|---|
| `P.AMP` | off, `P.AMP1`, `P.AMP2` | `ATT`; a short touch switches it off |
| `NB` | on or off | NB settings |
| `NR` | on or off | NR settings |
| `AGC` | next AGC setting | AGC menu |
| `AN` | automatic notch on or off | - |
| `MN` (in CW and RTTY, in the place of `AN`) | manual notch on or off | its settings window |
| `VFO A` / `VFO B` at the top right | the other VFO | Icom's `VFO/MEMORY` menu, while the decoder is closed (`EXIT`) |
| the clock | - | clock menu |

How long to hold is as Icom set it, somewhat longer for `NB`, `NR` and `AGC` than for `P.AMP`. The areas of `P.AMP`, `NB` and `NR` reach a third higher than the indicators; above `AGC` is the clock. With the wide spectrum scope, where the frequency stands in this place, these keys do nothing.

- `P.AMP`, `NB`, `NR` and `AN`/`MN` stand in dark grey while they are off, so that you see where to touch; while on they are brighter than Icom draws them, as are `AGC`, `BKIN`/`F-BKIN`, `VOX`, `TONE` and `BK`.
- `VFO A` / `VFO B` are green. In memory mode a touch of this place does nothing; holding it opens the menu. No memory group and number are shown in VFO mode.
- **Light sensor** right of the `TX`/`RX` sign, in bright orange: the square root of the reading of the light sensor on the display board, rounded, 0 (dark) to 32. Refreshed every second or so while receiving. The brightness of the screen is not changed by it.
- **The colon of the clock blinks**, about a second on and a second off, in step with `SCAN`.
- **The squelch closes only after 1000 ms without a signal**, in every mode, so that it does not click with the keying. A turned dial ends that at once.
- **Temperature of the power amplifier** left of the battery symbol, for example `29°`. The degrees are one straight line, reading/4 + 6, compared with a reference thermometer. Far above that it may read high: treat it as a guide. The colour follows Icom's `TEMP` bar, not the number: green where the bar is blue, orange where it is plain, red where it is underlined. Not shown while Icom's own signs stand in this place.
- **RF gain is remembered for each amateur band** (160 m to 70 cm) and comes back when you change to that band. It is kept on the SD card; without a card until power-off.
- **`MULTI` held** goes round: `NR LEV` → `NB LEV` → `FIL` → `SQL` → `NR LEV`. The step `kHz` is switched off (`KNOB_KHZ` in `src/bands.h`). The signs at the top right are grey. With `NR LEV`, `NB LEV` or `SQL` the knob changes that level (`NB` and `SQL` 0 to 100), and while it turns, an orange sign shows the value alone. **When a scan starts, the knob goes to `SQL` by itself** and stays there afterwards. The `RF/SQL` ring of the radio takes over again as soon as it is moved. Icom's manual notch cannot be on the knob: its place is `FIL`. What the knob turns is kept on the SD card and is there again after power-off. **A turn switches `NR` or `NB` on; turned down to 0 it is switched off.** With `FIL` it goes through `FIL1`, `FIL2`, `FIL3`. While `RIT` or `∆TX` is on, holding clears the offset, as before.
- **`SIDE TONE`** is the fourth place of the knob menu in CW (push `MULTI`): Icom's `Side Tone Level`, the same as in `KEYER > EDIT/SET > CW-KEY SET`. The buttons of the decoder use it too.
- **Supply voltage**, for example `8.2V`, right of the battery symbol, as Icom's `Vd` meter measures it. Green; orange below 7 V, when the battery symbol is red or empty, or the radio is about to switch off for lack of voltage. It is not shown while `USB COM`, `T1`-`T8` or `M1`-`M8` stands in this place.
- **External power and a full battery:** a yellow lightning stands in the place of the battery symbol, which Icom leaves empty then.
- **Band stacking register:** a yellow `1`, `2` or `3` at the right edge of the mode box says which register of the band is in use. Not in memory mode.
- **Modes of the registers**, on the amateur bands (1.8-50 MHz, 60 m, 144 and 430 MHz): register 1 holds `CW` or `CW-R`, register 3 `LSB` or `USB` without `DATA`, register 2 is free. Another mode, chosen by hand or by a computer, is put back. Holding `CALL/DR` or `DV` in register 3 goes to register 1 for CW. `GENE`, `AIR` and `WFM` are left alone.
- **RF gain below 100 %** is shown in bright orange beside the S-meter in place of Icom's `RFG`, for example `RF 80%`. At 100 % the place is empty.
- **AF gain** above it, in green, where Icom shows `SPLIT` or `DUP`, for example `AF 20%`, from 0 to 99 (full shows 99). While `SPLIT` or `DUP` is shown, theirs is the place. In the view with the large S-meter the place is higher up than the RF gain.
- **The S-meter is corrected for the RF gain**, on the screen and in the report sent. It follows measurements on one radio: a signal of S9 at 100 % reads S1 at 50 %, one of S9+20 dB reads S1 at 30 %. That is about 1 dB for each percent. What falls below the reduced sensitivity stays S0. The squelch works as before.
- **`HI SWR!`** in red while transmitting with an SWR of 4 or more, as Icom's own SWR meter measures it. With the small S-meter it stands right above the meter (in place of `COMP`), with the large one right behind the bar. It needs three readings in a row and goes out 1.5 s after the last one, so it does not flicker between the letters. On the call sign screens of D-STAR (`DR`) with the small S-meter there is no room for it.
- **`ALC!`** in red while transmitting with an ALC above the ALC zone of Icom's own meter, by the same rules as `HI SWR!` and behind it. With both at once: `HI SWR! ALC!` with the large S-meter, `SWR ALC` with the small one. On 144 and 430 MHz the small S-meter's place is narrower, and the letters are smaller; beside `F-BKIN` there, both at once read `SWR A`. On the call sign screens of D-STAR (`DR`) there is room for one only: `HI SWR!`.
- **A touch of the spectrum scope or its waterfall tunes there at once**, without Icom's magnifying window. The frequency is rounded to 10 Hz, 100 Hz from a span of ±50 kHz, 1 kHz from ±500 kHz. In the build this is `SCOPE_ZOOM` in [`src/gain.c`](src/gain.c).

### TX key
**`FUNCTION`, page 2, the field `TX`:** a touch puts the radio on the air with its present settings, as CI-V command `1C 00` does; the radio leaves the menu by itself. Open `FUNCTION` again (it opens on page 2), where the field reads `TX ON` in red, and touch it to go back to receive. **`EXIT` or a push of `MULTI` ends it too**; while it is on, those two keys do nothing else (the decoder stays open and no `MULTI` menu comes up; an open `FUNCTION` menu closes). **After 10 minutes it ends by itself.** In CW the radio is in transmit but sends a carrier only while keyed.

### Faster tuning
`MENU > SET > Function > MAIN DIAL Auto TS` makes the step larger while the dial is turned fast, and has a fourth value, **`Highest`**. The speed is measured anew every 60 ms, so it reacts at once. Fast is from 100 dial steps a second, very fast from 220.

| Tuning step 10 Hz | Slow | Fast | Very fast |
|---|---|---|---|
| `Low` | 10 Hz | 20 Hz | 20 Hz |
| `High` | 10 Hz | 20 Hz | 50 Hz |
| `Highest` | 10 Hz | 50 Hz | 50 Hz |

With a tuning step of 1 Hz all values are a tenth of these.

### 60 m band
- Tile `5.35` on the band page with three registers of its own: 5.352 CW, 5.357 USB, 5.360 USB. Changes to them last until power-off.
- Transmitting is enabled for **5351.5-5366.5 kHz** only, in the European band settings.
- The spectrum scope uses `EDGE 4` of the range 2-6 MHz on 60 m. When you leave the band, that range returns to the `EDGE` you last used on 80 m. The edges matter in `FIX` mode; the scope is not switched to it.
- Not measured on a real radio: make the first test into a dummy load at low power, check power and SWR, and **follow the rules and power limit of your country**.

### Received text on the SD card
**`SD LOG`** on page `< 3 >`, the last line: `ON` writes the received text to `IC-705/RX_HHMMSS.txt`, one file for each time the radio is switched on.

```
A: SP0XYZ DE F5VTS UR RST 579 NAME PETER K
B: SP0XYZ DE F5VTS UR RST 579 (579) NAME PETER (PETER) K
TX: F5VTS DE SP0XYZ R R
```

`A:` are the letters as first received, `B:` the same stretch as the RX window finally showed it, with the correction (`AIF` or `AIF+AC`) and the `AI CORR` level in use. In brackets: a value that went into a field. With `NO AI` there is only `A:`. Text is written once it can no longer change, after about 6 s of silence, when the decoder is closed or when `SD LOG` is switched off. A thread of its own with a low priority writes it, so a slow card does not hold up reception. Without a card about 1000 characters wait.

### Contact log on the SD card
Finished contacts go to `IC-705/CWLOG.ADI`, an ADIF file for logging programs: frequency, call, mode, name, date and time of beginning and end (UTC), QTH, reports, locator, band and your own call. Header, field names and their order are those of **fldigi**, which can open the file or add it to its own log (logbook window, `ADIF > Merge...`).

- **By itself:** when your `73` button has been sent to the end, or when a station you have answered sends `73` (as in `73 TU E E`) and falls silent. Contacts you only listen to are not saved.
- **`SAVE`** on the strip: saves at any time. Grey: no call sign yet; green: saved. Each contact is saved once.
- The times are those of the radio's clock, which runs in UTC (see below). Without a card up to two contacts wait until one is inserted, but not beyond power-off.

![List of contacts and a whole record](docs/log.png)

**Page `< 2 >` is the log browser**, newest contact first. Touch a line or use `UP`/`DOWN`.

| Key | In the list | In a record |
|---|---|---|
| `EDIT` | shows the whole record | opens the keyboard for the marked field |
| `DELETE` | marks the contact red and asks: `CANCEL` or `DELETE` | the same |
| `UP` / `DOWN` | previous / next contact, further ones are read from the card | previous / next field |
| first key | next page | `BACK` to the list |

- **`FIND`** at the top right: type a call or a part of it, and the list shows only these contacts, also `DL/SP9ABC/P` for `SP9ABC`. `UP`/`DOWN` go on through them. Touch the key again for all contacts.
- Before the first change since power-on the log is copied to `IC-705/CWLOG_old.txt`. The copy of the last time is replaced.
- Changing the frequency also sets the band. Dates have 8 digits, times 4 or 6; other input is not accepted.
- Changes are written into the file at once. Fields the browser does not show, for example from another program, are kept.
- Deleted contacts leave blanks in the file, which logging programs skip.

**Stations worked before:** when a call is read that is in the log, name and QTH come from its last contact that has them. What the station sends now, and `STATIONS.TXT`, go first.

### Date and time from GPS
Icom's `GPS Time Correct` is also in `MENU > GPS > GPS Set`. With `Auto` the radio compares its clock with GPS whenever GPS is on and receiving, and sets date and time when they differ by 0.9 s or more (Icom: 1.5 to 3 s). With `OFF` nothing below happens.

With `Auto` the radio also looks after the clock by itself, once each time it is switched on:

1. After 30 s it checks when the clock was last set from GPS. If that was less than 12 h ago, it does nothing.
2. Otherwise it turns GPS on, if it is not on already, and waits until date and time have been set or found right.
3. A green `TIME SET` then stands in place of the clock for 15 s, and GPS is turned off as soon as the clock is right, unless you had turned it on yourself.
4. If the clock cannot be set within 10 minutes, GPS is turned off and there is no other attempt until the radio is switched on again.

**A green dot behind the minutes** (`19:38.`) means that the clock was set from GPS, or found right, less than 12 h before the radio was switched on, or since then. It stays until the radio is switched off.

**After the clock has been set by hand** (or over CI-V or the network) the dot goes out and the radio does not turn GPS on for it. The last setting from GPS is forgotten, so after the next power-on the check above runs again; to keep your own time for good, set Icom's `GPS Time Correct` to `OFF`.

- A GPS that you have turned on yourself stays on. If you change the GPS setting during the search, the radio leaves it alone.
- Your own GPS setting is what the radio remembers, even if it is switched off during the search.
- The time of the last setting is kept on the SD card. Without a card the radio tries each time it is switched on.

**The clock's own drift is corrected.** Every setting from GPS is written to `IC-705/RTC_SYNC.TXT`. When an earlier one is 48 hours to 60 days old and the clock has drifted by more than 1 s since, the digital offset of the clock chip is adjusted (steps of 3 ppm) and the dot behind the minutes is **orange** instead of green. Setting the clock by hand starts this anew.

**The clock runs in UTC**, on the screen as well as in the log: `UTC Offset` is always kept at 0:00. When you set the clock by hand, enter UTC.

### Wi-Fi: solar data, LUF, MUF and QRZ (test)
Needs the radio joined to your Wi-Fi network and the file `IC-705/NET.TXT` on the card. Nothing is sent without that file.

- **`SFI nnn  K n`** at the left end of the frequency ruler, from [hamqsl.com](https://www.hamqsl.com/solar.html) (data by N0NBH), in the size of the ruler's figures: the names white, the values green, but `SFI` below 70 and `K` above 3 in orange. Asked for 20 s after power on, again whenever Wi-Fi comes up, and then every 3 hours; after a failure again in 5 minutes. A failure before the first answer shows `SFI E` and a number in orange.
- **`2.7 - 27`** at the right end of the ruler: **LUF - MUF** in MHz, the lowest and the highest usable frequency. Asked when Wi-Fi comes up and then every 30 minutes from [GIRO](https://giro.uml.edu/) for the values of the ionosonde in Pruhonice (Czech Republic) since an hour back, by the radio's clock, which must show UTC (data of the ionosonde's operator, [CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/): not for commercial use). Lines with a confidence score `CS` below 70 are left out; if none is left, `-- - --`. Another station: its URSI code in `GIRO_PATH`. Without the `GIRO_` lines in `NET.TXT` nothing is asked or shown. Icom's figures under ours are left out.
  - **MUF:** the station's figure for 3000 km.
  - **LUF with foE** (daytime): (0.92 + season 0.05 to 0.15 + 0.11 ln(SFI/80)) x foE, and not below the measured `fmin`.
  - **`*` before the LUF:** there was no foE (at night): the value is taken from the night table in `IC-705/LUF.TXT` (natural radio noise by season and hour UT, ITU-R P.372), plus 0.25 for each `K` above 2 and 0.15 above SFI 120. The table is for your place, not for the ionosonde: Krakow is active, Nice is in the file as comments. Without the file, `--`.
  - The LUF is never above the MUF (without one, 2.8 x foF2). It is a guide, not a measurement; the method is that of [SpaceClock](https://github.com/Ante1000/SpaceClock), without its daytime model for a missing foE.
- **The `QRZ` key** asks the [QRZ XML service](https://www.qrz.com/page/current_spec.html) about the call in the call field and puts first name and city into the fields, as if you had typed them. It needs `QRZ_USER` and `QRZ_PASS` in `NET.TXT`; most data needs a QRZ XML subscription. `...` while it asks, `E` and a number after a failure (`H404` and the like: the server's own answer). **Held for 1 s it switches Wi-Fi on or off**, as `SET > WLAN Set > WLAN` does; the key is grey while Wi-Fi is off.
- **`FUNCTION`, page 2, the field `Wi-Fi`** (next to `TX`): a touch switches Wi-Fi on or off and leaves the menu. Opened again, the field reads `ON` or `OFF`.
- A message window of Icom (for example `Please set Password`) lies over the decoder until it is closed.
- **Security.** With `QRZ_CA` empty the connection is encrypted but the server is not checked: somebody on the way could pose as QRZ and read your password. Use it only in a network you trust, with a password you use nowhere else.
- `C` and a number (`C452`) is the Wi-Fi unit's own code, without its minus sign, for a connection that was not made.
- Error numbers: 1 `NET.TXT` or a line of it is missing, 2 server name not found, 3 no socket, 4 no connection, 5 certificate, 6 no answer in time, 7 connection broken, 8 the server refused, 9 nothing found in the answer (also a wrong password or an unknown call), 11 no Wi-Fi.

### Scan
The scan is the radio's own: **hold `SCAN`** and pick a programmed scan. The firmware adds:

- **Holding `SCAN` copies the Fixed edges of the spectrum (`Edge`) in use for the band into the program scan edge `P00`**, named `EDGE 1`, `EDGE 2` or `EDGE 3`, before the menu opens. Pick `P00` to scan what you see in `FIX` mode. What was in `P00` is replaced; `P01`-`P24` stay yours.
- **An orange `SCAN` blinks** (a second on, a second off) between `NR` and `AGC` on the status line as long as a scan runs, in every mode. D-STAR uses that place for `EMR` and `BK`.
- **The `MULTI` knob goes to `SQL`** when a scan starts.
- **Only a CW station keeps the scan, while the decoder is open in CW.** When the squelch opens, the decoder listens. If letters come out, it stays. Where nothing is keyed (noise, a carrier), the squelch is closed after 3 s, so that the radio resumes; where it is keyed but unreadable or junk (RTTY), after 15 s. Nothing is put on the radio's Temporary Skip list.
- **How long the scan waits is the radio's own setting**, in `SCAN SET`: `SCAN Resume` `ON`, `Pause Timer` `HOLD` (with a time the radio leaves a station when the time is up), `Resume Timer` as long a silence as you want to wait out (it starts when the squelch has closed, and it applies after junk too). The firmware adds `10sec` and `20sec` to the radio's `0sec`-`5sec` and `HOLD`. `HOLD` set before installing reads as `10sec`: choose it again. A CI-V program sees the same numbers: `06` is now 10 s. Set `SQL` so that the noise does not open it. The `Fine` programmed scan only slows down at a signal.

### Word lists on the SD card
Plain text files in `IC-705/CWDICT`, read at power-on, free to edit (comments in English; write in letters A-Z without accents):

| File | Contents |
|---|---|
| `STATIONS.TXT` | your regular stations: `CALL;NAME;QTH` |
| `BUTTONS.TXT` | names and texts of the 15 send buttons |
| `COUNTRY.TXT` | countries by prefix |
| `PREFIX.TXT` | valid prefixes |
| `ABBREV.TXT`, `WORDS.TXT` | abbreviations, equipment, words |
| `NAMES.TXT`, `PLACES.TXT` | names and places |

Without a card the decoder and a basic correction still work.

#### Which function reads which list
The first reading is the plain decoder: it turns the lengths of dots, dashes and pauses into letters and shows them at once, without any list. The lists are used by `AIF`, which corrects the spacing, and by the second reading of `AIF+AC`, which is where the AI correction happens.

| File | Filling in the fields | `AIF` (spacing) | `AIF+AC` (second reading) |
|---|---|---|---|
| `ABBREV.TXT` | yes ¹ | yes | yes |
| `WORDS.TXT` | `[STOP]` section only ¹ | yes | yes |
| `NAMES.TXT` | yes | yes | yes |
| `PLACES.TXT` | **no** | yes | yes |
| `PREFIX.TXT` | no | yes | yes |
| `STATIONS.TXT` | yes ² | yes | yes |
| `COUNTRY.TXT` | yes, the country only | no | no |

¹ So that an abbreviation or an everyday word is not taken for a name.
² Name and QTH by call sign. They go before what is heard, not before what you typed.

- **Wide filter:** there is no second reading, so the lists work on what the first one has heard.
- **The automatic noise threshold** also looks words up, to tell junk from text. No letter is changed by that.
- **`AIF`** reads with the same lists as `AIF+AC`, but takes only the word limits from them. So does `AI CORR` `LOW`.
- **QTH** is whatever stands after `QTH` in the text; it is not checked against `PLACES.TXT`. The fields also draw on the contact log and, on request, QRZ.com.
- **Without `WORDS.TXT`** the reading does without lists and corrects the spacing only.

### Not included
**Removed from Icom's firmware** to make room: the `KEYER` screen (`M1`-`M8`), and the `VOICE` tile of `MENU` with its screen (`T1`-`T8`, voice recording for transmission and its `TX LEVEL`).

**Given up on trial:** the drawing of the `RX HISTORY` (`CD`) screen of D-STAR, whose place in memory holds the LUF code. Should the radio ever run into that place, nothing breaks: `CD!` appears in orange on the ruler and a line is added to `IC-705/CD_TRAP.TXT` on the card. Opening the `CD` screen does that too, and the screen stays undrawn.

This firmware is Icom's 1.40 plus the functions above. FT8, APRS, SSTV, ACARS and the other additions of BI1BIF's firmware are not in it. You can keep that firmware in the other slot.

## Rules that protect text already read
For whoever wants the same behaviour in another program, for example the CW add-on for fldigi. The code is in [`src/line.h`](src/line.h).

**The problem.** A corrector that keeps re-reading the last seconds of sound improves text at first and spoils it later. `OE6JTD OE6JTD` was shown correctly and about a second later became `OE6JTD OE6W`. The dictionary was not at fault. Noise after the end of the transmission, or another station, moved the threshold and the speed estimate, the last dash of `J` (`.---`) was lost, and `.--` is `W`. Everything after it had disappeared.

**The rules**, in the order in which they matter:

| | Rule | Values used here |
|---|---|---|
| 1 | **Read once.** At a gap between words (5 dots or more; up to 9 for a sender whose letters stand far apart) that has had 0.2 s of sound behind it, everything before the gap is final: its marks (dots, dashes, pauses) are stored and that sound is not detected again. The next detection begins in this gap. | 0.2 s |
| 2 | **Final at a pause.** When the station has been silent for 1.5 s, all its marks up to the end of the last one are final at once. What follows is a new piece of sound, with its own threshold and speed. | 1.5 s; the piece ends 0.3 s after the last mark |
| 3 | **Stay on the tone.** Once a call is known, the pitch may move by ±40 Hz only. A jump of the pitch cuts the sound in the middle of a letter. | released only by the VFO, `CQ` or another width |
| 4 | **Count visible words only.** When the beginning of a long text is dropped from the working window, both texts are aligned by counting words. Words hidden as noise must not be counted, or good words disappear with them. | |
| 5 | **Do not run ahead of the live letters.** The second reading takes a word only when the first reading has given its letters. Otherwise the first adds the last word again and the copy vanishes a moment later (`DE DE`). | it waits 1 s at most |
| 6 | **Correct, but lose nothing.** What was received means something, even if the decoder does not know it. The second reading may read a sound otherwise. Where it has nothing at all, the letters of the first reading stay, unless they are noise: words made of `E`, `T`, `I` and `M`. `HIGH` keeps only what makes sense there: call signs, words of the lists, `K`, `R`, `BK`, `73`. Nothing is put back inside a word that the second reading hears without a pause. | 0.2 s after the letter |
| 7 | **Leave the unfinished word alone.** The word that is still arriving is shown as the first reading has it, pauses included, and is corrected when it is complete. | |
| 8 | **A proved call stays.** A call sign read before, in text that is final, and heard again is right: no list and no later reading changes it, and its pieces (`EA 7 XLJ`) are joined. A new call stays if the second reading has no call there; if it has another one, that is taken. Counted on 288 simulated contacts where the two differ: proved 26 : 0 for the first reading, new against no call 7 : 0, new against another call 3 : 95. | |
| | **A new call is not cut at an even pause.** When the first reading has the whole call as one word (`E73TDX`) and a word of the lists (`DX`) or a wide hand parts it, the pieces are joined, but only if the pause at the cut is about as long as the longest other pause in the call. Joining always would be wrong: on 480 contacts 10 such cuts were errors and 33 were right (`IC705 PWR`, `K4UH SK`). | at most 1.15 times; a call broken into 4 pieces or more: the longest pause at most 1.5 times the shortest |
| 9 | **The live letters go first.** The correction runs in the background, below most of the radio's own threads. When more than 0.4 s of sound is waiting, it is put off and the live reading catches up. | the sound buffer holds 1.5 s |

```
finish(marks, now):
    if pause >= 1.5 s:   final = all marks;  next piece starts at end of last mark + 0.3 s
    else:                g = last word gap with 0.2 s of sound after it
                         final = marks before g;  next piece starts in g
```

**What has been read leaves the window** and is never read again. Of several words read together the last stays, to be read once more with the next. Pieces made only of `E T I A N M S` wait as well: `ME A` may be text or the beginning of `ME A EE TE T M`, and only what follows tells. A call sign with a stroke (`SV9/LZ3FN`, `SP9SOY/P`) is never cut apart. The newest final word is remembered, so that noise after `PSE K` is still cut off and `SK` or `73` is still noticed. A report glued to the first letters of a call (`GD58N`) is not taken as a call sign.

**`AI CORR`** on page `< 3 >` says how far `AIF+AC` may go with the letters:

| `AI CORR` | The word lists may change letters | A second reading every | Call signs shown right and then taken off the screen | Right words | Right call signs |
|---|---|---|---|---|---|
| `HIGH` (as delivered) | everywhere, except that a list word of up to three letters must be heard so, and that a call read just once replaces a call sign as heard only if the marks carry it too | 1.5 s | 1.1 % | 94 % | 87 % |
| `MID` | only into a word of the lists (up to three letters: heard so) or into a call or name the reader has read itself (read just once: not over what was heard as a call sign), the rest stays as heard | 1.5 s | 1.0 % | 93 % | 85 % |
| `LOW` | never, they only part words | 3 s (2.25 s in a pause) | 1.2 % | 91 % | 80 % |

Measured in `t11` on 576 simulated transmissions (three speeds, noise, uneven keying, half of them with fading). Everything that stood on the screen counts, the letters shown live too; most of the call signs taken off are only glued to the next letter for a moment. Counted the same way, `t10` took off 2.1 % (`HIGH`), 1.3 % (`MID`) and 1.7 % (`LOW`). `HIGH` in `t9` got 71 % of the words and 59 % of the call signs right. In whole simulated contacts of two stations on the same tone the second reading now takes away about a quarter to two fifths fewer letters without putting others in their place. The price: in very weak signals `MID` and `LOW` show more rubbish, because what was heard stays.

**A call sign as heard is not overruled by a guess.** A call that the reader has read only once takes the place of a heard call sign in `HIGH` only if it is made of the same marks and reads no dot, dash or pause clearly against its length: a dot is then at most 2.5 dots long, a dash at least 1.5. Without this rule 37 heard calls were repaired and 24 spoilt (`SP9SOY` became `SP9NOY` by joining two dots into a dash); with it 36 are repaired and none spoilt (counted on the 576 transmissions when the rule was made, before the new threshold).

**Rules that were tried and left out**, because they made more errors than they repaired: joining pieces to a word shown before (`TO MATOES` is repaired, but `HERE IS` becomes `HEREIS`), keeping the older of two words that differ in one letter (the later reading is right more often).

**Measured** in simulated signals when these rules were introduced, before and after (another 192 transmissions with the rules: 1 of 177):

The figures were taken with one rule more (a call read twice was kept). It has been removed since: in more than 1,000 further test transmissions the text came out the same without it.

| | Before | With these rules |
|---|---|---|
| Call shown twice correctly and spoilt later (192 weak or fading transmissions, the same for both) | 115 of 180 | 0 of 180 |
| Right words of any kind spoilt later (717 words; uneven keying, fading, several stations) | 61 | 31 |

A rule can only be judged by counting over time: note when each word is first shown correctly, and whether it is still correct at the end. The accuracy of the final text alone hides this error.

## HOW TO MAKE THE FIRMWARE FILE
There is no ready `.dat` here, because it would contain Icom's firmware. You make it from files you download yourself:

1. Get Icom's firmware **1.40** for the IC-705 (E140) from [Icom](https://www.icomjapan.com/support/firmware_driver/4422/) and unpack `705E140.dat`.
2. Run it through [BI1BIF's converter](https://bi1bif.github.io/IC-705-Firmware/) and take `705E140V1-10-0.dat` (v1.10.0) out of its ZIP. Its boot loader is used for switching the slots.
3. With Python 3.8 or newer:

```
python3 patch/ic705_cw_patch.py 705E140.dat 705E140V1-10-0.dat
```

The result is `705E140CWL6.8.8t11.dat`. The script checks all files and writes nothing if a checksum is wrong. Do not pass the finished file on.

## INSTALLATION
**Risk:** a failed update can leave the radio unable to start and in need of service.

1. Save your settings (`SET > SD Card > Save Setting`) and copy the card to a computer.
2. Copy `705E140CWL6.8.8t11.dat` and the folder `sdcard/IC-705/CWDICT` into the folder `IC-705` on the card. For the Wi-Fi functions also `sdcard/IC-705/NET.TXT`, with your name and password filled in, and for the LUF at night `sdcard/IC-705/LUF.TXT`.
3. **Switch off GPS, WLAN, Bluetooth, APRS and weather.** An update has hung with them on. Connect a power supply.
4. `MENU > SET > SD Card > Firmware Update`, choose `705E140CWL6.8.8t11.dat`.
5. The start screen shows `A CWL6.8.8t11` or `B CWL6.8.8t11`.

The radio holds two firmware versions. An update overwrites the slot that is *not* running. To start the other one, switch the radio off, then hold `POWER` for a few seconds while switching on. After an interrupted update start normally and do not change the slot.

## SOURCES
- `src/` - C and assembler sources
- `build/build.py` - compiles them into `patch/cwl6.8.8t11.patch`
- `patch/` - the patch and the script that applies it

## CREDITS
- CW decoder core, decoder panel and slot switching are based on [BI1BIF/IC-705-Firmware](https://github.com/BI1BIF/IC-705-Firmware) and its upstream authors. Their terms apply to those parts: credit them, and do not sell the code or the patches without their permission.
- Autofill and correction follow the ideas of [fldigi-deepcw](https://github.com/Ante1000/fldigi-deepcw).
- Country data: `cty.dat` by AD1C, [country-files.com](https://www.country-files.com).
- Ionosonde data: [GIRO](https://giro.uml.edu/); solar data: [hamqsl.com](https://www.hamqsl.com) (N0NBH).
- LUF method and night table: [SpaceClock](https://github.com/Ante1000/SpaceClock); the Nice table was made with the [ITU-R P.372 reference program](https://github.com/ITU-R-Study-Group-3/ITU-R-HF).
