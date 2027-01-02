# Adding another Sound Blaster

Many of Creative's external cards speak the same language as the G8: reports that start with `5a` on a vendor HID
interface. For such a card, adding it means adding data.

1. **Connect it.** The page says which device it found and that it cannot control it yet. The firmware sends nothing to an
   unknown card; it only listens. Download **Settings → Problem report**: it contains the card's USB description.
2. **Compare it with [PROTOCOL.md](PROTOCOL.md)**, above all its section on other models, and with an open project for that
   card. Use only commands that somebody has shown to work on *that* model. A guessed command can hang a card until it
   loses its power.
3. **Write a table** like `g8` in `core/model.c`: one line per setting, with its kind, number and range. A setting the card
   does not have is left out, and its control disappears from the page. Add an `sb_model` with the USB numbers and the
   control interface, and put it into `models[]`.
4. **Teach the pretend card** in `test/fake.c` the differences, and add a test to `test/test.c`.
5. **Try it on the card**, with the report open.

What the table cannot express yet:

- **G6** (`041e:3256`): its vendor usage page is `FF00` instead of `FF01`, and the switches are read with another request.
- **X4, Katana V2, X1**: a serial port with an encrypted unlock in place of the HID interface. Not supported, and no key is
  in this repository.

# Sound over USB, later

The Pico only controls. Playing sound through it would be a new module beside `core/ctl.c`, with its own USB class driver
in `platform/pico/`; nothing in `core/` would have to change, because the control channel stays as it is. TinyUSB 0.22 has
isochronous transfers for the RP2040 as a host, but this project found no proof that they work well enough for sound.
[USB-HOST-NOTES.md](USB-HOST-NOTES.md) has the numbers.
