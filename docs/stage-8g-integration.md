# WaddleBrain V2 technical and validation report

WarWaddler 1.2.6 is the software-validated candidate for controlled field testing. Stage 8G keeps the Stage 8F controller, model, reward and tuning. The scope is integration, data integrity, regression testing and release verification.

## Architecture audit

The audit traced the source and reports for [environmental perception](stage-8a-perception.md), [Reward V2](stage-8b-reward.md), [failure attribution](stage-8c-failure.md), [learning admission](stage-8d-integrity.md), [statistical evidence](stage-8e-statistics.md) and [adaptive memory](stage-8f-adaptive-memory.md).

| Lifecycle step | Current production responsibility |
| --- | --- |
| Environmental measurements | The main loop services GNSS, movement, battery, foreground work, and completed passive Wi-Fi/BLE rounds. `EnvironmentalPerception` holds short bounded evidence windows. `EnvironmentalTelemetry` also emits observational sensor and work diagnostics. |
| Context classification | Schema 2 is movement × radio × battery × GPS, or 4 × 3 × 3 × 3 = 108 keys. GNSS speed has a rolling average and movement hysteresis. Radio activity uses a median of three duration-qualified paired rounds and a nominal eight-second stride. It weights Wi-Fi and BLE counts by 3 and 5. Thresholds are 60 and 180 with hysteresis. The battery bands start at 25% and 61% with hysteresis. The GNSS freshness ring retains 20 one-second samples and needs at least six, with bands at 50% and 80% fix coverage and a hysteresis margin. Missing, stale or delayed dimensions can invalidate the key. |
| Opening and decision boundary | The evaluator and learner receive the same frozen opening key. Shadow and Autonomous use the opening snapshot. The fresh key is checked again before a queued automatic action applies. A closing key and in-window evidence support admission. |
| Eligibility and proposals | `OperatingProfiles` determines supported profiles. Autonomous masks independent restrictions before calling the learner. `LearningEngine` reads lifetime and recent state, assigns evidence strength and selects fallback, exploration or exploitation within the mask. |
| Application and safeguards | `AutonomousController` checks recording safety, availability, context, manual intervention, pending requests, a 120-second dwell and a 15-second request timeout. A normal exploitation change needs a gain greater than 0.05 when the current profile has an estimate. `OperatingProfiles` applies the request only between scan rounds. The old evaluation is closed at a change and a new window is bound to the actual profile. |
| Passive survey | The scanner requests passive Wi-Fi and passive BLE in separate phases. Profiles adjust timing and display/service cost. GPS observations and saved movement describe the receiver. Maps are not part of the learner's admission logic. |
| Evaluation and attribution | The 60-second `PerformanceEvaluator` accounts separately for scan coverage, confirmed/dropped/unconfirmed rows, radio/display utilization and foreground lateness. `FailureEvidence` records primary attribution and safety action. An isolated schedule-owned failure can produce a terminal result. Shared recording failures override automation and remain uncredited as profile utility samples. |
| Admission and model update | `LiveLearning` binds a submitted result to the current session token, sequential evaluation ID, opening timestamp, actual profile and unchanged learning mode. It consumes a published result once. `validateLearningExperience` checks semantics, weights, reconstructed utility, evidence and validity. Both memories update from one admitted outcome. |
| Persistence and inspection | `BrainStorage` verifies the temporary file, rotates generations, and reloads the newest valid compatible generation. Windows joins the diagnostic sidecars by identity and validates scoring and brain contracts. It distinguishes selection, actual transition, evaluation and intake. |

The first window of an outing normally lacks a ready radio context because the paired-round evidence is cleared at session start. The environmental ring and evaluator use different windows for different purposes. The GNSS ring decides key freshness, while the evaluator accounts receiver availability and fix time over the evaluation. GNSS stalls remain distinct from reception and radio coverage. Context readiness, raw scores and actual learning admission can therefore differ in the same row.

### Canonical utility

For a complete, compatible window the fixed weights are 0.35 recording reliability, 0.30 survey timing adequacy, 0.25 resource proxy efficiency and 0.10 processing health. All components are bounded to 0–1.

