# Wiring

```
 5 V / 2 A supply                 Pico W (USB socket at the top, parts facing you)
   + (red)   ------------------->  pin 40  VBUS   first pin on the right
   - (black) ------------------->  pin 38  GND    third pin on the right
                                   pin 39 stays free

 Pico W micro-USB  -- OTG adapter -- USB-A to USB-C cable -->  G8, port USB-1

 TV  -- HDMI (ARC) -->  G8          the sound goes its usual way, not through the Pico
```

The same as a drawing, in Arabic: [wiring.png](wiring.png).

- A Pico that is a USB *host* does not make 5 V; it has to get them on VBUS (Raspberry Pi Pico W datasheet, "If you are
  using Pico W in USB host mode … you must power Pico W by providing 5 V to the VBUS pin"). The same 5 V then reach the
  card through the USB socket.
- The G8 is rated 5 V / 1 A. The Pico W adds little. Take a supply of 2 A, and short, thick wires.
- Check plus and minus with a meter before connecting. Reversed wires destroy the Pico and can destroy the card.
- **Never connect the Pico to a computer while the 5 V supply is connected.** Both would feed the same wire. To install by
  USB, unplug the supply first. Updates from the page need no cable.
- The OTG adapter is needed: it makes the cable end a host end.
