# Sound Blaster control protocol: what the firmware needs

Unofficial. Not affiliated with Creative. Everything here was collected from public open-source
projects that reverse-engineered the device, and rewritten in our own words. **Nothing in this file was
verified on our own hardware yet.** "Confirmed" below means "a named project states it and shows code
or a capture-derived example for it", not "we measured it".

## 0. Sources and labels

| label | project (folder name) | licence | what it is |
|---|---|---|---|
| **[A]** | `Sound-Blaster-G8-Control` | GPL-3.0 | Rust desktop app plus a long reverse-engineering log (`HANDOFF.md`, German). Facts only were taken; no text or code. |
| **[B]** | `blaster-g8` | MIT | Python driver and GUI, with `docs/protocol.md`. |
| **[C]** | `g8-companion-linux` (folder `repo`) | MIT | Rust helper plus `start.py` GUI. |

References are `label file:line`. Status words used in the tables:

- **3/3, 2/3, 1/3**: how many of the projects send or document this exact frame.
- **unproven**: seen in one log or inferred; do not build a feature on it without a hardware test.

Golden rule taken from [A] (`HANDOFF.md:1003-1010`): **send only byte sequences that appear in this
document as "safe to send".** A guessed frame put one device into a fault state that only a power cut
cleared (section 9).

---

## 1. Device and transport (Sound Blaster G8)

| item | value | source |
|---|---|---|
| USB id | `041e:329b` | [A] `HANDOFF.md:17-23`, [B] `soundblaster_g8/protocol.py:232-240`, [C] `src/main.rs:64-103` |
| Speed on a PC | high speed, USB Audio Class 2 | [A] `HANDOFF.md:682` |
| Interface 0 / 1 | audio control / audio streaming (playback) | [A] `HANDOFF.md:25-37` |
| Interface 3 | HID, consumer control (volume knob events), interrupt IN | [A] `HANDOFF.md:25-37`, [B] `docs/protocol.md` "HID interfaces" |
| **Interface 4** | **HID, vendor usage page `0xFF01`, 64-byte input and output reports, no report id, interrupt IN endpoint `0x85`, no OUT endpoint** | [A] `src/device.rs:1-66`, [B] `protocol.py:16`, [C] `src/main.rs:64-103` |
| Report descriptor of interface 4 (29 bytes) | `06 01 ff 09 01 a1 01 19 01 29 40 15 00 26 ff 00 75 08 95 40 81 00 19 01 29 40 91 00 c0` | [B] `protocol.py:16` |

A separate USB device `0c70:f011` that may show up next to a G8 is not part of it ([A] `HANDOFF.md:17-23`).

**Sending.** One frame = 64 bytes, zero padded, sent as a HID SET_REPORT control transfer:
`bmRequestType 0x21, bRequest 0x09, wValue 0x0200, wIndex = interface number (4), wLength 64`
([B] `protocol.py:24-28`; [A] and [C] do the same through the OS HID layer with a leading zero
report-id byte, [A] `src/device.rs:1-66`, [C] `src/main.rs:12-17`). 3/3.

**Receiving.** 64-byte reports on the interrupt IN endpoint of the same interface. 3/3.

**Numbers above are for a PC (high speed).** The Pico is a full-speed host; the interface number and the
descriptor set at full speed are unknown (see `USB-HOST-NOTES.md` section 7). The firmware finds the
channel by usage page and report size, not by the number 4.

**One reader only.** A second program reading the same interface caused a storm of disconnects in [A]
(`HANDOFF.md:896-908`). On the Pico this is automatically true.

## 2. Frame format

```
byte 0   0x5A            marker
byte 1   type            command family; bit 7 set in a reply = error (see 2.2)
byte 2   length          number of payload bytes that follow
byte 3+  payload
rest     0x00 padding to 64 bytes
```

Sources: [A] `src/protocol.rs:57-67`, [B] `protocol.py:89-98`, [C] `src/main.rs:12-22`. 3/3.

Floats are IEEE-754 single precision, little endian (`1.0` = `00 00 80 3f`, `-4.0` = `00 00 80 c0`).

### 2.1 Acknowledge frame

Most writes are answered within milliseconds by

```
5a 02 0a <type of the command> <status> <echo of the command payload ...>
```

`status 00` = accepted ([A] `HANDOFF.md:1013-1015`, [B] `soundblaster_g8/driver.py:609-650`,
[C] `src/main.rs:104-134`). 3/3. Examples:

- after a float write: `5a 02 0a 12 00 ...` ([B] `driver.py:1009-1038`, [C] `start.py:535-556`)
- after a `0x39` setting write: `5a 02 0a 39 00 <id> <value>` ([A] `HANDOFF.md:663-665`)
- after a Scout write: `5a 02 0a 26 00 07 02 00 01 00` ([B] `protocol.py:100-105`)

The echo layout after the status byte differs per command family ([B] `protocol.py:112-119`). Match an
ACK by **byte 3 = command type** and, where available, the echoed id; do not assume a fixed layout.

### 2.2 How a refusal looks: the projects disagree, handle both

| form | meaning | who |
|---|---|---|
| reply type = command type with bit 7 set (`0x12` → `5a 92 …`, `0x39` → `5a b9 …`) | command rejected | [C] `src/main.rs:113`, `start.py:535-556`; [B] `driver.py:609-650` |
| `5a 02 0a <type> <status>` with status `0x81` | unknown sub-id | [A] `HANDOFF.md:1166-1168` |
| same with status `0x80` or `0x83` | command exists but cannot be read this way | [A] same |

