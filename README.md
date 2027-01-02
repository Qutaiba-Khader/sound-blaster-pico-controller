![Sound Blaster - Pico Controller: the page on a phone](docs/pictures/banner.png)

# Sound Blaster - Pico Controller

A Raspberry Pi **Pico W** that lets you control a **Creative Sound Blaster G8** from your phone: equalizer, effects, volume,
output and sound modes. Plug it into the card, open a page, done. No PC, no app, no account, no cloud.

It is made for a G8 that stands at a TV or a console, where no computer is there to run Creative's software. The Pico only
sends commands: the sound does not go through it.

> Runs on a real G8 since 2 January 2027 (version 0.4.1). What nobody has confirmed yet is listed in
> [What is not proven yet](#what-is-not-proven-yet).

## The page

| Home | Equalizer | Change the curve |
|---|---|---|
| ![Home: volume, output and sound modes](docs/pictures/home.png) | ![Equalizer: the curve in use](docs/pictures/eq.png) | ![Ten bands to move with a finger](docs/pictures/curve.png) |
| **Presets** | **Effects** | **Links for buttons** |
| ![Ready presets and your own](docs/pictures/presets.png) | ![Surround, Crystalizer, Bass, Smart Volume, Dialog+](docs/pictures/fx.png) | ![Addresses for a remote-control button](docs/pictures/links.png) |

The pictures come from the simulator, which runs the same page and the same code as the Pico.

## What it does

**Sound**

- 10-band equalizer with seven ready presets and up to 12 of your own. You hear a change at once. When you leave the window it
  asks for a name and saves a new preset, never over another one.
- Surround, Crystalizer, Bass, Smart Volume, Dialog+, Scout Mode, Direct Mode, Dolby range.
- Sound modes, which are effects and equalizer together: five ready ones and up to seven of your own. They are kept on the Pico,
  because the card keeps only the one in use. The ready ones cannot be changed or deleted.
- Headphones or speakers, volume, and the logo light.

**Control**

- Shows what was changed on the card itself with its knob and buttons.
- Plain links such as `http://soundblaster.local/profile/next`, for a remote-control app or a home automation system. All of
  them are in [docs/LINKS.md](docs/LINKS.md).

**Care**

- Updates over Wi-Fi, and the old version comes back by itself if the new one does not work.
- Leaves the card's settings alone when it starts. It only repeats your last Dolby and Scout choice (Dolby starts as Normal),
  because the card cannot be asked for them.
- Sends only commands that are known to be safe.

## What you need

- A Raspberry Pi Pico W (RP2040). The Pico 2 W is not supported yet.
- A Sound Blaster G8.
- A 5 V / 2 A power supply, and a micro-USB OTG adapter with a USB-A to USB-C cable.
- Two soldered wires, because the Pico cannot power a card by itself.

![Wiring: the supply's red wire to pin 40, black to pin 38; the Pico's USB socket through an OTG adapter to the card's USB-1](docs/wiring.png)

Read [docs/WIRING.md](docs/WIRING.md) before you solder.

## First installation

1. Download `sound-blaster-pico-controller-<version>.uf2` from the
   [Releases page](../../releases), or [build it](#building).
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

## How it works

```
phone  -- Wi-Fi -->  Pico W  -- USB, commands only -->  Sound Blaster G8  <-- HDMI ARC, the sound --  TV
```

The Pico is the USB host and speaks the card's own command language. The firmware is plain C. Everything that decides something
lives in `core/` without any hardware in it, so the same code runs on the Pico, in the tests and in a simulator on your
computer. The page is a single HTML file without any library.

Each version is tested against a pretend G8: a missing, slow or silent card, power cuts at every step of saving and updating,
broken updates, wrong passwords, random requests and random presses. The installation file itself is started on an emulated
Pico. [docs/DEVELOPING.md](docs/DEVELOPING.md) has the details.

## Building

```
tools/build.sh          # needs cmake, ninja, python3, git, arm-none-eabi-gcc; result in build/pico/
test/run.sh             # the tests, on this computer
test/sim.sh             # the whole device on this computer: http://localhost:8080
```

Built with pico-sdk 2.3.1, TinyUSB 0.22.0 and GCC 10.3.

| Document | About |
|---|---|
| [DEVELOPING](docs/DEVELOPING.md) | the parts, the reasons and the tests |
| [PROTOCOL](docs/PROTOCOL.md) | what is known about the card's commands, with sources |
| [ADDING-A-DEVICE](docs/ADDING-A-DEVICE.md) | how to add another Sound Blaster |
| [USB-HOST-NOTES](docs/USB-HOST-NOTES.md) | the Pico as a USB host |

## Thanks

To the people who worked out how the G8 talks: [g8-companion-linux](https://github.com/Real-Serph/g8-companion-linux),
[blaster-g8](https://github.com/scandinave/blaster-g8) and
[Sound-Blaster-G8-Control](https://github.com/Xardas78/Sound-Blaster-G8-Control). See
[THIRD-PARTY.md](THIRD-PARTY.md).

## Licence

[MIT](LICENSE). Unofficial: not made, supported or approved by Creative Technology. "Sound Blaster" is their trademark and is
used here only to say which device this talks to. Use it at your own risk.