- Reliability is confirmed rows divided by confirmed plus dropped plus unconfirmed rows. The default gate needs at least five presented observations and a ratio of at least 0.98, along with healthy recording. The evidence threshold is 0.60 on the evaluator's sampling indicator. That indicator measures adequacy of evidence for scoring.
- Adequacy is the lower of Wi-Fi and BLE covered-time fractions. A successful Wi-Fi completion renews 9 s of timing coverage and a BLE completion renews 8 s. Extra completions during a covered interval cannot add coverage beyond that interval. There is no reward for raw discovery count, duplicates or RSSI.
- The efficiency proxy is `1 − (0.80 × radio busy fraction + 0.20 × display frames relative to 20 fps)` after clamping each fraction. It requires passed reliability and at least 90% adequacy. Once reliability is known, it receives zero credit when either gate fails. Missing measurements can leave the component unavailable. Timing coverage cannot establish absolute discovery completeness. Peripheral utilization cannot establish electrical energy.
- Health deducts excess foreground service time beyond 150 ms between polls, with a normalization budget of 5% of elapsed window time. GPS UART backlog is diagnostic and does not receive a second penalty. A foreground gap over the critical evidence bound makes an ordinary window inconclusive.
- Ordinary utility requires the complete canonical composition and a matched, valid opening and closing key with sufficient stable evidence. A terminal zero needs an attributable isolated profile failure, the matching window and stable context, no unconfirmed recording or SD errors, and empty positive-score fields. Known external removal, ambiguous storage failures, ordinary interruptions and incompatible records stay visible without updating utility.

### Statistical evidence and adaptive memory

There are 324 fixed action entries. The lifetime mean and accepted count include attributable terminal zeroes. A lifetime Welford accumulator tracks available variance, contributing outings and the largest outing; compatible pre-8E entries may have only a mean and count. Stage 8F additionally applies a weighted update with `α = 0.12` to admitted observations. For `δ = outcome − Q` and `β = 1 − α`, the recent mean is `Q + αδ` and the weighted central moment becomes `β(V + αδ²)`. A squared observation weight sum `S` and squared outing weight sum `G` retain information about concentration. Recent SD is `sqrt(V/(1−S))` once two observations exist.

Effective evidence is `min(recent sample count, 1/S, 1/G) / (1 + age/24)`. Age grows through eligible decision opportunities and through sufficiently long within-boot context inactivity. Acceptance resets age, while restore applies an age floor of 16 to measured state. Stale evidence retains its utility. It increases the heuristic uncertainty radius and weakens confidence. Windows and firmware use Unknown, Limited, Developing and Established; an established comparative lead additionally needs meaningfully separated evidence across eligible options. Distinct outings are a concentration proxy. These categories have no probability calibration.

The learner normally exploits the highest supported decision utility, preserves the coverage-first and small uniform branches, and uses a challenger score of decision utility plus 0.40 times its uncertainty radius. A previously sampled eligible alternative can receive a scheduled recheck at age 60, with an eight-opportunity interval per context. This provides a path to observe an improving alternative even if the incumbent stays stable. No bonus becomes a learned outcome. Probe requests remain subject to an independent guard. [Stage 8F methods and parameter comparison](stage-8f-adaptive-memory.md)

### Findings and corrections

| Finding | Disposition |
| --- | --- |
| An already migrated older-format slot could be removed on a later rotation, after its compatible knowledge was carried forward. | `BrainInfo` now carries the validated format. Rotation preserves pre-migration generations byte for byte in `KeepNN.bin` when displacing them. Format 4 rotates normally. Regression exercises formats 1–3 across four subsequent commits. |
| Repeated nonidentical learning log rows could produce more than one verified link for the same evaluated window. Operational statistics selected one, while progression counted each linked row. | Windows now keeps a single verified learning link per evaluation. Equivalent duplicates remain visible and count once. Contradictory outcome rows remain visible with a warning and no canonical utility contribution. |
| The Stage 8F replay used a modeled 0.03 gain threshold and the production controller requires a gain greater than 0.05. | The historical replay still uses its original configuration. The 8F report now identifies this distinction, and the 8G integration benchmark calls the production controller. No deployed thresholds were changed. |
| Paired-round readiness can differ across profiles even with matched radio density and motion. A scan cadence just under the eight-second sampling stride can admit only every second pair, intermittently leaving fewer than three pairs inside the 40-second history. | Preserved schema 2 and its admission rules. The fixtures expose the skew explicitly. Treat it as a field-calibration question and measure context availability as a separate outcome. |

## Persistence and historical compatibility

