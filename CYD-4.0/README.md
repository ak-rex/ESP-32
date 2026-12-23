# CYD-4.0

Projects for the 4.0" Cheap Yellow Display (LCDWiki E32R40T).

| Project | What it does |
|---|---|
| [cyd-sys-monitor](../CYD-3.2/cyd-sys-monitor/) | Live Linux system monitor: CPU, memory, network, disk, processes and drives, sent from the PC over USB or Bluetooth. One firmware for this display and the 3.2" one, so the project lives in the CYD-3.2 folder |

## The board

- ESP32-32E module (dual core, 240 MHz), 4 MB flash, no PSRAM
- 4.0" 320x480 TN display (ST7796)
- Touch: resistive (XPT2046). The E32N40T is the same board without touch
- microSD slot, RGB LED, speaker connector with an amplifier, battery connector with a charger

## Ports

| Port | What it is | Use it for |
|---|---|---|
| USB-C | CH340 USB to serial on UART0 | Power, flashing and the serial link (115200) |
| SPI connector | The microSD card's bus with its own select pin | SPI modules |
| I2C connector | GPIO 25 and 32 | I2C modules |

## Pins

| Function | Pins |
|---|---|
| Display (ST7796, SPI2) | MOSI 13, MISO 12, SCLK 14, CS 15, DC 2, reset shared with the ESP32's, SPI mode 3, BGR, colours not inverted |
| Backlight | GPIO 27 |
| Resistive touch (XPT2046, same SPI bus) | CS 33, IRQ 36 |
| microSD (SPI) | CS 5, MOSI 23, SCLK 18, MISO 19 |
| SPI connector | CS 21, MOSI 23, SCLK 18, MISO 19 |
| I2C connector | SCL 25, SDA 32 |
| RGB LED (on when low) | Red 22, green 16, blue 17 |
| Speaker | GPIO 26, amplifier on when GPIO 4 is low |
| Battery voltage | GPIO 34 |
| Input only | GPIO 35, 39 |

## Flashing notes

- The CH340 shows up as `/dev/ttyUSB*` on Linux (add yourself to the `dialout` group).
- Opening the serial port can reset the board.
- GPIO 4 is the red LED on the 3.2" board and the amplifier's switch on this one, so firmware made only for the 3.2" board drives the wrong pins here.
- TN displays lose contrast from one side. If the picture looks washed out from where you sit, turn it the other way up.
