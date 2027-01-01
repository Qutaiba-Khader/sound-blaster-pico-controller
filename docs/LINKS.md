# Links

Opening one of these addresses does what it says. They are plain GET requests, so that anything that can open a web
address can use them. Put `http://soundblaster.local` or the Pico's IP address in front.

| Link | Does |
|---|---|
| `/profile/movies`, `/profile/2`, `/profile/next`, `/profile/previous` | switches to a sound mode, by name (spaces as `-`) or number |
| `/output/toggle`, `/output/headphones`, `/output/speakers` | |
| `/scout/toggle`, `/scout/on`, `/scout/off` | the same for `direct`, `logo`, `eq`, `bass`, `surround`, `crystalizer`, `smart`, `dialog` |
| `/bass/40`, `/bass/up`, `/bass/down` | level 0 to 100, the same for the other four effects |
| `/volume/30`, `/volume/up`, `/volume/down` | if the card offers its volume |
| `/band0/-3` … `/band9/2`, `/preamp/0` | decibels, −12 to 12; band 0 is 31 Hz, band 9 is 16 kHz |

`/mode/…` is the same as `/profile/…`. Wi-Fi, updates and deleting are not reachable by links.

`GET /api/state` returns everything as JSON. What the page itself uses (`POST /api/set?bass=40&bass_on=1` and so on) needs
the header `X-SB: 1`; see `core/app.c`.
