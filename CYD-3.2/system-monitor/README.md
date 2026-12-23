# system-monitor

A live Linux system monitor on a 3.2" Cheap Yellow Display (ESP32-2432S032), laid out like GNOME System Monitor, in dark or light mode, landscape or portrait. A small program on the PC, `cyd-monitor`, sends the numbers over the same USB cable that powers the board, and its tray icon switches the mode and turns the picture.

**Version 0.1**

![The Resources page: CPU, memory, network and disk](screenshot.png)

## What you see

- **Resources:** CPU, memory and swap, network and disk, each with a graph of the last minute and the current numbers under it. The network and disk graphs pick their own scale.
- **Tap a graph** to fill the screen with it. Tap again to go back.
- **Processes:** the 10 busiest programs with their CPU, process ID and memory. CPU is the share of the whole machine. Kernel threads show up when they use 1% or more.
- **File Systems:** each drive with how full it is and what's free, up to 5. The bar turns red past 90%.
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

## What you need

- An ESP32-2432S032, with resistive or capacitive touch. The firmware is the same for both.
- A Linux PC and a USB cable that carries data.

## Flash the prebuilt firmware

`system-monitor.bin` is the whole firmware in one file. Flash it at address 0x0:

```
pip install esptool
esptool.py --chip esp32 -p /dev/ttyUSB0 -b 460800 write_flash 0x0 system-monitor.bin
```

Easiest, with no install: open the web flasher at https://projects.ak-rex.com/flasher/ in Chrome or Edge, press **Connect & install** and pick the board's serial port.

## Touch setup

With resistive touch, the first time you touch the screen it asks you to press the middle of four crosses, one in each corner. That's saved and works in every direction, so it only asks once. To do it again, hold your finger on the screen while you plug the board in. Flashing the whole bin clears it too.

![The touch setup, asking for the second of the four crosses](screenshots/5-touch-setup.png)

Capacitive touch needs no setup.

## The PC program

Build the package and install it:

```
sudo apt install gcc libsystemd-dev
gcc -O2 -std=gnu17 -s -o linux/cyd-monitor/usr/local/bin/cyd-monitor linux/cyd-monitor.c
gcc -O2 -std=gnu17 -s -o linux/cyd-monitor/usr/local/bin/cyd-monitor-tray linux/cyd-monitor-tray.c -lsystemd
dpkg-deb --root-owner-group --build linux/cyd-monitor cyd-monitor.deb
sudo dpkg -i cyd-monitor.deb
```

The package is for 64-bit PCs (amd64). For a Raspberry Pi or another arm64 machine, build it there and change `Architecture` in `linux/cyd-monitor/DEBIAN/control` to `arm64`.

It runs as a service, starts at boot and finds the board by itself. It asks each CH340 serial port once whether it's the monitor, and leaves the ones that don't answer alone until they're plugged in again. So flash the board first. If the service was already running when you flashed it, unplug the board and plug it back in.

The service keeps the serial port to itself. To flash the board again, stop it first:

```
sudo systemctl stop cyd-monitor
sudo systemctl start cyd-monitor
```

It also runs by hand:

| Command | What it does |
|---|---|
| `cyd-monitor` | Finds the board and feeds it |
| `cyd-monitor /dev/ttyUSB1` | Uses that port only |
| `cyd-monitor -` | Prints the feed instead of sending it |

If the service already has the board, it says so and waits.

### The tray icon

Click it and pick dark or light mode, or which way to turn the picture: landscape or portrait, either way up.

| Icon | The display is |
|---|---|
| ![Yellow board with a dark screen](linux/cyd-monitor/usr/share/icons/hicolor/scalable/apps/cyd-monitor-dark.svg) | In dark mode |
| ![Yellow board with a white screen](linux/cyd-monitor/usr/share/icons/hicolor/scalable/apps/cyd-monitor-light.svg) | In light mode |
| ![Grey board with a blank screen](linux/cyd-monitor/usr/share/icons/hicolor/scalable/apps/cyd-monitor-off.svg) | Not connected |

It shows up when you install the package, and after that every time you log in. If it's ever gone, `setsid -f cyd-monitor-tray` brings it back.

