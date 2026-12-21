# adsb-radar

A standalone ADS-B aircraft radar for the CrowPanel Advanced ESP32-P4 (7", 9" and 10.1"). An RTL-SDR dongle connects to the panel's own USB port through a powered hub; the P4 streams 2 MS/s from it, decodes the 1090 MHz signals itself and draws the planes on a map. No PC or Pi needed. Wi-Fi (through the panel's ESP32-C6) is optional: it adds plane photos and details, downloads map tiles as you need them, and serves the decoded messages to other ADS-B software.

**Version 0.8**, the same as the [Linux app](https://github.com/ak-rex/adsb-radar): both share the radar screen, Settings and the feed code. The version is on the About page and in the boot log (`App version: 0.8`).

![adsb-radar running on a CrowPanel Advanced 10.1" with 13 aircraft](screenshot.png)

## What you see

- **Radar (left, 600x600):** north-up scope over an offline map from the SD card, three range rings labelled in nautical miles, each plane as an arrow pointing along its track with its callsign and flight level. Planes not heard for 20 s are dimmed. It centres on the middle of the traffic (the median plane position, settling once five planes are heard), so one far-away plane doesn't pull the map off.
- **Panel (right):** receiver and tuner, aircraft count, messages per second, total messages, sample rate and decoder CPU, then the 14 nearest aircraft (flight, altitude, speed, distance).
- **Settings button** (top right): shows the network it's on (or `Wi-Fi: set up`) and opens Settings: feed in, feed out, Wi-Fi and About.
- **ZOOM + / -** (top left): one map zoom level per press.
- **Drag the map** to move it. The centre stops following the planes (the bottom line says `PANNED`) and **RE-CENTRE** appears under the buttons to go back to following them. Distances are from the centre of the map.
- **GAIN + / -** (next to zoom): steps through the tuner's gain table. The value is shown under the buttons (`--` when no dongle is connected). It starts at maximum gain; turn it down if a good outdoor antenna overloads the receiver (lots of bad messages, few good ones).
- **Tap a plane:** highlights it, moves it to the top of the table and opens its card: a photo, registration, type, operator and year from the aircraft database, and live data (altitude, GNSS altitude, ground speed, airspeed, heading, track, climb rate, squawk, category, signal, messages, distance and bearing, plus the autopilot's selected altitude and heading when the plane sends them). Tap empty map to clear.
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
- A microSD card (FAT32) for the map tiles and the aircraft database. The radar works without one, just with no map and no plane details.
- Optional: a 2.4 GHz Wi-Fi network, for photos, the aircraft database, map downloads and the network feed in and out.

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

## Wi-Fi

The P4 has no radio of its own: Wi-Fi goes through the panel's ESP32-C6, which runs Espressif's ESP-Hosted firmware and talks to the P4 over SDIO. The firmware is built against ESP-Hosted 2.12.13, which is what my C6 runs. Elecrow ships the C6 with 2.12.3, from the same release line, so it should link too, but that combination hasn't been tested yet. If the Settings button stays on `Wi-Fi off` and the Wi-Fi line in Settings says `C6 not answering`, Elecrow's firmware upgrade guide covers updating the C6.

To join a network:

1. Tap **Settings** (top right), then **Wi-Fi**. It scans straight away; tap **Scan** to look again.
2. Tap your network, type the password on the keyboard and press **Connect** (or the tick key).

It remembers the network and rejoins by itself after a restart or when the network drops. **Forget** clears it.

You can also set it without the screen: put a file called `wifi.txt` in the root of the SD card with the network name on the first line and the password on the second. The panel reads it at boot and saves it; after that the file can be removed.

## Plane details

With Wi-Fi up, tapping a plane fills in its card from two places:

- **Aircraft database:** on first connect the panel downloads [tar1090-db](https://github.com/wiedehopf/tar1090-db) (about 9 MB, about 1.5 minutes) and unpacks it to `/adsb/aircraft.csv` on the SD card (650,000 aircraft, 34 MB), with an index next to it. Lookups after that come straight off the card, Wi-Fi or not. It downloads a fresh copy every 30 days.
- **Photos:** from [Planespotters.net](https://www.planespotters.net), with the photographer's name under the picture. Photos aren't stored; the last 32 planes are kept in memory.

## Network feed

With Wi-Fi up, the panel serves every message it decodes on two TCP ports, like dump1090 and readsb do:

| Port | Format |
|---|---|
| 30005 | Beast binary (with a 12 MHz timestamp and signal level) |
| 30002 | Raw hex (`*8DA27A5C58B98316A0AD13D06010;`) |

Up to 4 programs can connect at once. It's on unless you turn it off with the **Feed out** switch in Settings, which also shows the panel's address and how many are connected. For example, to show the panel's traffic in tar1090 or feed it onwards from a readsb box:

```
readsb --net-only --net-connector <panel-ip>,30005,beast_in
```

Or have a quick look with `nc <panel-ip> 30002`.

### Feed in

The panel can also pick up another receiver's feed (readsb, dump1090, the Linux adsb-radar with feed out on, another panel) and show those planes too, merged with its own dongle's, or on their own with no dongle at all. In Settings, type the address in **Feed in** and tap **Set**. Just an IP or host name is enough: it tries 30005 and then 30002. Give `host:port` for anything else. Beast and raw hex are told apart by the first bytes; a port sending anything else (SBS on 30003, JSON) is reported and skipped. Clear the field and tap Set to turn it off.

The line above the field shows how it's going: `connecting to ... port N`, `host port 30005 Beast, N msg/s`, or what went wrong (`nothing on 30005 or 30002` usually means the other end isn't serving a feed; it retries every 10 s). The radar's status line says `+ Beast feed` next to the dongle, or `Beast feed ...` without one. The address is saved and reconnects after a restart. Without the screen, put it on the first line of `beast.txt` in the root of the SD card.

Planes from the feed are never sent back out on 30005/30002, so two receivers can feed each other without a loop.

## Map tiles

The map is standard XYZ PNG tiles (256x256, Web Mercator) read from the SD card at:

```
/maps/<style>/<zoom>/<x>/<y>.png
```

The firmware uses the style folder named in the config (`dark-matter` by default). If that folder isn't there it uses the first folder it finds in `/maps`. It picks the zoom that fits the range rings; if that zoom isn't on the card it stretches the deepest level it has.

### Downloaded tiles

With Wi-Fi up the map fills itself in: any tile that's on screen but not on the card is downloaded and saved in the same `/maps/<style>/<zoom>/<x>/<y>.png` layout, so the card works offline next time. Only the tiles on screen are fetched, never whole areas. The note in the bottom corner says `downloading` while it works.

- **No map on the card:** it makes `/maps/osm/` and uses [OpenStreetMap](https://www.openstreetmap.org)'s own tiles, drawn slightly darkened; the planes and the labels on the map have dark outlines so they stay readable. Nothing to set up: flash, put in an SD card, join Wi-Fi.
- **Dark Matter and Positron:** CARTO's tiles now need an API key. It's free (no account, non-commercial use) from https://carto.com/basemaps/apikey. Put the key on the first line of a file called `carto-key.txt` in the root of the SD card and the `dark-matter` and `positron` styles download too. The key is yours only: don't put it in a build you share.
- **Any other style** (and any tiles you copied to the card yourself) is used as it is and never downloaded or changed.

Each downloaded tile has a small `.tag` file next to it (when it was fetched, when it expires, its ETag). An expired tile still shows straight away and is checked again in the background, which usually costs a few bytes ("not changed"). CARTO tiles older than 30 days are removed, as CARTO's terms ask. Both providers' terms forbid bulk downloading; CARTO's also rule out showing their maps on a moving vehicle or aircraft, so use OSM or your own tiles for a panel that travels.


### Offline tiles

For a panel without Wi-Fi, or to have a map ready before it connects, copy tiles to the card yourself.

#### Starter packs (whole world, zoom 1-6)

Ready-made packs from AK-REX, the same ones the Meshtastic device UI uses:

| Style | Download |
|---|---|
| Atlas | https://images.ak-rex.com/download/atlas.zip |
| Dark Matter (brown) | https://images.ak-rex.com/download/dark-matter-brown.zip |
| OSM | https://images.ak-rex.com/download/osm.zip |
| Positron | https://images.ak-rex.com/download/positron.zip |

They already contain the `maps/<style>/` folders: unzip them to the root of the SD card. They only go to zoom 6 (about 2.4 km per pixel), so at radar ranges the map is stretched and blurry. Good for a first test, but get detail tiles for your area too.

#### Detail tiles for your area (zoom 7-10)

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
| `ADSB_HOME_LAT_E6` / `ADSB_HOME_LON_E6` | 0 / 0 | Your location x 1,000,000 (e.g. 40.7 -> 40700000). With 0/0 the radar centres on the traffic it hears and re-centres as it moves; with a location it stays fixed on home |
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

Easiest, with no install: open the web flasher at https://projects.ak-rex.com/flasher/ in Chrome or Edge, press **Connect & install** and pick the panel's serial port. It reads the chip and flashes the V1.x or V2.0 build to match. Press reset when it's done.

Or by hand from Chrome or Edge: open https://espressif.github.io/esptool-js/, connect at 460800, add the bin at offset `0x0` and press Program. Press reset when it's done.

Flashing the whole bin also clears the saved Wi-Fi network and feed-in address, so set them again afterwards (or keep `wifi.txt` and `beast.txt` on the SD card and it picks them up by itself). The SD card, with its maps and aircraft database, isn't touched.

To change the settings (home location, range, map style) build it yourself instead.

## Build and flash

Needs ESP-IDF 5.5 or newer. The first build downloads LVGL, the display, touch and LVGL port components and ESP-Hosted / esp_wifi_remote (Wi-Fi through the C6) into `managed_components/`.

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

The ADS-B decoder and the Beast codec are plain C with no ESP dependencies and have host tests:

```
gcc -Icomponents/adsb/include components/adsb/adsb.c test/adsb_test.c -lm -o /tmp/adsb_test
/tmp/adsb_test
gcc -Icomponents/adsb/include components/adsb/beast_codec.c test/beast_test.c -o /tmp/beast_test
/tmp/beast_test
```

## Layout

| Path | What it is |
|---|---|
| `main/main.c` | Starts everything; the RTL-SDR task (tune to 1090 MHz, 2 MS/s, gain, stream) and the stats |
| `main/ui.c` | LVGL radar, map tiles, zoom/gain buttons, aircraft table and tap selection |
| `main/display.c` | Display (EK79007, MIPI DSI), backlight and GT911 touch bring-up |
| `main/sdcard.c` | microSD mount at `/sdcard` |
| `main/shot.c` | Screenshot over serial (`shot` command) |
| `main/wifi.c` | Wi-Fi through the C6: join, rejoin, scan, `wifi.txt` and saved network, clock sync |
| `main/wifi_ui.c` | The Wi-Fi screen (network list, password keyboard) |
| `main/settings_ui.c` | The Settings and About screens (the same file as the Linux app's) |
| `main/logo.c` | The AK-Rex logo for About, the PNG as a C array |
| `main/details.c` | Plane details: aircraft database download, unpack and index on the SD card, lookups, Planespotters photos |
| `main/tiles.c` | Map tile downloads (OpenStreetMap, CARTO with a key), expiry and re-checks |
| `main/beast.c` | Network feed: out (Beast on 30005, raw on 30002, on/off saved) and in (client trying 30005 then 30002, `beast.txt`) |
| `main/lv_mem_psram.c` | Puts LVGL's memory in PSRAM, keeping internal RAM for Wi-Fi |
| `components/stb` | stb_image (JPEG decoding for the photos) |
| `tools/screenshot.py` | PC side of the screenshot: requests it and saves a PNG |
| `screenshot.png` | The picture at the top of this README, taken with `tools/screenshot.py` |
| `components/adsb` | ADS-B decoder: demodulator, CRC-24 with 1-bit repair, DF17/18 callsign, altitude, CPR position, velocity, airspeed, heading, GNSS altitude, squawk and emergency, autopilot targets, Mode S replies, aircraft table |
| `components/librtlsdr` | librtlsdr from the rtl-sdr-blog fork (commit `aed0ea1`, unchanged) plus `libusb_esp.c` / `libusb.h` / `rtlsdr_usb.h`: the small libusb layer on top of the ESP-IDF USB host that lets librtlsdr run on the P4 |
| `components/adsb/beast_codec.c` | Beast and raw encoding, and the feed reader (Beast or raw, told apart by the first bytes), shared with the Linux app |
| `test/adsb_test.c` | Host test for the decoder |
| `test/beast_test.c` | Host test for the Beast codec |
| `adsb-radar.bin` | Prebuilt firmware for V1.x boards (chip v1.x), flash at 0x0 |
| `adsb-radar-v2.bin` | Prebuilt firmware for V2.0 boards (chip v3.x), flash at 0x0 |
| `sdkconfig.defaults.v2` | Build overlay for V2.0 boards |

## Licence

`components/librtlsdr` is GPL-2.0 (see its `COPYING`), so firmware built from this project is GPL-2.0. `components/stb/stb_image.h` is by Sean Barrett, public domain or MIT.

## Credits and privacy

- Aircraft database: [tar1090-db](https://github.com/wiedehopf/tar1090-db) by wiedehopf.
- Photos: [Planespotters.net](https://www.planespotters.net); each photo shows its photographer.
- Maps: (c) OpenStreetMap contributors; Dark Matter and Positron (c) CARTO. The credit for the style in use is shown in the corner of the radar.

What leaves the panel: the 24-bit ICAO address of a plane you tap (to Planespotters), the coordinates of map tiles on screen (to OpenStreetMap or CARTO), and the database download from GitHub. Each request identifies itself as `adsb-radar-crowpanel/0.8`. Nothing else is sent, and nothing at all without Wi-Fi.
