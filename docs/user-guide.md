# WarWaddler setup and developer guide

WarWaddler pairs a passive Wi-Fi and Bluetooth LE survey logger for the Cardputer ADV with a Windows map viewer.

## Try the Windows app

1. Run `WarWaddler-Setup.exe` to install for your Windows account, or extract the entire portable ZIP to its own folder and run `WarWaddler.exe`. The release targets Windows 11 x64 and Windows 10 x64 version 22H2. It uses the .NET Framework that ships with those versions of Windows. The app opens the newest saved recording with readings from `%LOCALAPPDATA%\WarWaddler\Recordings`.
2. Drag to pan, scroll or use **+** and **−** to zoom, and choose **World** or **Fit route** to change the view.
3. Use the radio filter in the sidebar to narrow the list and map. Each signal appears once per recording at the receiver’s position for its strongest verified GPS observation, or its strongest estimated observation if it has no verified fix. Select a signal to highlight that position or click a marker to see the counts by radio type.
4. Choose **Import from Cardputer** to transfer recordings by USB, or use **Open recording** to open a saved CSV.

**Basemap** loads visible OpenStreetMap tiles by default and shows mapped streets and building footprints when you zoom in. The tile provider receives the requested map area. WarWaddler caches tiles on the PC and processes the recording locally. Turn **Basemap** off to use the offline grid.

The heatmap menu offers two overlays. **Signal strength** colors each marker by the strongest reading for the chosen radio filter. Selecting a signal shows its mapped reading. **Detection count** colors each marker by the number of unique signals mapped there for that radio filter. Its legend uses the recording’s peak marker count so the colors stay comparable as you pan and zoom. Markers shrink as you zoom out, and the route is thinner with a heatmap on. Both overlays work with the offline grid.

The recording footer shows the elapsed time, route distance, and how many radio scans lacked GPS. Hover over it to see when the first GPS point was recorded. For recordings with a device track, the viewer shows the Cardputer’s measured distance and breaks the route at the saved gaps. Older recordings use mapped observations and split the route at gaps longer than 20 seconds.

### GPS quality and filtering

**GPS-only discoveries** shows readings with verified or estimated receiver coordinates. Clear the checkbox to see the unlocated readings again. Round markers represent verified GPS, hollow diamonds represent estimates, and the discovery list labels all three quality levels. Estimated portions of the route are dashed.

WarWaddler estimates a position only between two verified GPS fixes. The default maximum gap is 15 seconds. Change **Max GPS gap (s)** in **Waddle summary** and click **Apply**, or enter 0 to turn interpolation off. WarWaddler 1.0 files store coordinates only when firmware had a fresh fix, so valid coordinates in those files are read as verified. CSVs can also include a `gps_age_ms` column after `radio` or `gps_quality`. A fix age greater than 5,000 ms is treated as unlocated.

The summary counts each radio and signal ID once, assigning it the best quality it has in the recording. The observations column counts each reading, including repeats. GPS coverage is the share of matching discoveries with a verified or estimated position, calculated before the GPS-only filter.

**Remove unlocated observations** asks for confirmation with the affected row count and saves a new cleaned CSV. The original remains your backup. Mapped and cleaned copies include a `gps_quality` column so estimates keep their label when reopened.

## Set up the Cardputer ADV

Use the Cardputer ADV and a FAT32 microSD card. Add an M5Stack Cap LoRa868 or Cap LoRa-1262 for map coordinates and UTC time. The firmware uses the cap’s documented UART pins at 115200 baud and leaves the LoRa radio inactive. The SD slot uses GPIO 12 for chip select, 14 for MOSI, 40 for clock, and 39 for MISO.

The `firmware` folder is a PlatformIO project. With PlatformIO installed and internet access for the first build, open a terminal in that folder and run the flash-image build.

```powershell
pio run -t flash_images
```

After a successful build, find these files in `firmware/.pio/build/cardputer-adv/`.

| File | Use |
| --- | --- |
| `WarWaddler-CardputerADV-usb.bin` | Merged image for the WarWaddler flasher. Writing this entire file at address `0x0` with another flasher overwrites the saved food partition. |
| `WarWaddler-CardputerADV-app.bin` | App-only image for firmware launchers that accept raw ESP32 app images. |

### Flash from the Windows app