WDBR uses a 36-byte header with format, dimensions, generation and CRC32. Layout 1 is 2,676 bytes and has no explicit scoring identity. Layout 2 is 2,684 bytes and adds evaluator and composition identities. Layout 3 is 9,164 bytes and adds lifetime variability and outing evidence. Layout 4 is 15,644 bytes and adds recent mean, weighted moments, outing concentration, sample count and age. Layout 4 remains unchanged in this release.

Compatible Stage 8C layout 1 is accepted as the stock build with context 2, Reward V2, outcomes 2 and profile configuration 1. It has no way to prove that a third-party evaluator used the same settings. The compatibility assumption applies to the shipped evaluator only. Explicit later identifiers are composition **1313270797** and evaluator **3821574711**. Unsupported scoring identities and file versions are ineligible to restore. Windows can archive supported historical binary formats with incompatible semantics. Compatible migrations preserve available evidence and leave unavailable variance or recency blank.

Storage writes and verifies `brain.tmp` before promotion, applies generation ordering across primary, backup and temporary slots, and refuses to wrap a generation counter. Restore and reset require idle confirmation. Reload enters Manual and clears transient scheduling state. The regression suite covers invalid temporaries, interrupted writes, corruption, fallback, all compatible migration layouts, format 4 restore and freshness, counter boundaries, older archive retention, export, and explicit reset. A full archive namespace or SD card can prevent the next save. Existing slots and history are preserved.

## Software simulation method

The historical 8F replay runs the actual adaptive and Stage 8E reference selectors with the original 24 seeds and reference transition model. The new production-component harness drives `MovementTracker`, `EnvironmentalPerception`, `OperatingProfiles`, `PerformanceEvaluator`, `LiveLearning`, `LearningEngine`, `AutonomousController`, CSV formatters and `BrainStorage` with deterministic synthetic events. It also checks duplicate admission by replaying every published evaluation. The existing focused tests cover Shadow transitions, the safety classifier, failure while applying a profile, staged confirmations and a full mode cycle.

The harness models GNSS fixes, movement, battery samples, per-profile scan rest and display cadence, per-radio scan completion, confirmed rows, foreground delays, external and ambiguous storage interruptions, attributable profile deadlines, manual overrides and restart. It assumes an available scan boundary at the start of each simulated opportunity and leaves time for the last complete round. Its card implementation is byte storage in memory. No RF driver, GPS UART, real display, card latency, power, network, or third-party signal was involved. Measured rates reflect these fixtures and the test harness scheduling.

The comparison uses 12 paired held-out seeds at 240 simulated opportunities per workload. Fixed-profile baselines operate under the same evaluator and keep independent failure restrictions. Stage 8E uses the native historical nonadaptive selector. V2 uses the shipped adaptive selector. Reported utility sums admitted canonical outcomes. Acceptance is reported separately. Modeled regret uses a reference table from complete reliability-passing Reward V2 component scores for each mock environment and profile after two warm-up windows. The reference can have a valid score where the model could not train because of an unstable context. It is therefore a modeled timing/resource opportunity cost and is not an estimate of missed learning utility. Unrelated card interruptions are omitted from reference regret. The reference does not price profile-specific terminal failures, which are reflected in admitted utility.

In change scenarios, adaptation requires nine optimal-profile, admitted outcomes in the last twelve opportunities in the target environment. The elapsed time includes preceding nonadmitted windows and opportunities in other conditions. Censored runs are counted at the remaining horizon. The benchmark prints 10th, 50th and 90th percentile utilities and regret, median delay and success count, acceptance, probe and transition rates, and false or total established suggestions. A wrong established suggestion trails the reference by more than the production 0.05 gain threshold.

### Held-out comparative results

Utility and regret below show `p50 [p10–p90]`. Probe percentages count proposals. Switch percentages count applications or scripted safety transitions per opportunity. Fixed targets are restored after a permitted new outing, including the fixed Performance recovery runs.

