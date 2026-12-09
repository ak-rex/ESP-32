# CrowPanel-P4

Projects for the Elecrow CrowPanel Advanced 10.1" ESP32-P4 (hardware V1.2).

| Project | What it does |
|---|---|
| [adsb-radar](adsb-radar/) | Native RTL-SDR ADS-B receiver and radar display: the dongle plugs into the panel through a powered USB hub, no PC or Pi needed |

## The board

- ESP32-P4 (chip rev v1.3), 360 MHz dual core, 32 MB PSRAM, 16 MB flash
- 10.1" 1024x600 MIPI DSI display (EK79007), GT911 capacitive touch
- microSD slot (SDMMC, 1-bit)

## Ports

| Port | What it is | Use it for |
|---|---|---|
| USB-C "UART" (J1) | CH340K USB to serial on UART0 | Power, flashing and the serial log (115200). Device only, it can't host USB |
| USB-C (J16) | The P4's native USB 2.0 high speed OTG port | USB host (the RTL-SDR in adsb-radar). It is wired as a device port, so it does **not** supply 5 V to what you plug in: use a **powered USB hub** (or a Y cable that injects power) |

## Pins used by these projects

| Function | Pins |
|---|---|
| Touch (GT911, I2C0) | SDA 45, SCL 46, INT 42, RST 40 (address 0x5D or 0x14) |
| microSD (SDMMC slot 0) | CLK 43, CMD 44, D0 39 |
| Backlight | GPIO 31 (PWM) |

## Flashing notes

- The CH340 shows up as `/dev/ttyUSB*` on Linux (add yourself to the `dialout` group).
- Opening the serial port can reset the board.
- Once in a while the screen stays black after the automatic reset at the end of a flash while the firmware runs fine. Press reset (or power cycle) and it comes up.
- The microSD card only mounts reliably at 20 MHz on this board; the projects already set that.