1. Open `WarWaddler.exe` and choose **Flash firmware**. Installed and portable releases find the bundled USB image beside the app in `firmware`. Use **Browse image** to choose a different copy. The WarWaddler flasher keeps the duck’s saved food when updating this project’s firmware.
2. Turn the Cardputer off. Hold **G0** while connecting a USB data cable, then release it. Click **Refresh** and select the COM port that appeared when you connected the device.
3. Click **Check port** to confirm the ESP32-S3 responds. Click **Flash firmware**, confirm the image and port, and keep the USB cable connected until the write and verification finish.

The Windows flasher writes through the ESP32-S3 ROM bootloader at 115200 baud. If the Cardputer stays in download mode after verification, disconnect USB, turn the Cardputer off, then turn it back on without holding **G0**.

Both release packages include Espressif’s standalone esptool. A development build can also load a standalone esptool v5 executable from beside the app or through **Browse tool**. See [Espressif’s esptool releases](https://github.com/espressif/esptool/releases).

### Flash from PlatformIO

To install directly with PlatformIO over USB, connect the Cardputer with a USB data cable and run the upload target.

```powershell
pio run -t upload
```

A direct upload replaces the running firmware. If PlatformIO cannot enter the bootloader, switch the Cardputer off, hold **G0** while plugging in USB, then release it. See [M5Stack's Cardputer ADV instructions](https://docs.m5stack.com/en/core/Cardputer-Adv).

## Record a route

1. Insert the microSD before powering on. Attach the GPS cap if you want a mapped route.
2. For a mapped route, wait outside with the GPS cap attached until the screen says **GPS OK**, then press **R**. **GPS SEEK** means the cap is sending data and looking for a fix. **GPS LOST** means the last fix expired. **GPS NO DATA** means the firmware hasn’t received a recent valid sentence or acquired a fix. The number beside the GPS status is the satellite count when available. Press **R** at any time to collect detections with or without a fix.
3. Press **R** again to stop and save the CSV.

The 240×135 dashboard shows unique signals, the duck’s food balance, and progress toward its next point. The duck sits and breathes while idle. Every 100 unique Wi-Fi and Bluetooth LE identifiers earn one food point, and each identifier counts once per outing. WarWaddler can log a repeat at a first valid GPS position or after roughly 30 meters of movement to retain route coverage. Partial food progress carries across recordings. Updating from the 500-signal rate converts stored progress to the 100-signal rate and retains earned food. The duck loses two points per full 24 hours without a saved detection, and the balance can go below zero. At zero the duck is neutral. It looks worried between −1 and −5 and sad at −6 or lower. The food balance and progress are stored on the Cardputer. GPS UTC accounts for time spent powered off after the clock was established.

In the Windows viewer, the mascot previews the food earned by the open recording. Hover over the duck to see the recording’s points.

### Device settings

Choose **Esc → Duck name**, type up to 14 characters, and press **Enter** to save it. Use **Del** to erase characters and **Esc** to cancel. Save an empty name to reset it. Your chosen name appears above the duck and stays on the Cardputer between restarts.

During a recording, the dashboard puts the seated duck in a front-facing convertible when GPS movement is classified as **Wardriving**. The duck breathes in the seat as the car gently shakes. Walking still uses the existing waddle animation.

Press **Esc** (the top-left backtick key) to open or close Settings. Use **;** and **.** to move, and **Enter** to select. On **Theme colors**, use **,** or **/** to cycle Custard, Pond, Sky, and Lilac. Changes apply immediately and carry across restarts.

Choose **Charging mode** with USB power connected and the Cardputer’s power switch on. Entering saves an active recording, dims the screen, and suspends Wi-Fi, Bluetooth LE, and GPS input. The dark screen shows the sleeping duck on the left and estimated battery percentage and voltage on the right. A sustained voltage rise enables a rough time-to-full estimate. The Cardputer ADV has no direct charge-current or charge-state readout, so unplug detection depends on a detectable USB connection or voltage trend. Press any key to return to Settings and restore normal brightness and the survey radios.

### Import recordings over USB

1. Leave the microSD card inserted, connect with a USB data cable, and boot the updated firmware normally.
2. Choose **Import from Cardputer**. WarWaddler selects the ESP32-S3 USB port when it finds a single match. **Check connection** shows how many recordings are on the card. Click **Import & clear SD recordings** to copy all `Rxxxxxxx.CSV` files.
3. Select a recording and click **Open selected**. The dialog lists previously imported recordings too. Copies stay in `%LOCALAPPDATA%\WarWaddler\Recordings` for later use. Clear the **Remove originals from the SD card after verification** checkbox to make a copy and keep the originals.

WarWaddler removes each recording only after verifying its SHA-256 hash and reading back the saved Windows copy. The transfer works on survey CSVs and leaves the food bank in the Cardputer’s settings partition. WarWaddler reconnects automatically after a dropped USB reply. If an import stops, run it again. Identical saved files are reused.

Each run gets a new CSV. Wi-Fi and BLE identifiers are pseudonymized with a fresh session key, so deduplication is per recording. The CSV stores elapsed time, signal strength, and channel when available. A fresh GPS fix adds the receiver’s approximate position. Signals with blank coordinate fields appear in the signal list and can be mapped after adding locations. Older Signal Route CSVs still import.

While recording, the firmware saves accepted GPS fixes independently of radio detections. Wi-Fi and BLE scans take separate position samples. The CSV keeps its original column layout and stores the route as GPS-only rows, with comment lines for GPS gaps and measured distance.

### Live route map

Press **M** to open the offline route map and **M** again to return to the dashboard. **R** still starts or stops a recording on the map. The north-up view automatically fits the session. The hollow start marker and filled current-location marker get smaller as the view zooms out. The upper-right timer shows elapsed survey time and holds the final time after stopping.

Measured miles accumulate between accepted fixes. The firmware filters small stationary changes and implausible jumps. After a gap of more than 10 seconds between usable fixes, two consistent fixes start a new segment. Squares mark the break, and the gap adds zero measured distance. The map simplifies long histories to fit a fixed 512-point buffer. The CSV retains the accepted route points and distance from before display simplification.

### WaddleBrain movement recognition

While recording, the dashboard shows **Resting**, **Warwalking**, **Warcycling**, **Wardriving**, or **Unknown**. The route map shows current GPS speed in mph. The default speed boundaries are 1, 5, and 18 mph, with a 10-second rolling average and sustained transitions to keep the mode steady around those boundaries. A brief GPS outage holds the last mode. After 15 seconds without a reliable speed sample, the mode returns to **Unknown**. Thresholds and delays are in `firmware/src/Movement.h`.

Completed CSVs include a `movement_speed_mph` comment with average moving speed and maximum valid speed, in that order. Each `movement_mode` comment stores a mode name, time in milliseconds, and measured route distance in millimeters. The firmware credits each accepted route segment to the mode active when it accepts the segment. Windows imports and saved copies retain these comments.

### WaddleBrain telemetry

Press **I** to open WaddleBrain and **I** again to return. Use **,** and **/** to page through movement, radio, GPS, and hardware. The screen shows **OBSERVING** while learning is disabled. Radio observations and mean RSSI come from completed scans in the last minute. New uniques are session-first discoveries saved in that window. Radio activity is Low below 30 observations, Moderate from 30 to 119, and High from 120 across both radios.

The microSD card stores a separate `Txxxxxxx.CSV` alongside each `Rxxxxxxx.CSV`. It records an aggregate snapshot about every ten seconds and at session end. The session ID matches the observation filename stem, and elapsed time uses the same clock. The Windows survey importer still transfers the observation CSVs. Telemetry files remain on the microSD card and can be opened directly in a CSV viewer.

The IMU reports acceleration in g and estimates device motion from recent acceleration variability. Smooth travel may show little IMU motion, so use the GPS speed alongside it. Sensor fields show `N/A` when unavailable. Queue utilization is `N/A` because writes are synchronous. Dropped observations count losses the firmware can see, including buffer overflow, the signal index limit, and reported row write failures. The firmware has no count of packets missed before they reached the scan results. SD errors count operations that report a failure.

### Operating profiles

Press **P** to cycle **Economy**, **Balanced**, and **Performance**. Balanced is the default. Changes apply between complete Wi-Fi and BLE rounds and carry across restarts. Page 5 of WaddleBrain shows the current profile, a queued change, and the timing it uses.

| Profile | Pause between rounds | Waddling display refresh | Telemetry snapshots |
| --- | --- | --- | --- |
| Economy | 2,500 ms | 160 ms | 20 s |
| Balanced | 750 ms | 80 ms | 10 s |
| Performance | 400 ms | 65 ms | 10 s |

All profiles listen passively, with 120 ms per Wi-Fi channel and a two-second BLE window in separate phases. Observation writes still flush after saved scans, with a five-second periodic flush for GPS route points. GPS fix handling and IMU sampling use the same rules in every profile.

New telemetry files retain the original columns and append the active profile, per-profile session times, and event information. A `profile_transition` row records the previous and new profiles at the session elapsed timestamp. Scan, battery, and heap columns identify the profile that produced the measurement. The original mean scan duration covers the whole session, and the appended mean and error counters cover the row's active profile.

### Performance evaluations

Page 6 of **I** shows evaluation progress, the last reward and reliability gate, and component scores. A waddle creates an `Exxxxxxx.CSV` on the microSD card with the same session ID as its observation and telemetry files. The timer uses session elapsed milliseconds independently of telemetry writes. The default window is 60 seconds. Switching profiles, stopping early, or an interrupted recording closes a partial window, which is archived with its reason and is ineligible for learning. Results and observation batches are counted in the window in which the firmware services them. Wholly unobserved windows after an unusually long pause are skipped.

Reward formula version 1 uses the following definitions. `clamp` limits a value to the range 0–1.

| Component | Nominal weight | Score |
| --- | ---: | --- |
| Recording reliability | 0.45 | Confirmed radio rows divided by confirmed rows plus observable drops and writes whose sync could not be confirmed. Intentional duplicates and packets the firmware never received are excluded. |
| Energy efficiency | 0.30 | N/A. Battery percent and voltage are logged as sample counts and ranges. They do not measure energy consumed. |
| Processing efficiency | 0.20 | Weighted mean of result handling (0.40), loop continuity (0.20), SD sync (0.25), and heap (0.15). See the definitions below. |
| GPS service quality | 0.05 | `1 - clamp(excess GPS poll time / receiver live time)`, available after at least three valid sentences and receiver live time covering a quarter of the window or 10 seconds, whichever is shorter. Fix coverage and checksum failures describe reception. |

Result handling is `1 - clamp(mean microseconds before explicit sync / 250000)`. SD sync is `1 - clamp(mean sync microseconds / 200000)`. Loop continuity is `1 - clamp(excess poll milliseconds / window duration)`, where only time beyond 150 ms between polls counts. For GPS, the excess counts only when serial bytes are waiting. Receiver live time and fix coverage each use a five-second freshness window. Heap is the mean of `clamp(minimum free bytes / 32768)` and `minimum / maximum` free heap sampled once per second. Missing SD or heap measurements are excluded, and the remaining processing weights are normalized. Completed scan times exclude the intentional pause between cycles and are logged for comparison. Scan frequency, discoveries, and RSSI confer no reward.

The firmware normalizes configured weights and redistributes the unavailable components' shares in proportion to the remaining weights. It logs the contributing components and effective weights. A reliability ratio below 98%, any reported SD error, or a recording interruption overrides the reward to zero and marks the result ineligible for learning. A pass requires at least five presented observations. Confidence is the sum of nominal weights multiplied by each available component's evidence factor. Those factors are `clamp(presented / 10)` for reliability, `clamp(completed cycles / 3)` for processing (scaled by 0.75 when sync or heap evidence is missing), and `clamp(receiver live fraction) × clamp(valid sentences / 10)` for GPS. Battery measurement confidence describes coverage only and is the average of `clamp(percent samples / 6)` and `clamp(voltage samples / 6)`.

Reward V1's measurements are retained in historical logs. The current firmware uses Reward V2 and its fixed scoring composition. See the Stage 8B section for the current eligibility and confidence rules.

### WaddleBrain learning engine (Stage 5A)

The following paragraphs describe the original engine. The current release uses the Stage 8F adaptive policy and Stage 8G integration checks.

Stage 5A introduced the contextual epsilon-greedy engine. Its 324 entries occupy 2,592 bytes. Stage 5B uses the same table for live learning, and synthetic tests use separate instances.

The table uses stationary, walking, cycling, or driving activity, the existing three radio activity levels, three battery bands, and three GPS bands. Battery is low below 25%, moderate through 60%, and high above 60%. Known GPS fix coverage is poor below 50%, moderate below 80%, and good from 80%. An unclassified or entirely new context falls back to Balanced. An evaluation without evidence that a GPS receiver was reporting cannot enter a GPS band.

Each accepted result updates the mean from the evaluator's versioned reward. An inconclusive window leaves the mean alone. A full, sufficiently sampled window that failed the reliability gate contributes zero only when the failure is explicitly confirmed as attributable to that profile. A different reward version requires a separate empty engine configured for that version.

With the default 20% exploration probability, exploration prefers the least sampled actions that have yet to reach three experiences. Exploitation chooses the highest mean among actions with at least three experiences, with ties resolved in the order Balanced, Economy, Performance. Confidence is an evidence indicator. It is zero until all three actions have reached the minimum, then combines the least sampled action's count relative to 20 and the reward gap relative to 0.15, each capped at 1. Thresholds are configurable in `firmware/src/LearningEngine.h`.

### WaddleBrain live learning (Stage 5B)

Manual is the power-on default. **L** cycles the learning modes and **P** selects the operating profile. Page 7 of **I** shows live learning and totals. Page 8 shows the three profile estimates and their sample counts, plus accepted, negative, and rejected counts for the current waddle. An action with no experience shows **UNTRAINED**. When a current context is unavailable, page 8 can show the last trained context with its own label.

Learning uses full evaluations that begin and end with the same known schema-2 context. It also requires at least three matching samples and fewer than 25% changed or unavailable samples combined. The learner updates the opening context. The first window may lack a usable starting context while radio measurements warm up. Switching modes or profiles midway leaves that window ineligible.

Each accepted evaluation can update the in-memory table once. Restarting reloads the latest compatible saved table and returns to Manual. Beginning a waddle resets session counters. A reliability failure can contribute zero only when it is confirmed as profile-attributable. The current recorder reports losses and SD faults without establishing that attribution, so those failures are rejected in live use.

The first learning event creates `Lxxxxxxx.CSV` alongside the session's existing files on microSD. It records the session ID, evaluation ID, elapsed milliseconds, starting and evaluated contexts, outcome and reason, and the evaluator's reward, confidence, version, and reliability gate. The evaluation ID counts rows published by the evaluator from 1 for each waddle. Match it with the evaluation CSV row or with the start and end elapsed timestamps.

### WaddleBrain shadow decisions (Stage 5C)

**L** cycles **Manual → Learning → Shadow → Autonomous → Manual**. Both Learning and Shadow can learn from eligible evaluations. Shadow also makes one advisory recommendation when an evaluation window opens. Entering Shadow during a waddle waits for the next window. **P** controls the actual profile in Shadow. Page 9 of **I** shows the recommendation, its reason, and the next window timer. Page 10 shows per-waddle and power-on decision counts.

The current advisor uses the adaptive policy described under Stage 8F. With no usable context or insufficient experience for exploitation, the fallback favors Balanced if eligible. Three consecutive context samples that differ from the opening context mark a recommendation stale. An evaluation that flags a substantial change can also mark it stale on close. The evidence category reflects recent sample support, variation, concentration and separation.

Shadow events are appended to `Sxxxxxxx.CSV` on microSD. Rows share a decision ID and link to the evaluation ID once it is available. A match means the recommended profile was already active when the decision was issued. A follow means a later manual transition reached a current recommendation that originally differed from the active profile. These counts describe agreement. Learning uses only the profile in the actual evaluation, and restart clears transient decision counts.

### WaddleBrain autonomous profiles (Stage 5D)

From Manual, press **L** three times to select **Autonomous**. Automatic profile selection runs during a waddle and uses 60-second evaluation windows. **I → page 11** shows the recommendation, pending transition, and countdowns. **Page 12** shows reliability protection and session counts. Press **P** to cancel a queued automatic change, return to Manual, and cycle the profile at the next safe scan boundary. Press **L** to leave Autonomous without requesting a different profile. The Cardputer boots in Manual and restores the last manually saved profile.

The controller considers only Economy, Balanced, and Performance. With valid context, the adaptive exploration policy can sample an untrained or stale profile. Exploitation checks for a gain greater than 0.05 when the active profile has an estimate. With insufficient context or evidence, the recommendation favors Balanced. Normal automatic changes require 120 seconds since the last applied profile change. Queued requests expire after 15 seconds and are rechecked for context and eligibility before applying. A successful change starts a fresh evaluation window. Learning uses that profile's actual, eligible evaluation.

A confirmed profile-attributable reliability failure temporarily restricts that profile for two minutes, or ten minutes after repeated failures. Reliability fallback can bypass the dwell if the active profile is restricted and Balanced is eligible. Reported SD faults, serious interruptions, and full evaluations that fail the 98% reliability gate without profile attribution return control to Manual and leave the current profile selected. The recorder does not currently establish profile attribution from its drop or SD counters. The confirmed-failure route is tested with explicit synthetic evidence.

Autonomous decision events are appended to `Axxxxxxx.CSV` on the microSD card. Decision IDs link requests, applied or cancelled outcomes, and later evaluations. Controller thresholds are in `firmware/src/AutonomousController.h`.

### WaddleBrain persistence (Stage 6)

Brain data is loaded from microSD at startup. The Cardputer always starts in **Manual**. Learned tables, lifetime counts, and profile experience survive restart. Sensor readings, pending decisions, and session state are transient.

Open **I → page 13** to manage the brain.

| Key | Action |
| --- | --- |
| **S** | Save the brain to microSD |
| **E** | Export a portable snapshot to `/WaddleBrain/Exports/BrainNNN.bin` |
| **U** | Preview `/WaddleBrain/Import.bin` for import |
| **B** | Preview the previous compatible backup |
| **X** | Request a reset of learned knowledge |
| **Enter / Esc** | Confirm or cancel a pending replacement |

To import an export, copy the selected file to `/WaddleBrain/Import.bin`, stop the waddle, press **U**, then confirm with **Enter**. Import replaces the model. Restore and reset also require confirmation while idle. A verified previous brain is kept as backup. The page shows elapsed time since a successful save in the current boot, with **N/A** before the first save.

Snapshots use an explicit little-endian format and CRC32. Current WDBR format 4 is 15,644 bytes and contains lifetime and recent evidence. The writer syncs and validates `brain.tmp` before rotating it to `brain.bin`, with the preceding compatible generation retained as `brain.bak`. On startup the newest valid generation wins. Older-format, incompatible or corrupt files displaced during rotation are kept as `KeepNN.bin`. Reward, context, operating profile and outcome semantics must match an import.

Dirty data saves at the end of a normally closed waddle and about every five minutes in an active learning mode. Saves run between scan cycles. A waddle counts toward the lifetime total when it closes normally with a saved scan or route point. The firmware has no orderly shutdown handler. Use **S** before removing power if the page shows unsaved data.

### WaddleBrain Intelligence Center (Stage 7)

Open **WaddleBrain** from WarWaddler’s toolbar. Choose **Import files** to pick a recording, diagnostic, or brain snapshot. The importer checks for sibling files with the same session ID. Choose **Import folder / microSD** for historical folders or an entire card, including its `WaddleBrain` folder. The existing USB importer transfers observation files. To use those files in the Intelligence Center, open **Filters and data scope** and choose **Import saved USB recordings**. Use the microSD folder for diagnostic logs and brain snapshots.

The Intelligence Center keeps byte-for-byte originals in `%LOCALAPPDATA%\WarWaddler\Intelligence`. Reimporting the same files does not add to counts. Historical logs and the selected brain’s lifetime counters have separate scopes. Firmware logs use elapsed time. Date ranges require an explicit UTC start in the observation CSV, written as `# session_start_utc=2026-11-27T19:00:00Z` when that start is known. File times are never used as survey dates. The Session Analysis route stays offline and places events only at verified receiver fixes or between two verified fixes within 15 seconds on the same route segment.

**Brain Management** groups and names local library entries independently of their binaries. It checks versions, CRC32, table values, and counters before allowing exact export or comparison. **Prepare card restore** backs up the brain slots present at the destination and stages a new `WaddleBrain/Import.bin`. On the idle Cardputer, open Brain Management with **I** and go to page 13. Press **U** to preview and **Enter** to confirm. An existing `Import.bin` must be moved or archived before another can be staged. **Export fresh brain** writes a compatible untrained snapshot for the same workflow. Use **X** on the device to preview a reset.

Run the isolated Stage 7 tests from the project root with `powershell.exe -ExecutionPolicy Bypass -File .\windows\tests\Test-Intelligence.ps1`.

### WaddleBrain environmental perception (Stage 8A)

Context schema 2 uses a cadence-limited median of paired passive radio sweeps and one rolling GPS evidence pipeline. Unknown context leaves learning ineligible and uses the existing conservative Balanced fallback. Schema-1 brain snapshots remain readable and exportable in Windows. Use a new schema-2 brain for learning on updated firmware. The recorder keeps incompatible local brain files during rotation, and historical CSVs remain importable.

See the [Stage 8A audit and validation report](stage-8a-perception.md) for formulas, thresholds, compatibility details, and the native firmware suite.

### WaddleBrain reward function (Stage 8B)

Reward V2 scores recording reliability (35%), survey adequacy (30%), resource efficiency (25%), and processing health (10%). It uses separate coverage gaps for passive Wi-Fi and BLE, enables an efficiency reward with adequate coverage and reliable recording, and preserves the independent safety gate. Reward V1 recordings and brains remain readable, and the Cardputer uses a fresh Reward V2 brain for new learning.

See the [Stage 8B reward audit and validation report](stage-8b-reward.md) for formulas, compatibility, and validation details.

### WaddleBrain failure-aware intelligence (Stage 8C)

Operational diagnostics keep confirmed profile faults, uncertain incidents, environmental limitations, and user stops visible. The learner uses a separate zero-utility terminal outcome for an isolated profile fault with a stable pre-action context. The safety controller can stop recording and enforce a temporary cooldown independently of learning. The Windows Intelligence Center reports logged attempts, completions, accepted scores, terminal negatives, and exclusions together.

Stage 8C retains Reward V2 and context schema 2. Earlier brain files remain readable and exportable in Windows. The device starts a fresh outcome-schema-2 model and preserves older files when rotating incompatible slots. See the [Stage 8C audit and validation report](stage-8c-failure.md).


### WaddleBrain learning integrity (Stage 8D)

The learner checks a single scoring contract, the weighted utility, and the active session, window, profile and context before updating. Stage 8D keeps compatible Stage 8C knowledge. New snapshots carry explicit evaluator and composition identities.

The [Stage 8D audit and validation report](stage-8d-integrity.md) describes the compatibility and migration rules.

### WaddleBrain statistical confidence (Stage 8E)

WaddleBrain tracks utility variability and how many waddles contributed to each profile estimate. Diagnostic logs and the Intelligence Center show evidence strength, why a profile was probed, and which profiles were eligible. Compatible older brains retain their utility estimates and accepted counts. Variability and outing counts become available as new outcomes are recorded.

[Stage 8E audit, policy comparison, and migration details](stage-8e-statistics.md)

### WaddleBrain adaptive memory (Stage 8F)

WaddleBrain preserves lifetime utility and outing evidence while using a separate weighted estimate for current decisions. Recent uncertainty grows when evidence ages, and eligible profiles can be rechecked periodically. The Intelligence Center displays both histories and recorded exploration reasons. Compatible brains from Stage 8E retain their lifetime statistics and begin measuring recent evidence with new outcomes.

[Stage 8F methods, simulation results, and compatibility](stage-8f-adaptive-memory.md)

### WaddleBrain V2 field-testing candidate (Stage 8G)

WarWaddler 1.2.6 integrates the six Stage 8 updates and adds end-to-end software validation. The device retains the Stage 8F learner and independent safety controls.

- [WaddleBrain V2 technical and validation report](stage-8g-integration.md)
- [WaddleBrain V2 user guide](waddlebrain-v2-user-guide.md)
- [Controlled field-validation plan](waddlebrain-v2-field-validation.md)

### A Duck's Life (1.2.7)

**Esc → Duck profile** shows mood, life history, settings and milestones on the Cardputer. Press **Enter** on the overview to feed the duck while idle. Export a `.wdl` file from **Profile data** and open it with **Duck Profile** in Windows. The original walking, seated, driving and charging artwork carries over.

[Release notes, controls and technical report](1.2.7-a-ducks-life.md)

### Map scans that lack GPS coordinates

Open the recording and choose **Map missing scans**. Enter a known latitude and longitude for a stationary survey, or choose a timestamped GPX track from the same outing and enter when you pressed **R** relative to the start of that track. WarWaddler estimates missing positions from the supplied data and keeps GPS coordinates already in the file. Use **Save mapped copy** to keep the result as a separate CSV. Turn **Basemap** off to view the route on the offline grid.

### Import cell tower observations

The Cardputer ADV’s built-in radio covers 2.4 GHz Wi-Fi and Bluetooth LE. To view cellular measurements collected by an external receiver, supply a CSV in this format and open it in the Windows app.

```csv
elapsed_ms,latitude,longitude,network_id,channel,rssi_dbm,radio
1300,40.704890,-74.051630,ce11000000000001,,-89,cell
```

Use a stable 16-digit hexadecimal ID for each tower within the file and measured signal strength in dBm. The radio column accepts `wifi`, `ble`, or `cell`. The channel field is optional for BLE and cellular rows.

## Windows releases and relocation

The installer defaults to `%LOCALAPPDATA%\Programs\WarWaddler`. The wizard lets you choose another program folder and an optional desktop shortcut. Run a newer installer to update an installed copy. Uninstall from Windows **Installed apps**. Recordings, intelligence originals, brain backups, viewer settings, the map cache, and diagnostic logs stay under `%LOCALAPPDATA%\WarWaddler` when you upgrade or uninstall. Portable and installed builds use the same data folder for your Windows account. **About** displays the program version, bundled firmware version, and data folder.

On startup the app can copy recognized recordings from the older `%LOCALAPPDATA%\SignalRoute\Recordings` folder, skipping identical files. Fresh tiles from `SignalRoute\TileCache` are reused as needed and copied with their original expiry. The original files stay in place. The offline grid and overlays are included. The optional OpenStreetMap street layer loads visible tiles on demand.

Copy the development tree to any writable folder. Keep `windows`, `firmware`, `docs`, and the repository README together. A clean relocation can omit `dist`, existing executables, and `firmware/.pio`. The installer and portable ZIP run independently of that tree. From the relocated project, a developer can run the full release build with:

```powershell
powershell.exe -ExecutionPolicy Bypass -File .\windows\Release.ps1 -BuildFirmware -DownloadTools
```


To rebuild the Windows release using the verified firmware supplied in a Git checkout, run the following command from the repository root.

```powershell
powershell.exe -ExecutionPolicy Bypass -File .\windows\Release.ps1 -FirmwareDirectory .\app\firmware -DownloadTools
```

PlatformIO is required only when building the firmware from source. To package an existing verified pair, use `-FirmwareDirectory <folder>` in place of `-BuildFirmware`. The script checks both pinned SHA-256 hashes in `windows/ReleaseVersion.xml` and verifies that the merged USB image embeds the application image. The same version file supplies the app, firmware, and build tool versions. A new firmware build is validated and records its actual checksums in the packaged firmware manifest.

`-DownloadTools` retrieves checksum-pinned Espressif assets and extracts Inno Setup into the local build cache in portable mode. To use an existing Inno Setup compiler, pass `-InnoCompiler <path-to-ISCC.exe>`. `-ToolsDirectory <folder>` reuses a prepared build cache. `-PortableOnly` can produce a ZIP without an installer compiler. These tools are build inputs. The app ships with its resources and standalone flashing utility.

The release lands in `dist/<app-version>` by default. It includes `WarWaddler-Setup.exe`, the versioned installer, an extracted `portable` application, the portable ZIP, and `SHA256SUMS.txt`. Use a new output directory for repeated builds of the same version. Release checksums verify these exact artifacts. Builds can include toolchain timestamps. The local build uses no Authenticode signing certificate.

## Project files

| Path | Contents |
| --- | --- |
| `dist/<version>/portable/WarWaddler.exe` | Windows executable |
| `firmware/platformio.ini` | ESP32 board and library configuration |
| `firmware/src/main.cpp` | Cardputer ADV logger |
| `windows/` | C# source and Windows build script |

To build just the Windows executable for development, run `powershell.exe -ExecutionPolicy Bypass -File .\windows\Build.ps1` from the project root. The build script uses the Windows .NET Framework compiler. Use `-OutputPath <file>` to compile separately while another copy is open.

## Verification

Run `windows/tests/Test-Intelligence.ps1` for local import, map, and brain library checks. Run `windows/tests/Test-Release.ps1 -ReleaseDirectory .\dist\<app-version>` for release checksums, firmware validation, and a launch from a separate working directory. The optional `-InstallerLifecycle -InnoCompiler <path-to-ISCC.exe>` test performs a temporary per-user install, upgrade, and uninstall. Use a Windows account where WarWaddler is uninstalled and its desktop shortcut is absent. The tests use a separate data folder.

Both ESP32 images build with PlatformIO. The viewer accepts both recording formats and supports radio filtering and both heatmaps. The published release was validated in software. On-device validation is tracked in the field-validation plan.
