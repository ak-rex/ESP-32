# CYD-3.2

Projects for the 3.2" Cheap Yellow Display (Sunton ESP32-2432S032).

| Project | What it does |
|---|---|
| [cyd-sys-monitor](cyd-sys-monitor/) | Live Linux system monitor: CPU, memory, network, disk, processes and drives, sent from the PC over USB or Bluetooth. Runs on the [CYD-4.0](../CYD-4.0/) too |

## The board

- ESP32-WROOM-32 (dual core, 240 MHz), 4 MB flash, no PSRAM
- 3.2" 240x320 IPS display (ST7789)
- Touch: resistive (XPT2046) or capacitive (GT911), depending on the version. The name in the listing isn't always what's fitted, so the projects here look for the chip themselves
- microSD slot, RGB LED, speaker connector, light sensor

## Ports

| Port | What it is | Use it for |
|---|---|---|
| USB | CH340 USB to serial on UART0 | Power, flashing and the serial link (115200) |

## Pins

| Function | Pins |
|---|---|
| Display (ST7789, SPI2) | MOSI 13, MISO 12, SCLK 14, CS 15, DC 2, no reset pin, SPI mode 3, colours inverted |
| Backlight | GPIO 27 |
| Resistive touch (XPT2046, same SPI bus) | CS 33, IRQ 36 |
| Capacitive touch (GT911, I2C) | SDA 33, SCL 32, RST 25, INT 21 (address 0x5D or 0x14) |
| microSD (SPI) | CS 5, MOSI 23, SCLK 18, MISO 19 |
| RGB LED (on when low) | Red 4, green 16, blue 17 |
| Speaker | GPIO 26 |
| Light sensor | GPIO 34 |

## Flashing notes

- The CH340 shows up as `/dev/ttyUSB*` on Linux (add yourself to the `dialout` group).
- Opening the serial port can reset the board.
