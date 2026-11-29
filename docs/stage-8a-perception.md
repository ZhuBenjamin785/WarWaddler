# Stage 8A environmental perception

## Audit of schema 1

- EnvironmentalTelemetry sums Wi-Fi records and distinct BLE advertisers across a minute. Economy inserts a 2,500 ms pause after a round, Balanced 750 ms and Performance 400 ms. Counts per minute consequently include the effect of choosing the profile. The two radios also have different capture mechanisms. Motion, travel between scans, regulatory channel coverage, and incomplete or saturated results limit comparability.
- The live context uses session-to-date GPS reception, the evaluator uses the current evaluation window, and its context-change check compares raw fix fractions across window halves. A receiver may lose fixes while its NMEA output continues. On-device polling delays can also make data arrive late. The dashboard/update cadence varies by profile.
- Movement comes from the GPS speed tracker and its existing hysteresis. Sensor reports may be delayed by the work and loop cadence of each profile. Battery percentage has load-dependent behavior and the existing telemetry samples battery on profile transitions. IMU-derived motion can contribute to the evaluator's raw context change diagnostics but is outside the 108-cell key.
- Before a window, main classifies the live observation for learning, shadow recommendations, and autonomous proposals. The evaluator collects in-window data. LiveLearning compares the two labels, and LearningEngine derives the training key from the completed evaluation. The controller also revalidates context before using a queued proposal. The brain codec already checks a context schema tag before restoring learned values.

## Schema 2 design

