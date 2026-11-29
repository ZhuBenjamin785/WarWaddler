# WarWaddler

WarWaddler pairs a passive Wi-Fi and Bluetooth LE survey logger for the **M5Stack Cardputer ADV** with a **Windows map viewer**. Record a route, import it over USB, and compare where signals were observed.

## Download

[Download WarWaddler 1.2.7](https://github.com/ZhuBenjamin785/WarWaddler/releases/tag/v1.2.7)

| Option | How to run |
| --- | --- |
| Windows installer | Run `WarWaddler-1.2.7-Setup.exe` for a per-user installation. |
| Portable ZIP | Extract the whole archive, then run `WarWaddler.exe`. |
| Git checkout | Run [`app/WarWaddler.exe`](https://github.com/ZhuBenjamin785/WarWaddler/tree/main/app) from the cloned folder with its bundled `firmware` and `tools` directories. |

The Windows app supports Windows 11 and Windows 10 22H2 on x64. The installer, portable ZIP, and cloned app run independently of VS Code and PlatformIO. Each includes the Cardputer firmware and flashing utility.

## First survey

1. Insert a FAT32 microSD card into the Cardputer ADV. Attach a supported GPS cap if you want a mapped route.
2. In the Windows app, open **Flash firmware** and follow the USB bootloader instructions.
3. On the Cardputer, press **R** to start or stop a recording and **M** to view the offline route. For mapped observations, wait for **GPS OK** before starting.
4. In Windows, use **Import from Cardputer** to transfer recordings over USB or **Open recording** to load a CSV.

## Features

- **Survey map** with an optional OpenStreetMap basemap, signal-strength and detection-count overlays, and GPS quality filters. Mapped positions show where the receiver was when it observed a signal.
- **WaddleBrain** for comparing operating profiles and reviewing on-device learning, evaluations, and saved brains.
- **Duck Profile** for feeding, mood, milestones, and survey history. Open **Esc → Duck profile** on the Cardputer and import exported snapshots in Windows.

## Data and docs

Downloads ship with an empty data library. On each Windows account, imports, settings, and the tile cache live under `%LOCALAPPDATA%\WarWaddler`. The offline map works without a tile provider. The optional street basemap requests visible tiles from OpenStreetMap.

- [Setup, controls, and source builds](docs/user-guide.md)
- [1.2.7 release notes and software validation](docs/1.2.7-a-ducks-life.md)
- [WaddleBrain V2 guide](docs/waddlebrain-v2-user-guide.md)
- [Third-party notices](https://github.com/ZhuBenjamin785/WarWaddler/blob/main/windows/Third-party.txt)