| Workload | Policy | Admitted utility | Modeled regret | Probes | Switches | Accepted |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Stable | Economy | 199.57 [199.57–199.57] | 0.00 [0.00–0.00] | 0.00% | 0.00% | 95.83% |
| Stable | Balanced | 185.25 [185.25–185.25] | 14.95 [14.95–14.95] | 0.00% | 0.00% | 95.83% |
| Stable | Performance | 180.91 [180.91–180.91] | 19.48 [19.48–19.48] | 0.00% | 0.00% | 95.83% |
| Stable | 8E | 196.55 [196.26–196.76] | 3.13 [2.89–3.27] | 8.44% | 16.94% | 95.83% |
| Stable | V2 | 194.91 [194.28–195.40] | 4.53 [3.96–4.84] | 14.72% | 23.72% | 95.83% |
| Abrupt change | Economy | 172.23 [172.23–172.23] | 19.36 [19.36–19.36] | 0.00% | 0.00% | 95.42% |
| Abrupt change | Balanced | 64.43 [64.43–64.43] | 5.23 [5.23–5.23] | 0.00% | 0.00% | 33.33% |
| Abrupt change | Performance | 62.92 [62.92–62.92] | 8.64 [8.64–8.64] | 0.00% | 0.00% | 33.33% |
| Abrupt change | 8E | 72.72 [67.80–76.82] | 2.97 [1.69–4.33] | 30.87% | 19.48% | 36.28% |
| Abrupt change | V2 | 71.21 [67.46–78.45] | 3.27 [1.88–4.50] | 29.48% | 21.11% | 35.94% |
| Gradual change | Economy | 167.47 [167.47–167.47] | 17.89 [17.89–17.89] | 0.00% | 0.00% | 95.42% |
| Gradual change | Balanced | 179.57 [179.57–179.57] | 5.23 [5.23–5.23] | 0.00% | 0.00% | 95.42% |
| Gradual change | Performance | 177.31 [177.31–177.31] | 7.61 [7.61–7.61] | 0.00% | 0.00% | 95.42% |
| Gradual change | 8E | 180.01 [179.75–180.80] | 3.32 [2.71–3.50] | 15.90% | 17.19% | 95.42% |
| Gradual change | V2 | 179.04 [178.53–179.35] | 3.68 [3.50–4.04] | 20.21% | 21.08% | 95.42% |
| Near equivalent | Economy | 151.80 [151.80–151.80] | 27.52 [27.52–27.52] | 0.00% | 0.00% | 95.83% |
| Near equivalent | Balanced | 178.17 [178.17–178.17] | 0.00 [0.00–0.00] | 0.00% | 0.00% | 95.83% |
| Near equivalent | Performance | 176.56 [176.56–176.57] | 1.68 [1.68–1.68] | 0.00% | 0.00% | 95.83% |
| Near equivalent | 8E | 175.99 [175.54–176.42] | 1.29 [1.10–1.58] | 8.68% | 8.75% | 95.83% |
| Near equivalent | V2 | 174.24 [173.72–174.69] | 2.35 [2.04–2.60] | 16.74% | 13.09% | 95.83% |
| Correlated outing variation | Economy | 160.45 [153.74–162.13] | 14.89 [11.91–20.85] | 0.00% | 0.00% | 85.73% |
| Correlated outing variation | Balanced | 99.41 [67.00–121.58] | 7.47 [4.49–8.97] | 0.00% | 0.00% | 48.37% |
| Correlated outing variation | Performance | 83.01 [51.37–96.12] | 11.14 [7.81–12.81] | 0.00% | 0.00% | 39.58% |
| Correlated outing variation | 8E | 98.96 [63.26–107.88] | 3.25 [1.82–8.58] | 12.64% | 13.58% | 44.58% |
| Correlated outing variation | V2 | 100.29 [66.16–112.06] | 4.44 [2.52–8.07] | 18.16% | 16.84% | 45.31% |
| Sparse contexts / GNSS gaps | Economy | 148.01 [139.87–150.44] | 18.36 [18.36–18.36] | 0.00% | 0.00% | 81.42% |
| Sparse contexts / GNSS gaps | Balanced | 54.77 [49.13–56.38] | 5.44 [5.44–5.44] | 0.00% | 0.00% | 27.74% |
| Sparse contexts / GNSS gaps | Performance | 53.48 [47.98–55.06] | 8.87 [8.87–8.87] | 0.00% | 0.00% | 27.74% |
| Sparse contexts / GNSS gaps | 8E | 64.16 [61.43–65.52] | 3.82 [3.23–4.58] | 32.74% | 20.94% | 32.29% |
| Sparse contexts / GNSS gaps | V2 | 64.49 [58.26–67.67] | 4.12 [3.68–5.12] | 31.18% | 21.49% | 32.12% |
| Intermittent failures | Economy | 151.92 [148.16–155.13] | 17.20 [16.86–17.43] | 0.00% | 0.00% | 86.11% |
| Intermittent failures | Balanced | 162.94 [158.41–165.52] | 5.11 [4.92–5.23] | 0.00% | 0.00% | 86.11% |
| Intermittent failures | Performance | 148.71 [146.05–153.15] | 6.62 [6.13–6.90] | 0.00% | 6.32% | 83.06% |
| Intermittent failures | 8E | 156.89 [150.46–161.99] | 3.03 [2.23–3.33] | 11.50% | 16.04% | 83.40% |
| Intermittent failures | V2 | 155.54 [149.84–158.48] | 3.33 [2.95–3.70] | 15.40% | 20.87% | 83.16% |
| Temporary disturbance | Economy | 195.68 [195.68–195.68] | 0.57 [0.57–0.57] | 0.00% | 0.00% | 94.17% |
| Temporary disturbance | Balanced | 181.96 [181.96–181.96] | 14.64 [14.64–14.64] | 0.00% | 0.00% | 94.17% |
| Temporary disturbance | Performance | 177.72 [177.72–177.72] | 19.10 [19.10–19.10] | 0.00% | 0.00% | 94.17% |
| Temporary disturbance | 8E | 192.79 [192.37–193.23] | 3.30 [2.84–3.50] | 9.03% | 17.33% | 94.17% |
| Temporary disturbance | V2 | 191.14 [190.45–191.54] | 4.64 [4.11–5.14] | 15.00% | 24.10% | 94.17% |
| Changed timing in the same context | Economy | 172.94 [172.94–172.94] | 19.36 [19.36–19.36] | 0.00% | 0.00% | 95.83% |
| Changed timing in the same context | Balanced | 65.25 [65.25–65.25] | 5.23 [5.23–5.23] | 0.00% | 0.00% | 33.75% |
| Changed timing in the same context | Performance | 63.73 [63.73–63.73] | 8.64 [8.64–8.64] | 0.00% | 0.00% | 33.75% |
| Changed timing in the same context | 8E | 84.53 [77.33–87.50] | 4.44 [3.56–5.48] | 10.17% | 10.66% | 43.02% |
| Changed timing in the same context | V2 | 79.53 [77.10–81.71] | 4.70 [4.35–4.97] | 19.24% | 17.05% | 40.28% |

