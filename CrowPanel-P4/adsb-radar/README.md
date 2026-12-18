# adsb-radar

A standalone ADS-B aircraft radar for the CrowPanel Advanced ESP32-P4 (7", 9" and 10.1"). An RTL-SDR dongle connects to the panel's own USB port through a powered hub; the P4 streams 2 MS/s from it, decodes the 1090 MHz signals itself and draws the planes on a map. No PC, Pi or network needed.

![adsb-radar running on a CrowPanel Advanced 10.1" with 13 aircraft](screenshot.png)

## What you see

- **Radar (left, 600x600):** north-up scope over an offline map from the SD card, three range rings labelled in nautical miles, each plane as an arrow pointing along its track with its callsign and flight level. Planes not heard for 20 s are dimmed.
- **Panel (right):** receiver and tuner, aircraft count, messages per second, total messages, sample rate and decoder CPU, then the 14 nearest aircraft (flight, altitude, speed, distance).
- **ZOOM + / -** (top left): one map zoom level per press.
- **GAIN + / -** (next to zoom): steps through the tuner's gain table. The value is shown under the buttons (`--` when no dongle is connected). It starts at maximum gain; turn it down if a good outdoor antenna overloads the receiver (lots of bad messages, few good ones).
- **Tap a plane:** highlights it, moves it to the top of the table and shows a detail line (callsign, ICAO address, flight level, speed, track, climb rate, distance). Tap empty map to clear.
- With no dongle attached it shows labelled DEMO traffic so you can check the screen.

## Which boards it runs on

The CrowPanel Advanced ESP32-P4 comes in 7", 9" and 10.1". All three are 1024x600, and Elecrow's own code for them uses the same display controller (EK79007), the same timing and the same backlight, touch and SD card pins, so one firmware covers all three sizes. What matters is the board's **hardware version**, because V2.0 moved to a newer ESP32-P4 chip that can't run firmware built for the old one:

| Board | Chip revision | Firmware | Status |
|---|---|---|---|
| 10.1" V1.x | v1.x | `adsb-radar.bin` | Tested |
| 7" and 9" V1.x | v1.x | `adsb-radar.bin` | Should work (same hardware), not tested yet |
| Any size V2.0 | v3.x | `adsb-radar-v2.bin` | Built for the new chip, not tested yet: Elecrow hasn't published V2.0 example code, so it assumes V2.0 kept the same display and pins |

To check yours: the version is printed on the board, or flash either bin and look at the serial log at boot, which prints `Chip rev: v1.3` (use `adsb-radar.bin`) or `Chip rev: v3.x` (use `adsb-radar-v2.bin`). The wrong bin simply won't start; flashing the right one fixes it.

## What you need

- CrowPanel Advanced ESP32-P4, 7", 9" or 10.1" (see above)
- An RTL-SDR dongle (RTL2832U with an R820T/R828D, E4000, FC0012, FC0013 or FC2580 tuner). Tested with a Hacker Gadgets Mini RTL-SDR (R820T).
- A **powered USB hub** between the panel and the dongle. The panel's native USB-C port (J16) doesn't supply 5 V. See the [board README](../README.md).
- A 1090 MHz antenna. The small whip that comes with most dongles works indoors but only out to roughly 20-60 nm; a proper 1090 antenna up high with a clear view of the horizon gets 150-250 nm.
- A microSD card (FAT32) for the map tiles. The radar works without one, just with no map.

### What I used

| Part | Link |
|---|---|
| CrowPanel Advanced 10.1" ESP32-P4 (V1.2) | [Elecrow](https://www.elecrow.com/crowpanel-advanced-10-1inch-esp32-p4-hmi-ai-display-1024x600-ips-touch-screen-wifi-6.html?idd=5) |
| Hacker Gadgets Mini RTL-SDR dongle (R820T) | [Hacker Gadgets](https://hackergadgets.com/products/mini-rtl-sdr-dongle) |
| Sabrent 4-port powered USB hub | [Amazon](https://www.amazon.com/dp/B00TPMEOYM) |

### Wiring

The dongle needs more power than the panel's USB port gives, so everything goes through the powered hub:

1. Plug the RTL-SDR into the hub.
2. Plug the hub's upstream cable into the panel's native USB-C port (J16).
3. Run a cable from another port on the hub to the panel's "UART" USB-C port (J1). That powers the panel from the hub, so the whole thing runs off the hub's power supply.

To flash or read the serial log, plug J1 into your computer instead.

The dongle can be unplugged and plugged back in while it runs. If the hub doesn't come up after a reset, the firmware power cycles the USB port by itself (up to 3 times).

## Map tiles

The map is standard XYZ PNG tiles (256x256, Web Mercator) read from the SD card at:

```
/maps/<style>/<zoom>/<x>/<y>.png
```

The firmware uses the style folder named in the config (`dark-matter` by default). If that folder isn't there it uses the first folder it finds in `/maps`. It picks the zoom that fits the range rings; if that zoom isn't on the card it stretches the deepest level it has.

### Starter packs (whole world, zoom 1-6)

Ready-made packs from AK-REX, the same ones the Meshtastic device UI uses:

| Style | Download |
|---|---|
| Atlas | https://images.ak-rex.com/download/atlas.zip |
| Dark Matter (brown) | https://images.ak-rex.com/download/dark-matter-brown.zip |
| OSM | https://images.ak-rex.com/download/osm.zip |
| Positron | https://images.ak-rex.com/download/positron.zip |

They already contain the `maps/<style>/` folders: unzip them to the root of the SD card. They only go to zoom 6 (about 2.4 km per pixel), so at radar ranges the map is stretched and blurry. Good for a first test, but get detail tiles for your area too.

### Detail tiles for your area (zoom 7-10)

The radar normally sits at zoom 8-10, so for a sharp map download your own area from Oxed's tile downloader:

1. Go to https://download.tiles.coalition.space (free, runs in the browser, no account).
2. Pick a style (OSM Bright, Dark Matter, Positron or Toner).
3. Pick your area (draw a box or choose a region, for example a US state) and zoom levels 0 to 10. A whole state at 0-10 is only a few hundred tiles.
4. The zip has the `<zoom>/<x>/<y>.png` folders at its root. Make a folder for the style on the card and unzip into it, for example `/maps/dark-matter/`.

Keep the style folder name matching `ADSB_MAP_STYLE` (or leave only one style on the card). Zoom 11-12 also works if you download it; the zoom buttons go from 3 to 12.

Map credits are shown in the corner of the radar for the known styles. Map data is (c) OpenStreetMap contributors; check the style's own terms before sharing tiles.

## Settings

`idf.py menuconfig` -> **CrowPanel ADS-B** (the prebuilt bin uses these defaults):

| Setting | Default | What it does |
|---|---|---|
| `ADSB_HOME_LAT_E6` / `ADSB_HOME_LON_E6` | 0 / 0 | Your location x 1,000,000 (e.g. 28.5 -> 28500000). With 0/0 the radar centres on the traffic it hears and re-centres as it moves; with a location it stays fixed on home |
| `ADSB_RANGE_NM` | 60 | Range used to pick the starting zoom (the radar starts one level closer than this range) |
| `ADSB_MAP_STYLE` | dark-matter | Style folder under `/maps` on the SD card |
| `ADSB_DEMO_TRAFFIC` | y | Show DEMO planes while no dongle is attached |

## Flash the prebuilt firmware

`adsb-radar.bin` (V1.x boards) and `adsb-radar-v2.bin` (V2.0 boards) are the whole firmware in one file (bootloader, partition table and app), built with the default settings below. Flash the one for your board at address 0x0 over the "UART" USB-C port (J1):

```
pip install esptool
esptool.py --chip esp32p4 -p /dev/ttyUSB0 -b 460800 write_flash 0x0 adsb-radar.bin
```

(use `adsb-radar-v2.bin` in place of `adsb-radar.bin` on a V2.0 board)

Or with no install, from Chrome or Edge: open https://espressif.github.io/esptool-js/, connect at 460800, add the bin at offset `0x0` and press Program. Press reset when it's done.

To change the settings (home location, range, map style) build it yourself instead.

## Build and flash

Needs ESP-IDF 5.5 or newer. The first build downloads LVGL, the display, touch and LVGL port components into `managed_components/`.

```
. ~/esp/esp-idf/export.sh
cd adsb-radar
idf.py set-target esp32p4
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

That builds for V1.x boards (chip v1.x). For a V2.0 board (chip v3.x) add the `sdkconfig.defaults.v2` overlay, in a fresh build folder:

```
idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.v2" set-target esp32p4
idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.v2" build
```

To make a single flashable bin like the prebuilt ones: `idf.py merge-bin -o adsb-radar.bin` (it lands in `build/`).

If the screen stays black after flashing, press reset. See the [board README](../README.md).

## Serial log

Every second the log prints a line like:

```
STREAM: 3.99 MB/s (1.997 MS/s of 2.000) blocks=10708 short=0 decode_cpu=27% frames=1235 fixed=233 positions=382 ...
```

`MB/s` should sit at about 4.0 and `short` at 0 (no dropped USB blocks). `frames` are good ADS-B messages, `fixed` the ones repaired by the 1-bit CRC fix, `positions` decoded positions. At boot it also prints a decoder benchmark (1 s of synthetic signal: 100 of 100 frames, about 27% of one core).

## Screenshots

The firmware can send a picture of the screen to a PC over the same USB cable used for flashing (needs `pip install pyserial`):

```
python3 tools/screenshot.py /dev/ttyUSB0 radar.png
```

It sends `shot` to the panel. The panel captures the whole 1024x600 screen, switches the serial port to 460800 for the transfer, sends it with a CRC, and switches back. The picture is taken the moment the script prints `snapshot taken`; the transfer then takes about 30 seconds while the radar keeps running. A damaged transfer is retried automatically.

Opening the serial port can restart the panel. When the script sees that, it waits 25 seconds for planes to come back before taking the picture (change it with a third argument, e.g. `python3 tools/screenshot.py /dev/ttyUSB0 radar.png 60`).

## Decoder test on a PC

The ADS-B decoder is plain C with no ESP dependencies and has a host test against known reference messages:

```
gcc -Icomponents/adsb/include components/adsb/adsb.c test/adsb_test.c -lm -o /tmp/adsb_test
/tmp/adsb_test
```

## Layout

| Path | What it is |
|---|---|
| `main/main.c` | Starts everything; the RTL-SDR task (tune to 1090 MHz, 2 MS/s, gain, stream) and the stats |
| `main/ui.c` | LVGL radar, map tiles, zoom/gain buttons, aircraft table and tap selection |
| `main/display.c` | Display (EK79007, MIPI DSI), backlight and GT911 touch bring-up |
| `main/sdcard.c` | microSD mount at `/sdcard` |
| `main/shot.c` | Screenshot over serial (`shot` command) |
| `tools/screenshot.py` | PC side of the screenshot: requests it and saves a PNG |
| `screenshot.png` | The picture at the top of this README, taken with `tools/screenshot.py` |
| `components/adsb` | ADS-B decoder: demodulator, CRC-24 with 1-bit repair, DF17/18 callsign, altitude, CPR position, velocity, aircraft table |
| `components/librtlsdr` | librtlsdr from the rtl-sdr-blog fork (commit `aed0ea1`, unchanged) plus `libusb_esp.c` / `libusb.h` / `rtlsdr_usb.h`: the small libusb layer on top of the ESP-IDF USB host that lets librtlsdr run on the P4 |
| `test/adsb_test.c` | Host test for the decoder |
| `adsb-radar.bin` | Prebuilt firmware for V1.x boards (chip v1.x), flash at 0x0 |
| `adsb-radar-v2.bin` | Prebuilt firmware for V2.0 boards (chip v3.x), flash at 0x0 |
| `sdkconfig.defaults.v2` | Build overlay for V2.0 boards |

## Licence

`components/librtlsdr` is GPL-2.0 (see its `COPYING`), so firmware built from this project is GPL-2.0.
