# How it is built

```
web/index.html      the page: one file, no library, packed into the firmware
core/               everything that decides something. Plain C, no hardware, no waiting, no memory allocation
  model             what a card can do, as a table
  proto             the bytes of one command or answer
  uac               finds the card's volume control in its USB description
  ctl               wishes and facts: keeps what you want and what the card said, and sends the difference, one at a time
  profiles, store   sound modes and settings, and how they survive a power cut
  wifi, hotspot     when to join, when to open the own Wi-Fi; the answers a phone needs there
  http, app         requests, links and the JSON for the page
  image             updates: checking, installing, going back
  record            the last events, for the problem report; survives a crash
platform/pico/      the Pico W behind core/port.h: USB host, radio, web server, flash, main loop
boot/               the bootloader: installs an update or takes it back, then starts the application
test/               a pretend G8, the tests, the simulator, the page test, the chip emulator test
```

The core never calls the hardware itself. It gets a handful of functions (`core/port.h`) and the time, so the same code
runs on the Pico, in the tests with a clock that jumps, and in the simulator.

## Why it works the way it does

- **Wishes instead of a queue.** Ten taps on + leave one wish: the last value. Nothing piles up while the card is away, and
  a command that got no answer is sent again only while its value is still wanted.
- **One command at a time**, and the next only after the answer. Direct Mode makes the card leave the bus and come back;
  the wishes wait for it.
- **Nothing is sent at the start except questions, and the last Dolby and Scout choice, which the card cannot be asked for.** The card keeps its own settings; the Pico does not impose its own.
- **Only known-safe commands.** There is no way to send raw bytes from the page. Four unanswered commands in a row, and it
  stops until the card's power was cut.

## Tests

| Command | Checks |
|---|---|
| `test/run.sh` | the core against the pretend card, with the address and undefined-behaviour checkers on |
| `test/sim.sh 8081 &` then `test/page.mjs` | the real page in a real browser against the simulator |
| `test/fuzz.py`, `test/monkey.mjs` | random requests, and random presses on the page, against the simulator |
| `test/boot.mjs` | the real installation file on an emulated RP2040: first start, update, going back |

The simulator has extra addresses to cause trouble: `/sim/unplug`, `plug`, `knob`, `button`, `deaf`, `wedge`, `heal`, `crashed`.

What they cover: the exact bytes of every command; fast taps and their order; the card missing, slow, silent, refusing or
losing answers at every step of a sound-mode change; a hung card; Direct Mode round trips from 0.3 to 4.5 seconds; changes
made on the card itself; broken USB descriptions; the clock running over after 49 days; a power cut at every single step of
saving settings and of installing an update; wrong, damaged and cut-off update files; a wrong Wi-Fi password, a router that
disappears and returns, a radio that does not answer; random and hostile network packets; requests from foreign websites.

None of them replaces a real G8.

## Flash and memory

| Address | Size | Content |
|---|---|---|
| 0 | 16 KB | bootloader |
| `0x004000` | 640 KB | application |
| `0x0A4000` | 640 KB | the update that was just received |
| `0x144000` | 640 KB | the version before |
| `0x1E4000` | 8 KB | state of an update |
| `0x1F4000` | 32 KB | settings, written in turn to spare the flash |

The top 24 KB of the RAM hold the recorder, which neither the bootloader nor the start-up code clears.

Three crashes in a row start the firmware with USB switched off, so that the page stays reachable for an update or a report.
