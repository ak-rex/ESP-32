# ESP-32

ESP32 firmware projects, grouped by board.

| Board | Chip | Projects |
|---|---|---|
| [CrowPanel-P4](CrowPanel-P4/) | ESP32-P4 (Elecrow CrowPanel Advanced 7", 9" and 10.1", 1024x600 touch) | [adsb-radar](CrowPanel-P4/adsb-radar/): live aircraft radar from an RTL-SDR on the panel's own USB port (through a powered hub). [cyd-sys-monitor](CYD-3.2/cyd-sys-monitor/): live Linux system monitor fed from the PC over USB or Bluetooth |
| [CYD-3.2](CYD-3.2/) | ESP32 (Cheap Yellow Display 3.2", ESP32-2432S032, 320x240 touch) | [cyd-sys-monitor](CYD-3.2/cyd-sys-monitor/): live Linux system monitor fed from the PC over USB or Bluetooth |
| [CYD-4.0](CYD-4.0/) | ESP32 (Cheap Yellow Display 4.0", E32R40T, 480x320 touch) | [cyd-sys-monitor](CYD-3.2/cyd-sys-monitor/): the same project, one firmware for both CYDs |

Each board folder has a README with the board's ports and quirks. Each project folder has its own README covering what it does, what you need, how to build and flash it, and how to set it up.

All projects build with ESP-IDF 5.5 or newer.

## Web flasher

Flash any of these from the browser, no tools needed: go to **[ak-rex.com](https://ak-rex.com)** and open ESP32 Web Flasher (Chrome or Edge on a computer). The page reads `flasher.json`, the manifests and the bins straight from this repo's `main` branch, so whatever is pushed here is what it flashes (GitHub caches raw files for up to 5 minutes).

To add a firmware:

1. Put the bin (or bins) in the project folder.
2. Add a `manifest.json` next to them: `chipFamily` (`ESP32`, `ESP32-S3`, `ESP32-C6`, `ESP32-P4` and so on) and the bin at its offset (a merged bin goes at `0`). For a board with two chip revisions, give one build per revision with `chipVariant` (on the P4, `rev0` is below v3.0 and `rev300` is v3.0 and up), and the flasher picks the right one. See `CrowPanel-P4/adsb-radar/manifest.json`.
3. Add an entry under its board in `flasher.json` (name, manifest path from the repo root, tags, description, notes, links). A new board is a new entry in that list.

Push, and it's on the page. The version shown comes from the manifest's `version`, so bump it there with the firmware.
