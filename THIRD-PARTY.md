# Third-party work

Parts of the built firmware:

| Work | Licence | Used for |
|---|---|---|
| [pico-sdk](https://github.com/raspberrypi/pico-sdk) 2.3.1, © Raspberry Pi (Trading) Ltd. | BSD-3-Clause | the chip |
| [TinyUSB](https://github.com/hathach/tinyusb) 0.22.0, © Ha Thach | MIT | USB host |
| [lwIP](https://savannah.nongnu.org/projects/lwip/), © Swedish Institute of Computer Science and others | BSD-3-Clause | TCP/IP |
| [cyw43-driver](https://github.com/georgerobotics/cyw43-driver), © George Robotics Pty Ltd | its `LICENSE.RP`: only with Raspberry Pi chips | Wi-Fi |

Their full licence texts are in the source trees that `tools/build.sh` fetches.

Sources of the facts about the card, collected with references in [docs/PROTOCOL.md](docs/PROTOCOL.md):

- [g8-companion-linux](https://github.com/Real-Serph/g8-companion-linux), MIT, © 2026 Real-Serph. The values of the
  first sound modes (Movies, Games, Music, Footsteps) come from its default profiles.
- [blaster-g8](https://github.com/scandinave/blaster-g8), MIT.
- [Sound-Blaster-G8-Control](https://github.com/Xardas78/Sound-Blaster-G8-Control), GPL-3.0. Only facts about the device
  were taken, no code and no text.

The MIT notice of g8-companion-linux:

> Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
> documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
> rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
> persons to whom the Software is furnished to do so, subject to the following conditions: The above copyright notice and
> this permission notice shall be included in all copies or substantial portions of the Software. THE SOFTWARE IS PROVIDED
> "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
> MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
> HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
> ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
