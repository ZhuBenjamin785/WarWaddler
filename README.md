# WarWaddler

WarWaddler pairs a passive Wi-Fi and Bluetooth LE survey logger for the **M5Stack Cardputer ADV** with a **Windows map viewer**. **WaddleBrain** learns which operating profiles work well in different conditions, and **WaddleLife** gives your duck a persistent history of the outings you share.

## Download

[Download WarWaddler 1.2.13](https://github.com/ZhuBenjamin785/WarWaddler/releases/tag/v1.2.13)

| Option | How to run |
| --- | --- |
| Windows installer | Run `WarWaddler-1.2.13-Setup.exe` for a per-user installation. |
| Portable ZIP | Extract the whole archive, then run `WarWaddler.exe`. |
| Git checkout | Run [`app/WarWaddler.exe`](https://github.com/ZhuBenjamin785/WarWaddler/tree/main/app) from the cloned folder with its bundled `firmware` and `tools` directories. |

The Windows app supports Windows 11 and Windows 10 22H2 on x64. The installer, portable ZIP, and cloned app run independently of VS Code and PlatformIO. Each includes the Cardputer firmware and flashing utility.

## Atlas

The viewer opens to **All recordings**. The recording picker switches scan totals and discoveries to a single outing. Atlas shows scan dots, route coverage, detection count and signal strength. [Atlas guide](docs/atlas.md)

## Cardputer power and signal count

Idle mode blanks the screen while surveys continue. The firmware uses an SD-backed index to keep exact unique counts on long outings. [Power and signal index guide](docs/1.2.13-power-and-signal-index.md)

## WaddleBrain

**WaddleBrain is WarWaddlerâ€™s on-device learning system.** It compares Economy, Balanced, and Performance in similar survey conditions. It learns from eligible runs, tracks the strength of the evidence, and weighs recent results alongside lifetime performance so it can adapt as conditions change.

- **Manual** keeps profile choice with you. **Learning** builds evidence for the profile you choose.
- **Shadow** shows what WaddleBrain would choose while you keep control. **Autonomous** can apply a supported choice within the deviceâ€™s recording and profile-change safeguards.
- The **Windows Intelligence Center** shows how profiles performed, why decisions were made, and which recommendations became real changes. It also lets you compare and back up saved brains.

The Cardputer starts in **Manual** each time it powers on. Press **L** to change modes or **I** to inspect WaddleBrain on the device. [WaddleBrain V2 guide](docs/waddlebrain-v2-user-guide.md)

## WaddleLife

**WaddleLife gives your duck a history of its own.** Name it, offer it a snack, and unlock milestones from real outings. Its profile remembers outings, GPS-measured distance, surveying time, and feeding history across restarts.

**WaddleMood** brings that history to the original pixel-art duck. It responds to food, rest, time away, and events such as getting a GPS fix or finishing an outing. The duckâ€™s history is stored separately from WaddleBrainâ€™s learned profiles.

Open **Esc â†’ Duck profile** on the Cardputer to see the duckâ€™s mood, history, and milestones. Export a `.wdl` snapshot to view that profile in the Windows app. [WaddleLife controls and release notes](docs/1.2.7-a-ducks-life.md)

## First survey

1. Insert a FAT32 microSD card into the Cardputer ADV. Attach a supported GPS cap if you want a mapped route.
2. In the Windows app, open **Flash firmware** and follow the USB bootloader instructions.
3. On the Cardputer, press **R** to start or stop a recording and **M** to view the offline route. For mapped observations, wait for **GPS OK** before starting.
4. In Windows, use **Import from Cardputer** to transfer recordings over USB or **Open recording** to load a CSV.

## Survey map

The Windows viewer offers signal-strength and detection-count overlays, GPS quality filters, and an optional OpenStreetMap basemap. Mapped positions represent the receiverâ€™s measured or estimated position at the time of an observation.

## Data and docs

Downloads ship with an empty data library. On each Windows account, imports, settings, and the tile cache live under `%LOCALAPPDATA%\WarWaddler`. The offline map works without a tile provider. The optional street basemap requests visible tiles from OpenStreetMap.

- [Setup, controls, and source builds](docs/user-guide.md)
- [Third-party notices](https://github.com/ZhuBenjamin785/WarWaddler/blob/main/windows/Third-party.txt)
