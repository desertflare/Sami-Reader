# Third-party code

## Xteink X3 display support

The X3 display driver (`platforms/esp32/epd_x3.h`) — the UC8253 and UC8279
refresh flows, their waveform tables (LUTs), the controller init sequences and
the controller probe — is ported from:

- **PapyriX** (https://github.com/bigbag/papyrix-reader), MIT License,
  Copyright (c) 2026 Pavel Liashkov
- **FreeInk SDK** waveform data and stock-protocol probe, as vendored by
  PapyriX (`lib/EInkDisplay/FREEINK_LICENSE`), MIT License,
  Copyright (c) 2026 FreeInk

MIT License text for both:

```
Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

The X3 hardware details (pins, battery gauge, SD power switch) also follow
PapyriX's board profiles and an X3 display-driver analysis by CrazyCoder
(https://gist.github.com/CrazyCoder/82fec0bbd0e515dcc237d3db7451ec6f).

## Xteink X4 Classic and X4 Pro support

The X4 Classic and X4 Pro support — the pins and power sequences in
`platforms/esp32/board.h` and `main.cpp`, the display-controller probes and
panel IDs, and the UC8179/UC8279 command sequences in
`platforms/esp32/epd_xteink_s3.h`, the SD card power cycle in `sdcard.h`,
the CW2017 fuel gauge registers in `runtime.h`, and the GT911 touch panel
bring-up and registers in `touch.h` — is ported from the **FreeInk SDK**
(https://github.com/Free-Ink/freeink-sdk), MIT License (text above),
Copyright (c) 2026 FreeInk: its `XTEINK_X4_CLASSIC` and `XTEINK_X4_PRO`
board profiles, `XteinkDetect`, `Uc8179Driver`, `Uc8279X4Driver`,
`InputManager`, `PowerManager` and `BatteryMonitor`.

## Boox Picco support

The Boox Picco support — the pins, power rail, power latch and sleep holds in
`platforms/esp32/board.h` and `main.cpp`, the panel identification (user-ID
and version reads), the SSD1677 init tables and refresh sequences for the
YRD0426, DEPG0397 and OPM040B3 panels and the SSD2677 init table, pixel
packing and refresh flow for the SE0400NQW47 panel in
`platforms/esp32/epd_picco.h`, the panel waveform tables in
`platforms/esp32/epd_picco_luts.h`, the TMA525C touch protocol in `touch.h`,
the SGM41562 charger set-up and front-light registers in `picco_i2c.h`, the
battery voltage tables in `runtime.h`, and the stock partition layout in
`platforms/esp32/picco_16MB.csv` — is ported from the **FreeInk SDK**
(https://github.com/Free-Ink/freeink-sdk), MIT License (text above),
Copyright (c) 2026 FreeInk: its `PICCO` board profile, `Ssd1677Driver`,
`Ssd2677Driver`, `Ssd1677Luts.h`, `Ssd2677Luts.h`, `InputManager`,
`PowerManager`, `BatteryMonitor` and `FrontlightManager`, which recovered
these details from the Picco's stock firmware. The partition layout matches
CrossPoint's `partitions_picco.csv`
(https://github.com/crosspoint-reader/crosspoint-reader, MIT License).

## Reader fonts: Literata and Atkinson Hyperlegible

`resources/fonts/literata.*` and `resources/fonts/atkinson.*` are bitmap
renderings (made by `tools/make_extra_fonts.py`) of:

- **Literata** (https://github.com/googlefonts/literata), Copyright 2017 The
  Literata Project Authors, cut at optical size 10 in Regular, Italic, Bold
  and Bold Italic.
- **Atkinson Hyperlegible** (https://github.com/googlefonts/atkinson-hyperlegible),
  Copyright 2020 Braille Institute of America, Inc.

Both are licensed under the SIL Open Font License 1.1; the full licence texts
are in `resources/fonts/Literata-OFL.txt` and
`resources/fonts/AtkinsonHyperlegible-OFL.txt`.