Use paired passive Wi-Fi and BLE scan results as a relative activity index. Count valid AP records from one full Wi-Fi sweep and distinct BLE addresses from one completed two-second listen. Exclude partial results, overflow, mismatched observed durations, and rounds spanning a movement transition. Use nominal configured exposure rather than dividing by host wall time, which includes scheduling and callback delay. Wi-Fi dwell remains 120 ms per configured channel. BLE listens at 60/80 duty cycle, or 1.5 nominal receive seconds per round. The driver exposes configured scan parameters and aggregate results. [ESP-IDF Wi-Fi driver documentation](https://docs.espressif.com/projects/esp-idf/en/v4.4/esp32/api-reference/network/esp_wifi.html) Timing bounds are a plausibility gate. The index is a proxy for comparable observations, with no expectation of invariance on a moving route where successive positions differ.

The initial index is `I = (W/20 + B/12) / 2 = (3W + 5B) / 120`. The two reference counts calibrate a relative activity index across the different radio scales. Limit accepted pairs to one per eight seconds, take the median of the latest three retained pairs, require all three within 40 seconds and the newest within 18 seconds. Bands break at 0.5 and 1.5 with a 0.1 hysteresis margin. The bounds are provisional and require later controlled field measurement.

Measure GPS availability with up to 20 one-second samples. Include a sample only while fresh NMEA confirms a reporting receiver and no recent delayed serial service made it ambiguous. A fix counts if present and no more than five seconds old, matching the route freshness limit. Report fresh, stale, unavailable, insufficient or delayed-service evidence separately. Use `G = fresh samples / credible receiver samples`, at least six samples, and poor/moderate/good boundaries at 50% and 80%, with five percentage points of hysteresis. When the receiver goes silent, withhold the classification until evidence returns. Preserve the existing raw GPS outcome and reward diagnostics.

Freeze the opening snapshot before the profile can change. Test subsequent snapshots only for stability and train its opening key. Preserve the table size and version the semantics. Firmware starts with an empty schema-2 table when legacy files are present and uses the existing archive rotation. Never map a schema-1 estimate onto schema 2.

## Classifier configuration

Firmware constants live in `firmware/src/EnvironmentContext.cpp`, `EnvironmentContext.h`, `Movement.h` and `PerformanceEvaluator.h`.

| Dimension | Evidence and thresholds | Rationale |
| --- | --- | --- |
| Radio | Three comparable Wi-Fi/BLE pairs. At least eight seconds between accepted pairs, a 40-second horizon, and a newest pair no older than 18 seconds. Wi-Fi completion observed between 0.9 and 3.5 s, BLE between 1.75 and 2.7 s. Activity index cutoffs 0.5 and 1.5 with a 0.1 margin. | One nominal sweep of each radio gets equal weight after scaling. The median reduces the influence of one outlier. Both timers gate comparable sweeps without treating delay as extra exposure. Incomplete, truncated, mistimed, and movement-spanning rounds cannot enter the median. Existing valid pairs age out normally after a failed round. |
| GPS | 20-second window with one sample per second and at least six credible samples. Fresh NMEA at most 2.5 seconds old, fix at most five seconds old. A poll gap over 150 ms with queued serial data excludes that sample and holds uncertain status for five seconds following the last detected delay. Bands at 50% and 80%, with a five-point margin. | Valid NMEA with stale/missing fixes is evidence of weak availability. Receiver silence or a delayed local consumer cannot establish how good reception was. Observations resume as soon as service recovers and the sample minimum is met. |
| Movement | Existing GPS movement classifier, with a reliable speed measurement no older than 2.5 seconds for the context key. Retains the existing movement smoothing. A known mode change clears radio pairs from the old mode. | Reuse the same stabilized walking/cycling/driving modes as the main UI without adding another transition delay. |
| Battery | Independent five-second sampling schedule and ten-second freshness. Initial cutoffs at 25% and 61%, with a two-percentage-point margin on transitions. | These preserve the existing integer battery bands and reduce switches caused by small battery fluctuations. |
| Window | Identical valid opening and closing keys, at least three matching samples, and changed + unknown share strictly below 25%. Sample once a second. A closing snapshot more than one second late is invalid. | Reject ambiguous windows or windows that crossed an environmental boundary. Confirm the original label at closing and retain it for any training update. |

Hysteresis moves each threshold away from the currently occupied band. The context index remains `(((movement * 3 + radio) * 3 + battery) * 3 + gps)`, with zero-based input categories. Schema 2 still has 108 contexts and three profile actions per context. Unknown dimensions invalidate the key without adding cells. Recommendations without a usable key use the existing conservative Balanced fallback, subject to the existing control restrictions. There is no learning update without a stable key, including for synthetic confirmed profile failures.

The telemetry CSV includes the normalized index, accepted pairs, last scan rejection reason, GPS evidence and credible/fix sample counts, individual bands, and the versioned context ID. Evaluation CSVs retain opening and closing keys, their evidence reasons, and the matching, changed and unknown counts. The reason mask stores four nibbles, low to high for movement, radio, battery and GPS. Codes are 0 ready, 1 insufficient, 2 stale, 3 unavailable, 4 incomplete, 5 truncated, 6 duration, 7 uncertain motion, and 8 host GPS service delay. GPS state codes are 0 fresh fix, 1 stale fix, 2 searching, 3 no receiver data, and 4 host delay.

## Compatibility

Existing observation schemas, GPS route logging, reward calculation, scan schedules, radio settings, and learning algorithm versions are preserved. Decision and learning logs now tag the context schema. The Windows Intelligence Center reads legacy logs and preserves the original snapshot bytes for export. Schema-1 and schema-2 models cannot be compared as compatible models or restored interchangeably. On the Cardputer, a schema-1 brain never supplies actions to a schema-2 model. With no compatible snapshot, the updated firmware begins in Manual with an empty current model. A legacy slot that blocks a later save is rotated to `WaddleBrain/KeepNN.bin` using the existing preservation rules. Copy the old brain to a separate backup before updating if you want to retain readily accessible rollback material.

## Verification

Run the deterministic suites from the project root with a native C++11 compiler and Windows PowerShell.

```powershell
powershell -ExecutionPolicy Bypass -File firmware/tests/Test-Stage8A.ps1
powershell -ExecutionPolicy Bypass -File windows/tests/Test-Intelligence.ps1
```

The firmware suite exercises equivalent synthetic scan results with real Economy, Balanced, and Performance pause settings, activity bands, invalid sweeps, missing and stale data, receiver loss and recovery, delayed local GNSS service, movement changes, hysteresis, rollover, closing-boundary drift, immutable training labels, byte-for-byte schema-1 archives, and passive radio guards. It also runs the existing selection, live learning, shadow, autonomous, and persistence regressions. The Windows checks exercise historical imports, schema-2 parsing, archived brain handling, maps, storage and the Intelligence Center.

## Remaining limits and later field checks

- The radio index measures relative observations per nominal paired sweep. It can depend on Wi-Fi channel coverage, BLE advertiser intervals and address changes, saturation, radio coexistence, and how quickly the receiver travels between sweeps. A rule that excludes invalid scans can itself change which environments become trainable. Record the accepted/failed/truncated counts and compare the share of unknown contexts by profile.
- Run matched stationary and route repeats in randomized profile order. Hold device placement and GPS setup constant. Compare radio index distributions and classifications at matched positions and speeds, with confidence intervals and a count of unmatched segments. Include a dense environment that can saturate the scan result list.
- Compare GPS evidence with a timestamped reference receiver in open sky, during obstruction, and during recovery. Reproduce busy SD writes and compare host-delay flags with serial servicing gaps. Measure typical reacquisition and time until a window becomes eligible.
- Compare battery readings at matched charge states under the three profiles, USB power and battery power. A fixed sample cadence cannot remove load-related voltage changes. Thresholds are provisional until controlled measurements show how often bands actually change.
- Replay an interrupted recording, verify Manual startup and profile override, and check that a long recording preserves routes and CSVs across GPS and scan gaps. Physical and on-device testing remain for a separate stage.



## Final firmware build and resource use

PlatformIO built the release target with platform `espressif32@6.9.0`, board `m5stack-stamps3`, Arduino, and `pio run -e cardputer-adv -t flash_images`. The link retained all three permanent ESP radio wrappers. Both flash images were packaged and passed checksum and merged-image layout validation.

| Resource | Stage 8A | Change from 1.1.2 |
| --- | ---: | ---: |
| Static RAM | 88,428 / 327,680 B (27.0%) | +456 B |
| Firmware flash within app partition | 1,644,649 / 3,342,336 B (49.2%) | +3,572 B |

The linked ELF assigns 240 B to environmental perception and 48 B to each retained decision snapshot. Those 336 B are included in static RAM. The bounded model table still takes 2,592 B, and the new perception layer allocates zero heap memory. A snapshot value is 48 B on this target. The telemetry row buffer grew by 192 B on the stack, from 576 to 768 B. These figures describe source buffers and linked storage. Peak stack and free heap on physical hardware remain unmeasured.

The final native build passed seven test programs, including the six Stage 8A test groups and the previous firmware regressions. The Windows suite passed 41 checks and parsed and filtered 32,000 synthetic telemetry rows in under a second on this machine. The portable build launched from an unrelated working directory with an absent PlatformIO path and kept its synthetic user data. Release checks also verified the bundled icon, version, firmware layout, checksums, and esptool. Reception and classification accuracy remain for controlled field testing.

## Files modified

- Firmware perception and integration in `EnvironmentContext.h/.cpp` and `main.cpp`.
- Firmware evaluation and learning in `PerformanceEvaluator.h/.cpp`, `LiveLearning.h/.cpp`, and `LearningEngine.h/.cpp`. The existing brain codec reads its context version from the shared constant.
- Firmware diagnostics in `EnvironmentalTelemetry.h/.cpp`, `EvaluationCsv.cpp`, `LearningCsv.cpp`, `ShadowCsv.cpp`, and `AutonomousCsv.cpp`.
- Windows compatibility and inspection in `IntelligenceBrain.cs`, `IntelligenceData.cs`, `IntelligenceDashboard.cs`, `IntelligenceLibrary.cs`, `IntelligenceManagement.cs`, `IntelligenceSessions.cs`, and `IntelligenceWindow.cs`. `ReleaseVersion.xml` pins version 1.2.0 and both firmware checksums.
- Native test fixtures and cases under `firmware/tests`, including `Test-Stage8A.ps1` and the mocked vendor headers used by `RadioPolicyTests.cpp`. Windows schema tests are in `windows/tests/IntelligenceTests.cs`.
- Project documentation in this report and `README.md`.