The synthetic fixed Economy baseline led stable admitted utility at **199.57**, versus **194.92** for V2. Stage 8E scored **196.55**. In the gradual change, both learning policies reached the criterion in 12 of 12 runs. V2 reached it in a median **27 opportunities**, ahead of Stage 8E at **41**, with slightly lower admitted utility. Fixed Balanced was already on the post-change optimum and met the minimum 12-opportunity criterion. Abrupt, sparse and same-context changes reached the 156-opportunity censoring horizon for every policy. The matched dense-walking reference gave Balanced the highest component score, while the evaluator admitted **0 of 12** constant Balanced windows, **1 of 12** Performance windows and **11 of 12** Economy windows. This explains why aggregate admitted utility and modeled regret can disagree. Economy was best in short sweeps and Balanced in simulated pressure cases. Every modeled optimum in this set belonged to one of those two profiles.

The production-component bench recorded no established recommendations in these short held-out runs. Its observed incorrect strong count is therefore zero with an empty denominator. It recorded zero proposals outside accepted eligibility masks. The longer Stage 8F replay produces strong cases and its measured counts remain available as a distinct experiment.

### Stage 8F reproduction and held-out sensitivity

Replaying the original 24 seeds reproduced recognition of an improved unused profile in **2 of 24 Stage 8E runs and 24 of 24 adaptive runs**. Mean elapsed opportunity counts, with censoring, were 532.1 and 100.0. With 2,400 prior outcomes per arm, Stage 8E reached the adaptation criterion in 0 of 24 runs and adaptive memory did so in 24 of 24, averaging 64 windows. The stable 8F replay retained the same cost, from 799.45 to 784.04 utility and 2.63% to 8.76% switches. That replay uses the historical modeled 0.03 transition gate.

The production-controller sensitivity run used 12 separate seeds. Entries are median admitted utility / modeled regret / switch percentage.