It needs a desktop with a system tray. GNOME only has one with the AppIndicator extension.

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

Needs ESP-IDF 5.5 or newer. Nothing else is downloaded.

```
. ~/esp/esp-idf/export.sh
cd system-monitor
idf.py set-target esp32
idf.py build
idf.py -p /dev/ttyUSB0 flash
```

To make a single flashable bin like the prebuilt one: `idf.py merge-bin -o system-monitor.bin` (it lands in `build/`).

## The serial link

115200 baud, one line per message, `$` then the message, `*` and a checksum: two hex digits, every character between `$` and `*` XORed together. Anything that can write these lines can drive the display.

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
| `X,x,y` | Taps the screen at that spot |
| `L,1` | Light mode. `L,0` is dark mode |
| `O,90` | Turns the picture to that many degrees clockwise: 0 and 180 are landscape, 90 and 270 are portrait |
| `S` | Asks for a picture of the screen |
| `I` | Asks for frames drawn, microseconds per frame, free memory, stack left and touches seen |

The display answers `Q` with `V,version,page,light,degrees`. It sends the same line when it starts, after every `L` and `O`, and when a finger changes the page or turns the picture. The page is 0 for Resources, 1 for Processes or 2 for File Systems, `light` is 1 in light mode or 0 in dark mode, and `degrees` is the direction from `O`.

## Screenshots

With `cyd-monitor` installed and its service stopped (needs `pip install pyserial`):

```
python3 tools/screenshot.py /dev/ttyUSB0 screen.png
```

It feeds the display for a minute so the graphs fill up, then saves a PNG of the screen. A shorter time in seconds can go after the file name, and after that any taps to make first: `python3 tools/screenshot.py /dev/ttyUSB0 cpu.png 20 100,45`.

## Try the screens on a PC

The drawing code is plain C with no ESP parts, so it runs on a PC too. This records 20 seconds of stats and draws every page, dark and light, landscape and portrait, as a `.ppm` picture in `/tmp/cyd`:

```
mkdir -p /tmp/cyd
gcc -Imain test/preview.c main/gfx.c main/ui.c main/calib.c main/model.c main/font.c -lm -o /tmp/cyd/preview
timeout --foreground 20 cyd-monitor - | /tmp/cyd/preview /tmp/cyd
```

## Layout

| Path | What it is |
|---|---|
| `main/main.c` | Starts everything; the main loop, taps, touch setup, link and backlight timeouts |
| `main/ui.c` | The pages, in landscape and portrait: graphs, legends, process list, drives, touch setup |
| `main/gfx.c` | Drawing: smooth lines, text, shapes, into 40-line strips |
| `main/font.c` | The fonts, made by `tools/mkfont.py` (licence in `main/OFL.txt`) |
| `main/model.c` | Reads the feed and keeps the last minute of history |
| `main/link.c` | The serial link |
| `main/display.c` | Display (ST7789) and backlight |
| `main/touch.c` | Finds the touch chip and turns its readings into screen positions |
| `main/xpt2046.c` | Resistive touch |
| `main/gt911.c` | Capacitive touch |
| `main/calib.c` | The math behind the touch setup |
| `main/store.c` | Saved settings: direction, dark or light, and the touch setup |
| `linux/cyd-monitor.c` | The PC program |
| `linux/cyd-monitor-tray.c` | The tray icon |
| `linux/cyd-monitor/` | The package: service, tray icon startup, icons, install scripts and binaries |
| `tools/mkfont.py` | Makes `main/font.c` from Noto Sans (needs Pillow) |
| `tools/screenshot.py` | Saves a picture of the screen |
| `test/preview.c` | Draws every page on a PC |
| `test/calib_test.c` | Checks the touch setup math on a PC |
| `system-monitor.bin` | Prebuilt firmware, flash at 0x0 |
| `screenshot.png`, `screenshots/` | The pictures in this README, drawn with made-up programs and drives |

## Credits

The text is [Noto Sans](https://fonts.google.com/noto), Copyright 2015 Google LLC, under the SIL Open Font License 1.1 (see [OFL.txt](main/OFL.txt)).
