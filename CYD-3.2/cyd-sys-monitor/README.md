# cyd-sys-monitor

A live Linux system monitor on a 3.2" or 4" Cheap Yellow Display (CYD) or a CrowPanel Advanced, laid out like GNOME System Monitor, in dark or light mode, landscape or portrait. A small program on the PC, `cyd-sys-monitor`, sends the numbers over USB or Bluetooth, and its tray icon picks the page, switches the mode and turns the picture.

**Version 0.3**

![The Resources page: CPU, memory, network and disk](screenshot.png)

## What you see

- **Resources:** CPU, memory and swap, network and disk, each with a graph of the last minute and the current numbers under it. The network and disk graphs pick their own scale.
- **Tap a graph** to fill the screen with it. Tap again to go back.
- **Processes:** the busiest programs with their CPU, process ID and memory. A CYD shows 10, the CrowPanel 12, or 20 in portrait. CPU is the share of the whole machine. Kernel threads show up when they use 1% or more.
- **File Systems:** each drive with how full it is and what's free, up to 5. The bar turns red past 90%.
- **Switch pages from the PC:** pick Resources, Processes or File Systems in the tray icon's menu. Tapping them at the top of the screen works too.
- **USB or Bluetooth:** with the cable in the PC it uses the cable. Without it, the display connects to the PC over Bluetooth by itself, so it can run off any USB charger.
- **Dark or light:** click the tray icon on the PC and pick one.
- **Landscape or portrait, either way up:** pick it in the same menu. Holding your finger on the screen for a second also turns the picture the other way up.
- The display remembers the mode and the direction.
- When the PC stops sending, it shows `Waiting for the PC` after 10 seconds and turns the backlight off after a minute. It comes back by itself when the PC does, or when you touch it.

| CPU, tapped to fill the screen | Network, tapped to fill the screen |
|---|---|
| ![The CPU graph filling the screen, with each CPU listed under it](screenshots/1-cpu.png) | ![The network graph filling the screen](screenshots/2-network.png) |

| Processes | File Systems |
|---|---|
| ![The Processes page](screenshots/3-processes.png) | ![The File Systems page with four drives](screenshots/4-files.png) |

| Light mode |
|---|
| ![The Resources page in light mode](screenshots/6-light.png) |

| Portrait | Processes | File Systems |
|---|---|---|
| ![The Resources page in portrait](screenshots/7-portrait.png) | ![The Processes page in portrait](screenshots/8-portrait-processes.png) | ![The File Systems page in portrait](screenshots/9-portrait-files.png) |

The 4" display has twice the pixels, so everything on it is bigger and sharper:

| 4" display | 4" display, portrait |
|---|---|
| ![The Resources page on the 4" display](screenshots/12-4-inch.png) | ![The Resources page on the 4" display in portrait](screenshots/13-4-inch-portrait.png) |

The CrowPanel has 1024x600 to fill, so the graphs are big and the process list is longer:

| CrowPanel | CrowPanel, portrait |
|---|---|
| ![The Resources page on the CrowPanel](screenshots/14-crowpanel.png) | ![The Processes page on the CrowPanel in portrait, with 20 programs](screenshots/15-crowpanel-portrait.png) |

## What you need

- One of these displays:
  - 3.2" CYD, ESP32-2432S032, with resistive or capacitive touch ([its ports and pins](../README.md))
  - 4" CYD, E32R40T, with resistive touch ([its ports and pins](../../CYD-4.0/README.md))
  - 7", 9" or 10.1" CrowPanel Advanced, ESP32-P4 ([its ports and pins](../../CrowPanel-P4/README.md))
- A Linux PC and a USB cable that carries data. The CrowPanel draws 8 to 10 W with the screen on, more than some USB ports give. If its screen goes black, put a powered USB hub in between.
- For Bluetooth: a PC that has it, and a USB charger to power the display.

## Flash the prebuilt firmware