| Rate | Recheck age | Same-context change | Near-equivalent profiles |
| ---: | ---: | ---: | ---: |
| 0.07 | 60 | 82.32 / 4.40 / 14.58% | 174.04 / 2.19 / 14.58% |
| 0.18 | 60 | 77.89 / 4.21 / 15.83% | 174.37 / 2.21 / 13.75% |
| 0.12 | 36 | 79.34 / 4.66 / 16.67% | 173.53 / 2.67 / 15.42% |
| 0.12 | 90 | 78.68 / 4.60 / 15.83% | 174.48 / 2.00 / 13.33% |
| 0.12 | 60 | 79.87 / 4.65 / 15.42% | 174.28 / 2.19 / 13.75% |

All tested settings in the same-context workload reached the censoring horizon. Rate changes and a 36- or 90-opportunity recheck did not resolve the missing admissible windows. Stable and near-equivalent trials favor limiting unnecessary transitions, and proposed alternatives should remain observable. The shipped 0.12 and 60 are retained. The held-out data do not establish a field-optimal trade-off.

### Long-duration replay

The integrated replay crossed a 32-bit timer rollover early and used replicated mixed workloads, 80-opportunity outings, programmed interruptions, and four snapshot restores. Runtime model and staging allocation stayed fixed.

| Simulated hours | Attempts | Accepted | Contexts / actions | Probes / transitions | Attributable / external | Checkpoints | Diagnostic bytes |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 60 | 58 | 1 / 3 | 21 / 18 | 0 / 0 | 10 | 107,875 |
| 10 | 600 | 479 | 2 / 6 | 108 / 121 | 0 / 0 | 109 | 1,071,952 |
| 100 | 6,000 | 4,153 | 3 / 9 | 991 / 993 | 3 / 9 | 1,070 | 10,925,558 |
| 1,000 | 60,000 | 40,997 | 3 / 9 | 9,359 / 9,117 | 41 / 133 | 10,663 | 110,549,727 |

At hour 1, all three trained actions were concentrated in one outing. At hour 1,000, four of nine trained pairs had aged evidence and none were dominated at the 75% historical concentration threshold. There were 17,902 context or evidence exclusions, 172 scripted manual interventions, 5,306 blocked decisions citing dwell and 87 proposal opportunities under cooldown. The outcome table validated at each checkpoint and remained active after all restores. Firmware unit tests separately exercise the 32-bit count limit, all age and sample limits, and generations at their boundary. The direct deep-history experiment shows the adaptive updater can still respond rapidly after extensive lifetime accumulation when comparable recent outcomes are observable.

The largest formatted decision/evaluation row observed was 597 bytes. CSV bytes include the emitted evaluation, learning and autonomous rows and exclude headers, telemetry, route and survey rows. At 1,000 hours the mock card wrote 166,811,972 bytes across checkpoint generations and read 834,247,588 bytes while validating slots. It retains a bounded number of model slots. Ordinary files on a real card grow with recording time. On the optimized Windows harness, the 1,000-hour run averaged 0.30 µs to propose, 0.18 µs to close and score a full evaluation, 21.8 µs to format an evaluation and its related rows, and 1.03 ms to save and verify in memory. These timings exclude RF, physical displays and real storage.

## Safety and permanent passive checks

The application still invokes passive Arduino Wi-Fi scanning and `BLE_SCAN_TYPE_PASSIVE`. The production PlatformIO configuration wraps `esp_wifi_scan_start`, `esp_ble_gap_set_scan_params` and `esp_wifi_connect`. The built ELF retained all three wrappers. Native tests pass only the passive parameter sets to the underlying stubs and reject active or absent parameters and association. The application paths contain no connection, packet injection, deauthentication or active probing workflow. No physical RF observation was collected.

The controller remains independent of calculated gain and uncertainty. The test suite covers queued transitions inside dwell, context invalidation, cooldown and expiration, repeated attributable deadlines, manual override, battery and GNSS context changes, delayed service, interrupted recording, ambiguous storage and independent removal. A deadline isolated to the profile can quarantine it for two minutes, extending to ten minutes after repeated failures. Loss of a compatible context can block training or a stale proposal without implying that the profile caused the loss. Startup and verified restore return to Manual. A loaded model does not re-enable autonomy.

## Resource audit

The Cardputer ADV `flash_images` build used **120,980 of 327,680 bytes of static RAM (36.9%)** and **1,658,949 of 3,342,336 bytes of flash (49.6%)**. The model holds 324 × 56 bytes, or 18,144 bytes per model or staging table. ELF symbols show 19,192 bytes for live learning, 18,296 for brain storage and 1,172 for the evaluator. WDBR remains 15,644 bytes. Checkpoints use the existing dirty interval of about five minutes and normal outing saves at safe scan boundaries.