Treat any of these as "rejected", log the whole frame, and never retry a rejected frame automatically.

### 2.3 Matching replies

The device also talks without being asked (section 7). A reply to our command can arrive after several
unrelated frames. All three projects read in a loop and skip frames that do not belong to the command
([B] `driver.py:651-730`, [C] `src/main.rs:104-134`, [A] `src/main.rs:778-840`).

Timeouts used by the projects: 300 ms per ACK ([B] `driver.py:44-65`), 650 ms ([C] `src/main.rs:104-134`),
300 to 600 ms ([A] `src/main.rs:778-840`). Use 500 ms on the Pico.

## 3. Float parameters (type `0x12` write, type `0x11` read)

### 3.1 Write

```
5a 12 07 01 <ns> <id> <f32 LE>
```

`ns` selects a parameter space: `0x96` playback processing (Acoustic Engine and equaliser), `0x95`
microphone processing, `0x97` decoder. 3/3: [A] `HANDOFF.md:46-56`, [B] `protocol.py:137-158`,
[C] `src/main.rs:18-22`. Examples from [B]: EQ on `5a 12 07 01 96 09 00 00 80 3f`; first band to
−4 dB `5a 12 07 01 96 0b 00 00 80 c0`.

Each write gets its own ACK; [B] and [C] wait for it before sending the next one
([B] `driver.py:1009-1061`, [C] `src/main.rs:135-166`).

### 3.2 Read one parameter

```
request  5a 11 03 01 <ns> <id>
reply    5a 11 08 01 00 <ns> <id> <f32 LE>
```

Only [A] documents this (`HANDOFF.md:269-287`, `308`). **1/3.** [B] states there is no read-back and
keeps a cache instead. Plan: use the periodic dumps (section 7.1) as the main state source and treat the
single read as optional until tested.

### 3.3 Playback parameters, namespace `0x96`

Switches use `1.0` = on, `0.0` = off. Levels are `0.0 … 1.0` (the PC software shows 0 to 100).

| id | meaning | range | sources |
|---|---|---|---|
| `0x00` | Surround on/off | 0 / 1 | [A] `HANDOFF.md:60-72`; [C] `src/main.rs:32-63`; [B] calls it differently, see 3.4 |
| `0x01` | Surround level | 0…1 | same |
| `0x02` | Dialog+ on/off | 0 / 1 | [A], [C] |
| `0x03` | Dialog+ level | 0…1 | [A], [C] |
| `0x04` | Smart Volume on/off | 0 / 1 | [A], [C] |
| `0x05` | Smart Volume level | 0…1 | [A], [C] |
| `0x06` | Smart Volume mode: `0.0` normal, `1.0` loud, `2.0` night | | [A] `HANDOFF.md:60-72`; [C] writes `0.0` before enabling (`src/main.rs:32-63`) |
| `0x07` | Crystalizer on/off | 0 / 1 | [A], [C] |
| `0x08` | Crystalizer level | 0…1 | [A], [C] |
| `0x09` | Equaliser on/off | 0 / 1 | 3/3 |
| `0x0a` | Equaliser pre-amp, dB | about −12…+12 (exact limits unproven) | [A] `HANDOFF.md:60-80`; [C] always writes 0 |
| `0x0b … 0x14` | Equaliser bands 1 to 10, dB | −12…+12 per [C] `src/main.rs:32-63` | 3/3 |
| `0x17` | Bass crossover frequency, Hz (default 80) | unproven range | [A] `HANDOFF.md:60-72`, `430-464` |
| `0x18` | Bass on/off | 0 / 1 | [A], [C] |
| `0x19` | Bass level | 0…1 | [A], [C] |

Equaliser band centre frequencies, in id order: 31, 62, 125, 250, 500 Hz, 1, 2, 4, 8, 16 kHz
([A] `HANDOFF.md:74-80`). [B] labels the first two 32 and 64 Hz (`gui/eq_panel.py:38-40`). Same bands,
different rounding on the label; one stale comment in [A] (`src/protocol.rs:134`) starts the list at
62 Hz and should be ignored.

Rules:

- **Band and pre-amp writes are inaudible while `0x09` is off.** ([B] `docs/protocol.md` "Equalizer
  activation".) Order used by [C]: pre-amp, ten bands, then switch on last (`src/main.rs:32-63`).
- For an effect with a level, [C] writes the level first and the switch second (`src/main.rs:32-63`).
- The "SBX" master switch of the PC software is not a parameter. It is a batch of the six switches
  `0x00, 0x02, 0x04, 0x07, 0x09, 0x18` ([A] `HANDOFF.md:200-216`). The firmware builds its own master
  switch the same way.
- "Bass" and "Treble" sliders in the PC software have no parameter either; they rewrite equaliser bands
  ([B] `docs/protocol.md` "Bass / Treble").
- **Sound modes and equaliser presets do not exist on the device.** The PC software sends a burst of
  ordinary writes ([A] `HANDOFF.md:1202-1207`; [B] `driver.py:1043-1061`). The device remembers the last
  raw values through a power cycle ([A] `HANDOFF.md:302-320`). This is why profiles live on the Pico.

### 3.4 Disagreement: ids `0x00` and `0x01`

[B] names `0x96:0x00` "SBX master" and `0x01` "master gain" (`protocol.py:157-158`, `281-282`).
[A] and [C] treat them as Surround switch and Surround level. The preset data settles it: [B]'s own
"effects off" mode writes `0x01 = 0.67` and another preset `0x01 = 0.25`, the same numbers [A] uses as
*surround level* in the corresponding presets. **Use Surround switch / Surround level.** Consequence:
writing `0x00 = 0` does not switch all effects off.

### 3.5 Microphone parameters, namespace `0x95` (not needed for the first version)

| id | meaning | source |
|---|---|---|
| `0x00` | Echo cancellation on/off | [A] `HANDOFF.md:82-94` |
| `0x04` / `0x05` | Noise reduction on/off / level | same |
| `0x0a`, `0x0b…0x12` | Voice morph on/off, parameter block | same |
| `0x13`, `0x14…0x1d` | Microphone equaliser on/off, bands | same |
| `0x2c` | Microphone smart volume | same |

1/3 for the ids ([B] lists the features in `docs/protocol.md` "CrystalVoice"; ids were not compared).

### 3.6 Dolby dynamic range, namespace `0x97`

```
5a 12 07 01 97 02 <f32>      1.0 = full, 2.0 = normal, 3.0 = night
```

[A] `HANDOFF.md:96-98`; [C] allows exactly these three frames (`start.py:535-556`). 2/3. ACK
`5a 02 0a 12 00`, refusal `5a 92 …`.

On a real G8 (2 January 2027) the card accepted 2.0 and then reported it by itself: `5a 11 08 01 00 97 02 00 00 00 40`. Asking for it
(`5a 11 03 01 97 02`) is in none of the sources and was not tried; the firmware keeps the last choice and sends it at each start.

## 4. Device switches (type `0x39`)

### 4.1 Write

```
5a 39 03 00 <id> <00|01>        ACK  5a 02 0a 39 00 <id> <value>
```

| id | setting | side effect | sources |
|---|---|---|---|
| `0x05` | **Direct Mode** (bypass all processing) | **device leaves the bus and re-enumerates**, section 5 | 3/3: [A] `HANDOFF.md:100-116`, [B] `protocol.py:112-119`, [C] `src/main.rs:32-63` |
| `0x0d` | Direct mode for the optical output | none reported | [A] only |
| `0x0e` | Logo LED | none (no reset) | [A], [B] `docs/protocol.md` "Logo LED", [C] `start.py:535-556` |
| `0x11` | Energy saving | none | [A], [B] |
| `0x1c` | Volume Sync (knob reports its turns over HID, section 8) | none | [A], [C] |

### 4.2 Read all switches at once

```
request  5a 39 05 01 20 00 00 00
reply    5a 39 05 01 <b4> <b5> <b6> <b7>
```

| bit | setting | source |
|---|---|---|
| `b4 & 0x20` | Direct Mode | 3/3: [A] `HANDOFF.md:980-990`, [B] `protocol.py` (status request), [C] `src/main.rs:104-134`, `start.py:522-533` |
| `b5 & 0x40` | Logo LED | [A] `HANDOFF.md:1162-1164` only |
| `b5 & 0x20` | Optical direct | [A] only |
| `b6 & 0x02` | Energy saving | [A] only |
| `b7 & 0x10` | Volume Sync | [A] only |

Example replies: `… 20 40 00 10` (Direct on, LED on, Volume Sync on), `… 00 40 00 00` (Direct off)
([A] `src/protocol.rs:525-573`; [B] shows `5a 39 05 01 00 40 00 00`).

Traps:

- The Direct Mode bit is the **requested** mode, not proof that the audio path switched
  ([A] `HANDOFF.md:1124-1126`).
- A different request, `5a 39 01 02`, returns `5a 39 09 02 20 64 02 14`. That is **not** the Direct Mode
  state although it contains `0x20` ([A] `HANDOFF.md:855-860`).
- [B] says LED and energy-saving state cannot be read and caches the ACK instead; [A] found the bits
  above. Only the Direct Mode bit is 3/3. Treat the other bits as unproven until seen on hardware.

## 5. Direct Mode and the re-enumeration it causes

What happens after `5a 39 03 00 05 <v>`:

| time | event | source |
|---|---|---|
| +0.2 ms | ACK | [B] `protocol.py:76-87` |
| +5 ms | change notifications and parameter dumps | [B] same |
| +0.1 … 0.6 s | device drops off the bus | 0.6 s per [B]; about 0.1 s per [A] `HANDOFF.md:1077-1079` |
| +1 … 1.4 s | device is back and enumerates again | [A], [B]; [C] waits 1.4 s then polls up to 16 × 250 ms (`src/main.rs:135-166`) |
| about +1.1 s after each enumeration | device sends three notifications and a full dump by itself (not when Direct Mode is on) | [A] `HANDOFF.md:1165-1166` |

The whole toggle takes 2 to 4 s ([B] `docs/protocol.md` "USB reset after a Direct Mode toggle").

Rules for the firmware:

1. **Every write of id `0x05` re-enumerates the device, even when the value does not change**
   ([A] `HANDOFF.md:1077-1079`). Read the state first (4.2) and write only when it differs. [C] does
   exactly this (`src/main.rs:135-166`).
2. The **MODE button on the device does the same thing** and also re-enumerates
   ([A] `HANDOFF.md:876-887`). The firmware must expect a surprise re-enumeration at any time.
3. After a Direct Mode write: stop sending, expect an unmount, wait for the new mount, then read the
   state (4.2) and only then continue. [A] reads it once 1.5 s after re-open with up to 3 tries and
   blocks the switch for up to 8 s (`HANDOFF.md:1068-1076`); [B] allows 12 s for the reconnect and
   probes with a harmless query (`driver.py:44-65`, `817-883`).
4. While Direct Mode is on, effect and equaliser writes have no audible result. [C] sends only the
   Direct Mode frame in that case and, when leaving Direct Mode, switches it off first, waits for the
   device, then sends the rest (`src/main.rs:32-63`, `135-166`).
5. A profile that changes Direct Mode costs 2 to 4 s and one USB re-enumeration. The web UI must show
   that as "working", not as an error.

Never touch the audio-class clock or input selector controls from the host. In [A] a host program that
rewrote them forced the device out of Direct Mode and into a restart loop every 2.4 to 3.7 s
(`HANDOFF.md:1114-1158`). A control-only firmware never does this; it matters once audio is added.

## 6. Other commands

### 6.1 Output: speakers or headphones (type `0x2c`)

```
set      5a 2c 05 00 <02 = speakers | 04 = headphones>
confirm  5a 2c 05 01 <02|04>
query    5a 2c 01 01            reply  5a 2c 05 01 <02|04>
```

Sources: [A] `HANDOFF.md:125-146`, `src/protocol.rs:392-399`, `445-453`; [C] `start.py:277-285`. 2/3
([B] does not implement it).

Traps:

- **Byte 3 must be `00` in the command.** `5a 2c 05 01 …` is the device's own confirmation; sent as a
  command it does nothing ([A] `HANDOFF.md:125-146`).
- A relay clicks. The button on the device does the same switch and the device then sends the confirm
  frame without being asked; there is no other push, so [A] also polls once per second
  (`src/main.rs:778-840`).
- **The device holds one equaliser curve, not one per output.** The PC software keeps a curve per
  output itself and rewrites the equaliser about 2 to 3 s after a switch
  ([A] `HANDOFF.md:1208-1211`, `1227-1230`). If our profiles are meant per output, the Pico must resend
  them after every output change, including a change made with the button.
- The speaker volume setting also attenuates the optical output ([A] `HANDOFF.md:738-836`).

### 6.2 Scout Mode (type `0x26`)

```
5a 26 05 07 02 00 <01|00> 00        ACK  5a 02 0a 26 00 07 02 00 <v> 00
```

3/3: [A] `HANDOFF.md:218-223`, [B] `protocol.py:100-105`, [C] `src/main.rs:32-63`. [A] writes seven
significant bytes, the others eight; on the wire they are identical because of the zero padding.

- No documented read-back. [B] caches the ACK. State after power-up is unknown until the firmware
  writes it once.
- [C] sends the Scout frame on every profile change and skips all effect writes when Scout is on
  (`src/main.rs:32-63`), which suggests Scout replaces the other effects while active. Unproven.
- `5a 26 03 08 ff ff` asks which global functions exist; reply `5a 26 0b 08 ff ff <mask>` with
  bit 0 effects, bit 1 Scout, bit 2 recording effects; the G8 answers `0x05`
  ([A] `HANDOFF.md:1016-1021`, `src/protocol.rs:368-381`). 1/3, not needed.

### 6.3 Firmware version

Two working queries, two reply layouts:

| request | reply | source |
|---|---|---|
| `5a 07 01 02` | `5a 07 10 <ASCII …>`, text from byte 3, e.g. `1.2.250819.0903` | [A] `HANDOFF.md:230-240`, `src/protocol.rs:499-522` |
| `5a 09 01 02` | `5a 09 12 02 10 <ASCII …>`, text from byte 5 | [A] `HANDOFF.md:246-267`; [B] uses it as its "is the device alive" probe (`protocol.py:232-317`, `driver.py:817-883`) |

Either serves as the harmless probe after every mount; the firmware sends `5a 09 01 02`, the one that two
projects use. Never `5a 09 01 03`: it asks for the serial number.

### 6.4 Other read-only queries seen at program start (not needed; listed so the log can be read)

| request | reply | meaning | source |
|---|---|---|---|
| `5a 09 01 03` | `5a 09 14 03 <ASCII>` | serial number. **Do not log or publish it.** | [A] `HANDOFF.md:246-267` |
| `5a 09 01` | `5a 09 11 00 9b 32 …` | hardware info, contains the product id | [A] same |
| `5a 2c 01 02` | `5a 2c 0a 02 82 02 00 00 00 04` | output capabilities, unproven | [A] `HANDOFF.md:230-240` |
| `5a 26 01 05` | `5a 26 0a 05 00 03 00 01 00 02 00 11` | unknown | [A] same |
| `5a 6c 01 02` | `5a 6c 0e 02 05 85 00 01 …` | possibly a filter list, unproven | [A] same |
| `5a 10 00` | `5a 10 08 ef 67 74` | unknown | [A] same |

### 6.5 Factory reset

`5a 9b 01 03`. The device re-enumerates (off the bus for several seconds) and returns to defaults:
equaliser off and flat, crossover 80 Hz, Bass, Smart Volume and Dialog+ off, Surround and Crystalizer on
([A] `HANDOFF.md:430-464`, `src/protocol.rs:480-487`; [C] allows it, `start.py:535-556`). 2/3.
Offer it only behind a confirmation. The device also has a hardware reset (hold SBX and HP/SPK for 5 s).

### 6.6 Volume

Volume is **not** on the vendor channel. It is the standard audio-class volume control on the audio
control interface ([A] `HANDOFF.md:324-354`, `738-836`). Gain switch, rear input switch and the
GameVoice dial are pure hardware and produce no USB traffic ([A] `HANDOFF.md:365`, `1212-1213`).
A control-only firmware cannot set the volume through the vendor channel. This firmware uses the audio
class request that every operating system uses for it, only on the volume control itself, and hides the
volume after three failures. It never touches the clock or input selectors (end of section 5).

**The mixer.** From the descriptor of a real G8 at full speed (2 January 2027, audio class 1.0). Read from the descriptor; none of these
units was asked or written yet, except unit 1.

| unit | what | controls |
|---|---|---|
| 1 | everything that is played, to the output (terminal 42) | mute, volume left and right |
| 9 / 10 / 12 | Line-in / microphone / digital input (terminal 37, S/PDIF) into what is played | mute, volume left and right each |
| 13 | mixer: USB sound + units 9, 10, 12, feeds unit 1 | no control of its own announced |
| 3 / 4 / 5 / 6 | Line-in / microphone / digital input / terminal 39 ("digital audio interface") for recording | mute, volume left and right each |
| 14 | selector: which of units 3 to 6 is recorded over USB | selector |

USB sound has no level of its own in front of the mixer. Whether HDMI ARC arrives through terminal 37 is not proven.

## 7. Frames the device sends on its own

| frame | when | use |
|---|---|---|
| `5a 11 <len> <count u16 LE> count × (<ns> <id> <f32>)` | about every 1.5 to 2.5 s once the device is "active", in several frames; after a change; about 1.1 s after enumeration | state of all float parameters |
| `5a 2c 05 01 <02|04>` | output changed (button, jack, command), after enumeration | current output |
| `5a 6e 02 01` and `5a 1a 02 02` | together with the previous one on jack events and after enumeration | meaning unproven; ignore but log |
| `5a 1a …` | "a setting changed" | [B] uses it to refresh its cache |

Sources: dumps [A] `HANDOFF.md:148-155`, `269-287`; [B] `protocol.py:137-143`, `688-704`; the trio
[A] `HANDOFF.md:289-300`, `1461-1468`, `1165-1166`; `0x1a` [B] `protocol.py:65-87`.

Dump layout: a full frame carries 8 entries (`5a 11 32 08 00 …`, length 50 = 2 + 8 × 6); the last frame
of a round is shorter (for example `5a 11 14 03 00 …`). [A]'s prose says "about 9" entries per frame
while its own example and [B]'s parser give 8; trust the count field. A single-parameter reply uses
the same type with a different header (`5a 11 08 01 00 …`, section 3.2); tell them apart by byte 3.

Consequences:

- The IN endpoint must always be armed, and the parser must accept any frame at any time.
- The periodic dump is a free state read-back: compare it with the profile the Pico believes is active
  and show "changed outside" in the UI instead of silently overwriting.
- What makes the device "active" (first command? first open?) is not stated precisely. Unproven.
- Nothing is pushed for Scout or for the `0x39` switches except through the ACK and the status read.

## 8. Volume knob and media keys (interface 3)

- HID consumer-control interface with its own interrupt IN endpoint ([A] `HANDOFF.md:25-37`).
- The knob produces reports only while Volume Sync (`0x39` id `0x1c`) is on
  ([A] `HANDOFF.md:738-836`).
- Observed reports: `00 01 00 02 00 01`, `00 01 01 02 00 01`, `00 01 02 02 00 01`. They **do not say
  which way the knob turned**; the host has to read the audio-class volume afterwards ([A] same).
- Disagreements: [A] describes 6-byte reports on endpoint `0x84`; [B] describes 16-byte input reports on
  usage page `0x000C` (`docs/protocol.md` "HID interfaces"). [A] is also inconsistent with itself about
  endpoint `0x84` (one place calls it the audio interface's interrupt endpoint, `src/protocol.rs:29`).
  **Unresolved.** The descriptor logger settles it.
- No project documents play/pause/next keys coming from the G8. Unproven that any exist.

For the first version: let TinyUSB mount this interface, log its reports, and do nothing else with it.

## 9. Dangerous frames and fault states

| do not send | what happened / why | source |
|---|---|---|
| `5a 39 01 00 05` (a guessed "read Direct Mode") | click, MODE button misbehaving, disconnect loop, every later write answered with STALL; cured only by removing power for about 15 s | [A] `HANDOFF.md:933-967` |
| types `0x3e`, `0x3f` | firmware update channel | [A] `HANDOFF.md:1169-1170` |
| `5a 9b …` other than the exact reset in 6.5 | reset family | [A] same |
| `5a 2c 05 01 …` as a command | harmless but useless (it is the confirm form) | [A] `HANDOFF.md:125-146` |
| any frame not listed in this file | unknown | rule from [A] `HANDOFF.md:1003-1010` |

Other fault lessons from [A]: some USB ports and hub power-saving caused repeated disconnects
(`HANDOFF.md:696-729`); a "knob dead" state needed at least 30 s without power (`1249-1299`).

Firmware rules that follow:

- Frames are built only by the protocol module from a fixed table. The HTTP API never accepts raw bytes
  in normal builds.
- If several consecutive writes end in STALL (the firmware: four), stop sending, mark the device "faulted", and tell the user to
  remove power for 30 s. Do not loop.

## 10. Recommended command flows

**After every mount** (power-up, re-plug, Direct Mode change, button press on MODE):

1. Arm the IN endpoint. Collect unsolicited frames for about 1.5 s (output state and a full dump
   usually arrive by themselves).
2. `5a 07 01 02` (version; proves the channel works).
3. `5a 39 05 01 20 00 00 00` (switch state, Direct Mode bit).
4. `5a 2c 01 01` (output) if no `5a 2c 05 01` was seen.
5. Only now apply a pending profile.

**Apply a profile:**

1. If the profile's Direct Mode differs from the device's: write it, wait for the new mount, run the
   "after every mount" steps, continue. If Direct Mode ends up on, stop here.
2. Output switch, if different (`5a 2c 05 00 …`), wait for the confirm.
3. Scout frame.
4. Effects: for each effect level first, then switch.
5. Equaliser: pre-amp, ten bands, then the switch.
6. One command at a time; wait for its ACK (500 ms); on timeout retry once, then mark the profile
   "partly applied" and report which step failed.

A full profile is about 25 frames; at a few milliseconds per ACK it takes well under a second without a
Direct Mode change.

## 11. Summary of disagreements between the three G8 projects

| topic | [A] | [B] | [C] | decision |
|---|---|---|---|---|
| `0x96:0x00/0x01` | Surround switch / level | "SBX master" / "master gain" | Surround | Surround (3.4) |
| Firmware query | `5a 07 01 02` | `5a 09 01 02` | none (reads OS data) | both valid; the firmware sends `09`, which two projects use |
| Refusal | ACK status `0x80/0x81/0x83` | error bit in type, and ACK status | error bit in type | accept both (2.2) |
| Interface 3 reports | 6 bytes, EP `0x84` | 16 bytes | not used | unresolved (8) |
| Band labels | 31, 62 Hz … | 32, 64 Hz … | not labelled | same bands |
| Entries per dump frame | "about 9" in prose | count field, 8 in example | not parsed | count field |
| Bus drop after Direct Mode | about 0.1 s | 0.6 s | waits 1.4 s | be ready from 0.1 s |
| Read-back of LED, energy saving | status bits | "not readable", cache | not used | bits unproven |
| Single float read `5a 11 03 01` | yes | not present | not present | unproven, optional |
| Output switch | yes | not implemented | yes | use it (2/3) |
| Scout frame length | 7 bytes | 8 bytes | 8 bytes | identical on the wire |

## 12. Cross-check from other models: what the G8 frames probably mean

Projects for other Sound Blaster models name the same command types, which explains several G8
observations. These are **inferences**, not G8 measurements.

| type | name used elsewhere | what it explains on the G8 |
|---|---|---|
| `0x02` | acknowledge | section 2.1 |
| `0x07` / `0x09` | device information, version 1 / version 2 | why two firmware queries work (6.3) |
| `0x11` / `0x12` | get / set DSP parameter | section 3 |
| `0x1a` | active profile | the `5a 1a 02 02` notification (7) |
| `0x26` | hardware button; set = `07 <id u16> <value u16>`, get = `08 ff ff` | Scout is button id 2 (6.2). On the G6, id 1 is the SBX master switch (`Kaan88_mdmix/doc/protocol.md:153-166`). **Whether `5a 26 05 07 01 00 <v>` works on a G8 is unproven; do not send it before a capture shows it.** |
| `0x2c` | output target selection | 6.1 |
| `0x39` | feature control; set = `00 <bit number> <0|1>`, get = `01 <mask u32 LE>` | The ids in 4.1 are **bit numbers** of the status word in 4.2: id `0x05` = bit 5 = `b4 & 0x20`, `0x0d` = bit 13 = `b5 & 0x20`, `0x0e` = bit 14 = `b5 & 0x40`, `0x11` = bit 17 = `b6 & 0x02`, `0x1c` = bit 28 = `b7 & 0x10`. All five bits reported by [A] fit. This supports [A]'s bit table over [B]'s "not readable". The `20 00 00 00` in the request is then a mask; requesting other masks is unproven, keep the captured one. |
| `0x3a` | LED control | not used by the G8 projects (the G8 logo LED is a `0x39` bit) |
| `0x6c` | audio (DAC) filter | the `5a 6c 01 02` reply (6.4) |
| `0x9b` | factory reset | 6.5 |
| `0x53`, `0x6d` | firmware upgrade, operation mode | never send |

Opcode names: documentation of the `x1ctl` project (https://github.com/Fexiven/x1ctl, `docs/PROTOCOL.md`).

---

# Part 2. Other Sound Blaster models

Aim: decide what a per-device profile table must hold, and which models need more than a table entry.
Local sources are folders under the study directory; web sources are given as URLs. Nothing here was
tested by us. Some projects are GPL; only facts were taken.

## 13. Overview

| model | USB id | control channel | transport | `5A` frames | effect ids as G8 | equaliser | output switch | source |
|---|---|---|---|---|---|---|---|---|
| **G8** | `041e:329b` | HID interface 4, usage page `FF01` | SET_REPORT, 64 B; interrupt IN | yes | reference | 10 bands + pre-amp | `5a 2c 05 00 <02 spk / 04 hp>` | Part 1 |
| **G6** | `041e:3256` | HID interface 4, usage page `FF00` | SET_REPORT `0x0200`, 64 B; interrupt IN `0x85` | yes | **yes** | 10 bands + pre-amp (same ids) | same frame, same codes | `Kaan88_mdmix/doc/protocol.md:14-28`, `RizeCrime_linuxblaster_control/UsbProtocol.md:45-57`, `netherguy4_soundblaster-g6-output/docs/handoff/ARCHITECTURE.md:103-116` |
| **Katana (first model)** | `041e:3247` | HID interface 4 | 64-byte reports; SET_REPORT or interrupt OUT not documented | yes | **no** (Surround/Smart Volume/Dialog at `0x70-0x72`) | 10 bands, same ids | none; input select is type `0x9c` | https://github.com/therion23/KatanaHacking, https://github.com/maxonary/katanactl |
| **X4** | `041e:3278` | USB serial port (CDC-ACM) | text handshake with an encrypted challenge, then variable-length frames | yes, after unlock | no effects in the device | 10 bands + pre-amp (same ids) | `5a 2c 05 00 <01 spk / 04 hp> 00 00 00` | `scott-hiemstra_SBX4-Control/src/device.rs:1-46`, `118-138`, `241-317` |
| **Katana V2 / V2X** | `041e:3260` / `041e:3283` | USB serial port | same handshake, 115200 baud | yes, after unlock | unknown | 10 bands + pre-amp (same ids) | `5a 2c 05 00 <02 spk / 24 hp> 00 00 00` | https://crates.io/crates/v2x, https://blog.nns.ee/2026/02/20/katana-v2x-re |
| **X1** | `041e:3286` | USB serial port | same handshake | yes, after unlock | no effects in the device | 10 bands + pre-amp | unknown | https://github.com/Fexiven/x1ctl |
| **X7** | `041e:323a` | HID interface 4 | SET_REPORT 64 B out, **16 B** in | mostly no (own `23`/`26`/`20` commands, big-endian floats) | ids similar, encoding different | 10 bands + pre-amp | own command | https://github.com/Stamrin/x7 |
| **G5, X3, X5, G3, G1, GC7, Katana SE** | ids from driver lists only, GC7 unknown | **unknown** | **unknown** | **unknown** | unknown | unknown | unknown | no protocol source found (January 2027) |
| **"G6X"** | **unknown** | unknown | unknown | unknown | unknown | unknown | unknown | one project names `041e:3263`, but its code matches only `3256`, and `3263` is registered to an older, different product. Do not use it. (`dreamzone-cc_soundblaster-g6x-linux-controller/README.md:127-128`, `src/lib.rs:20-22`) |

H6 headset (`041e:3255`) and E1 (`041e:323b`) use unrelated tiny protocols and are out of scope.

## 14. G6 in detail (the only model that is nearly a table entry)

Same as the G8:

- Frame grammar, ACK frame and status codes `00 / 80 / 81 / 83`
  (`RizeCrime_linuxblaster_control/UsbProtocol.md:83-91`, `137-156`).
- Float write `5a 12 07 01 96 <id> <f32>` and read `5a 11 03 01 <ns> <id>` with reply
  `5a 11 08 01 00 …` (`Kaan88_mdmix/doc/protocol.md:337-344`). This is independent support for the G8
  single read in 3.2.
- Parameter table of namespace `0x96`: Surround `00/01`, Dialog+ `02/03`, Smart Volume `04/05/06`,
  Crystalizer `07/08`, equaliser `09`, pre-amp `0a`, bands `0b…14` at 31 Hz to 16 kHz, Bass `18/19`
  (`Kaan88_mdmix/doc/protocol.md:134-151`, `176-183`; `RizeCrime_linuxblaster_control/UsbProtocol.md:573-619`).
- Firmware query `5a 07 01 02`, output set/query, Scout frame, Direct Mode `5a 39 03 00 05 <v>` with
  re-enumeration (about 2.5 s, also when the value does not change)
  (`Kaan88_mdmix/doc/protocol.md:64-122`; `netherguy4_soundblaster-g6-output/docs/handoff/ARCHITECTURE.md:155-163`).
- Unsolicited dumps, output notifications and `5a 6e 02 01`
  (`RizeCrime_linuxblaster_control/UsbProtocol.md:548-562`, `895-926`).

Different from the G8:

| topic | G6 | source |
|---|---|---|
| HID usage page | `FF00` (G8: `FF01`) | `netherguy4_…/ARCHITECTURE.md:103-116` |
| Switch state read | `5a 39 01 01` | `Kaan88_mdmix/doc/protocol.md:93-122` |
| SBX master | a real switch: `5a 26 05 07 01 00 <v>` | `Kaan88_mdmix/doc/protocol.md:153-166` |
| Coupling | equaliser on switches SBX on; SBX off switches the equaliser off | `Kaan88_mdmix/doc/protocol.md:160-172` |
| Effect levels | stored **per output** in the device; re-read after an output change | `Kaan88_mdmix/doc/protocol.md:64-89` |
| Pre-amp range | ±6 dB in 0.5 steps per the device's own range dump (type `0x15`) | `RizeCrime_linuxblaster_control/UsbProtocol.md:295-314` |
| Lighting | RGB ring through type `0x3a` | `Kaan88_mdmix/doc/protocol.md:268-284` |
| Extras | DAC filter (`0x6c`), microphone boost (`0x3c`) | `Kaan88_mdmix/doc/protocol.md:124-128`, `195-210` |
| Cold start | the control endpoint may stay silent after a cold boot until a USB reset | `RizeCrime_linuxblaster_control/src/lib.rs:128-140` |

Disagreements between G6 projects:

- **"Commit" frame.** Two projects send every write as the `0x12` frame followed by `5a 11 03 01 <ns> <id>`
  and call the second one a commit (`Kaan88_mdmix/doc/protocol.md:38-43`). Another says the write alone
  is enough and the second frame is just a read (`RizeCrime_linuxblaster_control/UsbProtocol.md:267-291`).
  The G8 projects send the write alone. Reading it as "write, then optional read-back" satisfies all.
- **Parameter `0x96:0x17`**: bass crossover in Hz (`Kaan88_mdmix/doc/protocol.md:134-151`) or
  "surround distance" (`RizeCrime_linuxblaster_control/UsbProtocol.md:295-314`). The G8 and X7 sources
  say crossover.

## 15. What a device profile must contain

Derived from the differences above. One table row per model:

| field | G8 | G6 | why it is needed |
|---|---|---|---|
| USB vendor / product id | `041e:329b` | `041e:3256` | match |
| control channel match | HID, vendor usage page (`FF01`), 64-byte in and out reports | same with `FF00` | find the interface without trusting its number; accept any `FFxx` page plus 64/64 sizes, with the expected page as a tie-breaker |
| transport kind | `hid_set_report` | `hid_set_report` | others: `hid_interrupt_out`, `serial_unlock` (not in table form, see 16) |
| frame size / padding | 64, zero padded | same | serial devices are variable length |
| firmware query and text offset | `5a 07 01 02`, offset 3 | same | X4 and Katana V2 use `5a 09 01 02`, offset 5 |
| output codes | speakers `02`, headphones `04` | same | X4 `01/04`, Katana V2 `02/24`; trailing zero bytes on serial devices |
| output query / confirm form | `5a 2c 01 01` → `5a 2c 05 01 <code>` | same | |
| switch-state read frame and bit map | `5a 39 05 01 20 00 00 00`; bits 5, 13, 14, 17, 28 | `5a 39 01 01`; own bits | differs per model |
| list of `0x39` feature bits that exist | Direct 5, optical direct 13, LED 14, energy 17, volume sync 28 | Direct 5, optical direct 13, ring 14, plus 10 | |
| bits that re-enumerate | 5 | 5 | X1: bit 26 |
| re-enumeration budget | 0.1 s to drop, up to 5 s back | about 2.5 s | timeouts |
| button ids for type `0x26` | Scout 2 | SBX 1, Scout 2 | |
| master switch kind | batch of six parameter switches | one `0x26` frame | |
| parameter table: name → (namespace, id, kind, min, max, step) | section 3.3 | same ids, pre-amp ±6 | Katana uses other ids for three effects |
| equaliser band count and centre frequencies | 10; 31 Hz … 16 kHz | same | |
| coupling flags | none known | equaliser↔SBX | what to re-send or re-read after a write |
| state scope | one set for both outputs | levels per output | whether to re-send or re-read after an output change |
| unsolicited frame types to expect | `11`, `2c`, `6e`, `1a` | `11`, `26`, `2c`, `6e` | parser must not treat them as errors |
| settle time after mount | 1.5 s | unknown; cold-start quirk | |
| forbidden frames | section 9 | type `53`, `6d`, `9b` | safety |
| optional feature blocks | none | lighting, DAC filter, microphone boost | small per-feature encoders selected by flag |

With this table the **G6 is a data entry** (plus the optional lighting encoder if wanted). Every value
in the G6 column still needs one confirming run with the descriptor logger on a real unit.

## 16. Models that need more than data

| model | what is missing | size of the work |
|---|---|---|
| Katana (first model) | Probably the same transport. Unknown: whether writes use SET_REPORT or an interrupt OUT endpoint; exact layout of its parameter write. Needs its own parameter ids, input select (`0x9c`), profile select (`0x1a`), lighting. | Small: add "interrupt OUT if the interface has one, else SET_REPORT" to the transport, then data. Hardware needed to confirm. |
| X4, Katana V2 / V2X, X1 | A different transport: USB serial (CDC-ACM host driver), a text handshake that answers an encrypted challenge, then a byte stream that must be cut into frames. The frame contents after that are the familiar ones, so the command layer and most of the profile table can be reused. | Large: new transport module. The handshake needs secret bytes that the existing projects extracted from the vendor's software; **publishing or shipping them is a legal question for the owner, not a technical one.** This document does not reproduce them. |
| X7 | Same HID transport, different command set and big-endian numbers, 16-byte input reports (larger config of the input side is not needed, but the parser is different). | Medium: its own encoder/decoder behind the same transport. |
| G5, X3, X5, G3, G1, GC7, Katana SE, G6X | No public protocol information at all. | Unknown. First step is the descriptor logger on a real unit; a guess by product generation (older ones HID, newer ones serial) is only a guess. |

Architecture consequence: keep three layers apart from day one — **transport** (how 64 bytes or a byte
stream reach the device), **codec** (`5A` frames, ACK matching), **profile** (ids, codes, flags). Then
the G6 is data, the first Katana is data plus a small transport option, the serial family is one new
transport, and the X7 is one new codec.