Easiest, with no install: go to [ak-rex.com](https://ak-rex.com) in Chrome or Edge, open ESP32 Web Flasher, press **Connect & install** and pick the board's serial port. It reads the chip and picks the right file.

To do it yourself, each of these is the whole firmware in one file:

| Display | File |
|---|---|
| 3.2" or 4" CYD | `cyd-sys-monitor.bin` |
| CrowPanel V1.x | `cyd-sys-monitor-p4.bin` |
| CrowPanel V2.0 | `cyd-sys-monitor-p4-v2.bin` |

Flash it at address 0x0. For a CYD:

```
pip install esptool
esptool.py --chip esp32 -p /dev/ttyUSB0 -b 460800 write_flash 0x0 cyd-sys-monitor.bin
```

For a CrowPanel, plug the cable into the USB-C port marked UART (J1). Its version is printed on the board:

```
pip install esptool
esptool.py --chip esp32p4 -p /dev/ttyUSB0 -b 460800 write_flash 0x0 cyd-sys-monitor-p4.bin
```

If the CrowPanel's screen stays black after flashing, press reset.

## Touch setup

With resistive touch, the first time you touch the screen it asks you to press the middle of four crosses, one in each corner. That's saved and works in every direction, so it only asks once. To do it again, hold your finger on the screen while you plug the board in. Flashing the whole bin clears it too.

![The touch setup, asking for the second of the four crosses](screenshots/5-touch-setup.png)

Capacitive touch needs no setup. The CrowPanel has that kind.

## Bluetooth

Install the PC program first (it's the next section), then pair once:

1. Plug the display into a USB charger and tap **Pair with Bluetooth**.
2. In the PC's Bluetooth settings, search and pair with **CYD Sys Monitor** or **CrowPanel Sys Monitor**, whichever the display says.
3. Both screens show a six-digit number. If it's the same one, say yes on both.

The graphs come up a few seconds later. With a CYD, the PC may say it couldn't connect right after pairing. That's fine: a CYD does the calling itself.

| Waiting for the PC | Pairing |
|---|---|
| ![The waiting page with the Pair with Bluetooth button](screenshots/10-bluetooth.png) | ![The six-digit number to compare, with No and Yes](screenshots/11-bluetooth-number.png) |

- The cable always wins. Plug the display into the PC and it switches to USB; put it back on the charger and it returns to Bluetooth.
- It remembers one PC. **Pair another PC** on the same page replaces it.
- Other devices can only find it while the pairing page is open, 3 minutes at most.
- If a CYD loses power while it's on Bluetooth, it can take half a minute to come back. The PC waits 20 seconds before it gives up on the old connection. A CrowPanel is back about 10 seconds after it gets power again.
- Flashing the whole bin clears the pairing. Remove the display from the PC's Bluetooth settings before you pair again.

## The PC program

Download the package for your computer and open it to install it:

| Package | For |
|---|---|
| [cyd-sys-monitor-0.3-amd64.deb](https://github.com/ak-rex/ESP-32/raw/main/CYD-3.2/cyd-sys-monitor/cyd-sys-monitor-0.3-amd64.deb) | 64-bit PCs |
| [cyd-sys-monitor-0.3-arm64.deb](https://github.com/ak-rex/ESP-32/raw/main/CYD-3.2/cyd-sys-monitor/cyd-sys-monitor-0.3-arm64.deb) | Raspberry Pi, uConsole and other arm64 computers |

Both run on Debian 12 or newer, Ubuntu 24.04 or newer, and anything based on them. From a terminal, it's:

```
sudo apt install ~/Downloads/cyd-sys-monitor-0.3-amd64.deb
```

### Build it yourself

For a 64-bit PC (amd64):

```
sudo apt install gcc libsystemd-dev libsdl2-dev
gcc -O2 -std=gnu17 -s -o linux/cyd-sys-monitor/usr/local/bin/cyd-sys-monitor linux/cyd-sys-monitor.c -lsystemd
gcc -O2 -std=gnu17 -s -o linux/cyd-sys-monitor/usr/local/bin/cyd-sys-monitor-tray linux/cyd-sys-monitor-tray.c -lsystemd
gcc -O2 -std=gnu17 -s -o linux/cyd-sys-monitor/usr/local/bin/cyd-sys-monitor-about linux/cyd-sys-monitor-about.c main/about.c main/gfx.c main/logo.c main/montserrat.c -lSDL2 -lm
dpkg-deb --root-owner-group --build linux/cyd-sys-monitor cyd-sys-monitor.deb
sudo dpkg -i cyd-sys-monitor.deb
```

For a Raspberry Pi, a uConsole or another arm64 computer, build this one on the PC:

```
sudo dpkg --add-architecture arm64
sudo apt update
sudo apt install gcc-aarch64-linux-gnu libsystemd-dev:arm64 libsdl2-dev:arm64
cp -r linux/cyd-sys-monitor /tmp/cyd-sys-monitor
aarch64-linux-gnu-gcc -O2 -std=gnu17 -s -o /tmp/cyd-sys-monitor/usr/local/bin/cyd-sys-monitor linux/cyd-sys-monitor.c -lsystemd
aarch64-linux-gnu-gcc -O2 -std=gnu17 -s -o /tmp/cyd-sys-monitor/usr/local/bin/cyd-sys-monitor-tray linux/cyd-sys-monitor-tray.c -lsystemd
aarch64-linux-gnu-gcc -O2 -std=gnu17 -s -o /tmp/cyd-sys-monitor/usr/local/bin/cyd-sys-monitor-about linux/cyd-sys-monitor-about.c main/about.c main/gfx.c main/logo.c main/montserrat.c -lSDL2 -lm
sed -i 's/amd64/arm64/' /tmp/cyd-sys-monitor/DEBIAN/control
dpkg-deb --root-owner-group --build /tmp/cyd-sys-monitor cyd-sys-monitor-arm64.deb
```

### Running it

It runs as a service, starts at boot and finds the board by itself, over USB or Bluetooth. It asks each CH340 serial port once whether it's the monitor, and leaves the ones that don't answer alone until they're plugged in again. So flash the board first. If the service was already running when you flashed it, unplug the board and plug it back in.

It feeds one display at a time. With two plugged in, it takes the first one that answers.

The service keeps the serial port to itself. To flash the board again, pick **Exit** in the tray icon's menu first, and open **CYD Sys Monitor** from the app menu when you're done. From a terminal, it's:

```
sudo systemctl stop cyd-sys-monitor
sudo systemctl start cyd-sys-monitor
```

It also runs by hand:

| Command | What it does |
|---|---|
| `cyd-sys-monitor` | Finds the board by USB or Bluetooth and feeds it |
| `cyd-sys-monitor /dev/ttyUSB1` | Uses that port only |
| `cyd-sys-monitor -` | Prints the feed instead of sending it |

If the service already has the board, it says so and waits.

### The tray icon

Click it and pick the page, dark or light mode, or which way to turn the picture: landscape or portrait, either way up. Point at it to see whether the display is on USB or Bluetooth.

**About** opens a window with the logo, the website and the version, and the display shows the same screen. Click **ak-rex.com** to open the website. Click anywhere else or press a key to close it.

**Exit** closes the icon and stops the service. Open **CYD Sys Monitor** from the app menu to start both again.

| Icon | The display is |
|---|---|
| ![Yellow board with a dark screen](linux/cyd-sys-monitor/usr/share/icons/hicolor/scalable/apps/cyd-sys-monitor-dark.svg) | In dark mode |
| ![Yellow board with a white screen](linux/cyd-sys-monitor/usr/share/icons/hicolor/scalable/apps/cyd-sys-monitor-light.svg) | In light mode |
| ![Grey board with a blank screen](linux/cyd-sys-monitor/usr/share/icons/hicolor/scalable/apps/cyd-sys-monitor-off.svg) | Not connected |

It shows up a few seconds after you install the package, and after that every time you log in. It starts the service if it isn't running.

The package lets anyone in the `sudo` group start and stop this one service without a password while they're logged in at the PC. Everyone else gets asked for one when they pick Exit.

It works in these desktops:

| Desktop | Open the menu with |
|---|---|
| Cinnamon, KDE Plasma, Xfce | Left or right click |
| GNOME | Left or right click, once the AppIndicator extension is on |
| labwc | Left or right click in Raspberry Pi OS's panel or Waybar |
| MATE, LXQt | Right click |

GNOME has no tray of its own. Ubuntu comes with the extension. On Debian, run `sudo apt install gnome-shell-extension-appindicator`, log out and back in, and turn on **Ubuntu AppIndicators** in the Extensions app.

labwc has no panel of its own. Raspberry Pi OS brings one and starts the icon by itself. If you set up labwc yourself, add `cyd-sys-monitor-tray &` to `~/.config/labwc/autostart`.

### Where the numbers come from

| Number | Source |
|---|---|
| CPU | `/proc/stat`, each core over the last second |
| Memory | `/proc/meminfo`: total minus available; cache is buffers, page cache and reclaimable slab |
| Network | `/proc/net/dev`, real network cards only (no loopback, bridges or VPN tunnels) |
| Disk | `/proc/diskstats`, whole drives |
| Processes | `/proc/<pid>/stat` and `statm`, read only while the Processes page is open |
| File systems | `/proc/self/mounts` and `statvfs`, read only while the File Systems page is open |

## Build and flash

Needs ESP-IDF 5.5 or newer. For the CYDs, nothing else is downloaded. For the CrowPanel, the build fetches Espressif's `esp_hosted` and `esp_wifi_remote`, which run its radio chip.

```
. ~/esp/esp-idf/export.sh
cd cyd-sys-monitor
idf.py set-target esp32
idf.py build
idf.py -p /dev/ttyUSB0 flash
```

That's for the CYDs. For a CrowPanel V1.x, it's `idf.py set-target esp32p4`. A V2.0 has a newer chip, so add its settings, in a fresh build folder:

```
idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.v2" set-target esp32p4
idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.v2" build
```

To make a single flashable bin like the prebuilt ones: `idf.py merge-bin -o cyd-sys-monitor.bin` (it lands in `build/`).

## The link

Over USB it's a serial port at 115200 baud. Over Bluetooth a CYD opens a serial connection to channel 22 on the PC (RFCOMM). A CrowPanel has Bluetooth Low Energy, so there the PC connects and opens a channel to the display (L2CAP, port 0xCD). The messages are the same on all of them: one line each, `$` then the message, `*` and a checksum: two hex digits, every character between `$` and `*` XORed together. Anything that can write these lines can drive the display.

| From the PC | What it is |
|---|---|
| `C,90,62,45` | Load of each CPU, in tenths of a percent, up to 32 of them |
| `M,used,total,cache,swap used,swap total` | Memory in KiB |
| `N,down,up,total down,total up` | Network, bytes per second and bytes |
| `D,read,written,total read,total written` | Disk, bytes per second and bytes |
| `P,row,rows,id,cpu,memory,name` | One process; CPU in tenths of a percent, memory in KiB |
| `F,row,rows,used,free,total,type,device,mount` | One file system, in KiB |
| `T` | End of the sample: the display adds it to the graphs. Send one a second |
| `Q` | Asks who's there |
| `B` | Goodbye, over USB only: the display doesn't call over Bluetooth until USB talks again, someone touches it or it restarts |
| `X,x,y` | Taps the screen at that spot |
| `G,1` | Opens a page: 0 is Resources, 1 is Processes, 2 is File Systems |
| `L,1` | Light mode. `L,0` is dark mode |
| `A,1` | Opens the About screen, for a minute at most. `A,0` closes it, and so does a tap or opening a page |
| `O,90` | Turns the picture to that many degrees clockwise: 0 and 180 are landscape, 90 and 270 are portrait |
| `S` | Asks for a picture of the screen |
| `I` | Asks for frames drawn, microseconds per frame, free memory, stack left and touches seen |

The display answers on the link that spoke last, USB or Bluetooth. It answers `Q` with `V,version,page,light,degrees`. It sends the same line when it starts, after every `G`, `L` and `O`, and when a finger changes the page or turns the picture. The page is 0 for Resources, 1 for Processes or 2 for File Systems, `light` is 1 in light mode or 0 in dark mode, and `degrees` is the direction from `O`.

Right after it comes `W,rows`: how many processes fit on the list. A display with older firmware doesn't send it and takes 10.

## Screenshots

With `cyd-sys-monitor` installed and its service stopped (needs `pip install pyserial`):

```
python3 tools/screenshot.py /dev/ttyUSB0 screen.png
```

It feeds the display for a minute so the graphs fill up, then saves a PNG of the screen. Reading the picture back takes about 10 seconds on a CYD and up to half a minute on the CrowPanel. A shorter time in seconds can go after the file name, and after that any taps to make first: `python3 tools/screenshot.py /dev/ttyUSB0 cpu.png 20 100,45`.

## Try the screens on a PC

The drawing code is plain C with no ESP parts, so it runs on a PC too. This records 20 seconds of stats and draws every page, dark and light, landscape and portrait, as a `.ppm` picture in `/tmp/cyd`. The ones for the 4" display start with `big-` and the CrowPanel's with `crowpanel-`:

```
mkdir -p /tmp/cyd
gcc -Imain test/preview.c main/gfx.c main/ui.c main/calib.c main/model.c main/font.c main/about.c main/logo.c main/montserrat.c -lm -o /tmp/cyd/preview
timeout --foreground 20 cyd-sys-monitor - | /tmp/cyd/preview /tmp/cyd
```

## Layout

| Path | What it is |
|---|---|
| `main/main.c` | Starts everything; the main loop, taps, touch setup, link and backlight timeouts |
| `main/ui.c` | The pages, for every display, in landscape and portrait: graphs, legends, process list, drives, touch setup, pairing |
| `main/gfx.c` | Drawing: smooth lines, text, shapes, one strip of the screen at a time |
| `main/font.c` | The fonts, made by `tools/mkfont.py` (licence in `main/OFL.txt`) |
| `main/about.c` | The About screen, for the display and the PC |
| `main/montserrat.c` | The font on the About screen (licence in `main/OFL.txt`) |
| `main/logo.c` | The logo on the About screen |
| `main/model.c` | Reads the feed and keeps the last minute of history |
| `main/link.c` | Sorts the messages from USB and Bluetooth; USB wins |
| `main/radio.c` | Bluetooth on the CYDs: pairing, and calling the PC |
| `main/radio_ble.c` | Bluetooth Low Energy on the CrowPanel: pairing, and letting the PC in |
| `main/idf_component.yml` | What the CrowPanel build downloads |
| `main/display.c` | The CYDs: finds out which display it's on (ST7789 or ST7796) and drives it and the backlight |
| `main/display_p4.c` | The CrowPanel's display (EK79007) and backlight |
| `main/touch.c` | Finds the touch chip and turns its readings into screen positions |
| `main/xpt2046.c` | Resistive touch |
| `main/gt911.c` | Capacitive touch |
| `main/calib.c` | The math behind the touch setup |
| `main/store.c` | Saved settings: direction, dark or light, and the touch setup |
| `linux/cyd-sys-monitor.c` | The PC program |
| `linux/cyd-sys-monitor-tray.c` | The tray icon |
| `linux/cyd-sys-monitor-about.c` | The About window (SDL2) |
| `linux/cyd-sys-monitor/` | The package: service, tray icon startup, app menu entry, icons, install scripts and binaries |
| `tools/mkfont.py` | Makes `main/font.c` from Noto Sans (needs Pillow) |
| `tools/screenshot.py` | Saves a picture of the screen |
| `test/preview.c` | Draws every page on a PC |
| `test/calib_test.c` | Checks the touch setup math on a PC |
| `sdkconfig.defaults`, `.esp32`, `.esp32p4`, `.v2` | Build settings: shared, for the CYDs, for the CrowPanel, and what to add for a CrowPanel V2.0 |
| `partitions_esp32p4.csv` | How the CrowPanel's flash is divided |
| `cyd-sys-monitor.bin` | Prebuilt firmware for the CYDs, flash at 0x0 |
| `cyd-sys-monitor-p4.bin`, `cyd-sys-monitor-p4-v2.bin` | Prebuilt firmware for the CrowPanel V1.x and V2.0, flash at 0x0 |
| `cyd-sys-monitor-0.3-amd64.deb`, `cyd-sys-monitor-0.3-arm64.deb` | The PC program, ready to install |
| `screenshot.png`, `screenshots/` | The pictures in this README, drawn with made-up programs and drives |

## Credits

The text is [Noto Sans](https://fonts.google.com/noto), Copyright 2015 Google LLC, under the SIL Open Font License 1.1 (see [OFL.txt](main/OFL.txt)).
