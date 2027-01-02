# Sound Blaster - Pico Controller

Turns a Raspberry Pi **Pico W** into a small Wi-Fi remote control for a **Creative Sound Blaster G8**. Connect the Pico to
the card, open a page on your phone, and change the equalizer, the effects, the output and the sound modes. No PC, no
app, no cloud.

It is for a card that gets its sound from somewhere else, such as a TV over HDMI ARC, where no computer is there to run
Creative's software. The Pico only sends commands: the sound does not go through it.

> **State: 0.4.1.** First run on a real G8 on 2 January 2027: the Pico finds the card, reads its settings and its volume, and
> updates itself over Wi-Fi. Still open: everything in [What is not proven yet](#what-is-not-proven-yet).

Unofficial. Not made, supported or approved by Creative Technology. "Sound Blaster" is their trademark and is used here
only to say which device this talks to. Use it at your own risk.

| Home | Equalizer | Presets | Effects |
|---|---|---|---|
| ![Home](docs/pictures/home.png) | ![Equalizer](docs/pictures/eq.png) | ![Presets](docs/pictures/presets.png) | ![Effects](docs/pictures/fx.png) |

## What it does

- 10-band equalizer with seven ready presets and up to 12 of your own. A change is heard at once; leaving the window asks for a
  name, and it is always saved as a new preset, never over another one.
- Surround, Crystalizer, Bass, Smart Volume, Dialog+, Scout Mode, Direct Mode, Dolby range, logo light.
- Headphones or speakers; volume, if the card offers it over USB.
- Sound modes (effects and equalizer together): five ready ones and up to seven of your own. They are kept on the Pico, because
  the card keeps only the one set in use. The ready ones cannot be changed or deleted.
- Shows what was changed on the card itself with its knob and buttons.
- Plain links for buttons, for example `http://soundblaster.local/profile/next`, for a remote-control app or a home
  automation system: see [docs/LINKS.md](docs/LINKS.md).
- Updates from the page, and goes back to the old version by itself if the new one does not work.
- Changes nothing on the card when it starts, except that it repeats your last Dolby and Scout choice (Dolby starts as Normal).

## What you need

- A Raspberry Pi Pico W (RP2040). The Pico 2 W is not supported yet.
- A Sound Blaster G8.
- A 5 V / 2 A power supply, and a micro-USB OTG adapter with a USB-A to USB-C cable.
- Two soldered wires: [docs/WIRING.md](docs/WIRING.md). The Pico cannot power a card by itself.

## First installation

1. Download `sound-blaster-pico-controller-<version>.uf2` from the Releases page, or [build it](#building).
2. Before wiring the 5 V supply: hold the **BOOTSEL** button on the Pico, plug it into a computer, let go. A drive
   called `RPI-RP2` appears. Copy the file onto it. The Pico restarts by itself.
3. Wire it as in [docs/WIRING.md](docs/WIRING.md) and switch the supply on. The light blinks slowly.
4. On your phone, join the Wi-Fi **`SoundBlaster-1234`** (the digits are different on every Pico), password **`12345678`**.
   The page opens by itself; if not, open `http://192.168.73.1`.
5. Choose your Wi-Fi and type its password. The page then shows the address to use from now on, and
   `http://soundblaster.local` works on most phones. The Pico's own Wi-Fi goes away once you used the new address.

Only 2.4 GHz Wi-Fi: the Pico W has no 5 GHz.

## Changing the Wi-Fi

**Settings → Wi-Fi** lists the networks around. If the new one does not work, the Pico goes back to the one before it.

If you cannot reach the page any more (new router, new password): the Pico opens its own Wi-Fi again by itself when it
cannot join, or **hold BOOTSEL for 5 seconds** while it runs. What you saved stays.

## The light on the Pico

| Light | Meaning |
|---|---|
| slow blinking | its own Wi-Fi is on |
| fast blinking | joining your Wi-Fi |
| two short flashes, pause | online, but no working card |
| steady | all is well |

## Updating

**Settings → Update → Choose an update file**, and take the file whose name ends in `-update.bin`. A damaged or wrong file
is refused. If the new version does not start three times, or nobody can reach its page within 5 minutes of each start,
the version before it comes back. So keep the page open until it has returned by itself.

## When something does not work

- *The sound card does not answer*: switch the supply off for 30 seconds. A G8 can hang after a command it does not
  like, and only losing its power clears that. The firmware sends only commands known to be safe, and stops by itself
  after four unanswered ones.
- *Changes have no effect*: see whether Direct Mode is on. It sends the sound past every effect.
- **Settings → Problem report** downloads a text file with the last commands and answers and the card's USB description. It
  contains no Wi-Fi names, passwords or serial numbers. Attach it to an issue.

## What is not proven yet

- That the equalizer and the effects act on sound that arrives over **HDMI ARC**. Creative's own software offers them for
  the device as a whole, but none of the sources says it for ARC.
- That changing the volume over USB is heard. The card offers it; if another card does not, the page hides the dial.
- The G8's second USB port (USB-2). Use USB-1.
- How well the Pico's own Wi-Fi and your Wi-Fi run side by side. It has one radio, and both are on only during setup.

## Security

Made for a home network. Anybody on your Wi-Fi can open the page, as with most such devices, and the password of the
Pico's own Wi-Fi is the same for everybody, so that Wi-Fi is only on when it is needed. Wi-Fi, updates and
your sound modes can only be changed by the page itself, not by another website through your browser. The plain links are
open to everything on your network by design, and another website could use them too: the worst it can do is change the
sound or the volume. Do not open the Pico to the internet.

## Building

```
tools/build.sh          # needs cmake, ninja, python3, git, arm-none-eabi-gcc; result in build/pico/
test/run.sh             # the tests, on this computer
test/sim.sh             # the whole device on this computer: http://localhost:8080
```

Tested with pico-sdk 2.3.1, TinyUSB 0.22.0 and GCC 10.3. [docs/DEVELOPING.md](docs/DEVELOPING.md) explains the parts,
[docs/ADDING-A-DEVICE.md](docs/ADDING-A-DEVICE.md) how to add another Sound Blaster, and
[docs/PROTOCOL.md](docs/PROTOCOL.md) what is known about the card's commands.

## Thanks

To the people who worked out how the G8 talks: [g8-companion-linux](https://github.com/Real-Serph/g8-companion-linux),
[blaster-g8](https://github.com/scandinave/blaster-g8) and
[Sound-Blaster-G8-Control](https://github.com/Xardas78/Sound-Blaster-G8-Control). See
[THIRD-PARTY.md](THIRD-PARTY.md).

MIT licence.