The Xtensa compiler's `-fstack-usage` sidecars report 752 bytes for the main loop frame, 144 for learner selection, 464 for evaluator publication, 1,088 for the largest individual logging frame, 160 for the evaluation CSV formatter, 192 for storage commit and 288 for snapshot reads. An active evaluation logging chain accounts for about 2 KiB of known app frames before libc number formatting and SD/driver calls. The Arduino loop has an 8 KiB task-stack budget. The firmware test cannot measure stack high-water or driver call-chain overhead.

The intelligence model and its formatters allocate no variable-size learning state. For an estimate of broader peak occupancy, static RAM plus the Arduino loop reserve is 129,172 bytes. The existing 240 × 135 four-bit sprite adds about 16,200 bytes before palette and allocator metadata. A survey history table grows to at most 4,096 sixteen-byte slots. During resizing the old 2,048-entry array and the new array can coexist, totaling 98,304 bytes. Combined known reservations are approximately **244 kB (243,676 bytes)** at that growth point, excluding vendor tasks, Wi-Fi scan buffers, FATFS, allocator overhead and other dynamic subsystems. This planning estimate does not establish peak heap or guarantee largest-block headroom.

CSV formatters use bounded stack rows. Logs and survey data accumulate with elapsed recording time, and the device does not impose a global retention quota or erase recordings to keep learning active. Brain slot rotation stays bounded and preserves older formats separately. SD/card capacity, radio heap and fragmentation remain field measurements.

## Windows and release verification

All seven Intelligence Center pages were audited. Overview separates scopes and counts. Learning Analytics and Environmental Intelligence preserve history and show recent quantities and evidence categories. Profile Performance separates complete-score averages, reward contracts, acceptance, and canonical utility including attributable terminal zeroes. Decision History and Session Analysis identify proposals, safety exclusions, actual transitions and linked outcomes. Brain Management checks integrity, supports archive export and staging with backups, and keeps older formats and semantics distinct. Historical Reward V1 values stay in historical cohorts. The portable bundle includes a sample map recording and does not include the synthetic benchmark logs or user recordings.

The Windows suite passed **67 checks**, including old and current diagnostic formats, conflicting and repeated learning rows, weighted evidence, current standings, archive/restore preparation, persistence and all seven WPF layouts. The executable uses Windows' WPF/.NET Framework runtime, embeds the icons and graphics, and includes the flasher and both Cardputer images. The portable workflow verifies firmware hashes, checks the partition table at 0x8000, and matches the app-only image with the full USB image at app offset 0x10000.

The staged portable release passed checksum and metadata verification and launched from an unrelated working directory with the PlatformIO data path unavailable. Both firmware images were discovered and the bundled flasher ran without a device. The installer rejected use of the data directory as a program directory. A per-user install in a temporary custom location registered correctly, created both shortcuts, reused its location during upgrade from the generated legacy installation, and uninstalled cleanly. The fixture recordings, original brain, brain backup and settings retained their hashes. The test used isolated data and existing build tools. No software blocker remains for the controlled field-testing candidate.

Run `firmware/tests/Test-Stage8A.ps1` with a C++11 compiler, `windows/tests/Test-Intelligence.ps1`, and `windows/tests/Test-Release.ps1 -ReleaseDirectory dist/1.2.6` after packaging. The installer workflow also supports `-InstallerLifecycle -InnoCompiler <ISCC.exe>` on an isolated per-user installation. The release script is `windows/Release.ps1` with the staged firmware directory; `ReleaseVersion.xml` pins the verified image hashes.

### Modified files

- Firmware storage integrity in `BrainStorage.h/.cpp` and `BrainCodec.cpp`.
- Native-only model configuration in `LiveLearning.h`, shared card fixture and migration stress in `MemoryBrainFiles.h` and `BrainPersistenceTests.cpp`, and production-component benchmarks in `Stage8GIntegrationTests.cpp` and the native test runner.
- Windows learning row verification in `IntelligenceData.cs`, regression fixtures in `windows/tests/IntelligenceTests.cs`, and release metadata in `ReleaseVersion.xml`.
- Stage 8F methodology clarification, the README, this report, and the user and field guides.

The next stage is the separate [controlled field-validation plan](waddlebrain-v2-field-validation.md). Operational controls and data management are in the [WaddleBrain V2 user guide](waddlebrain-v2-user-guide.md).
