# WaddleBrain V2 controlled field-validation plan

This protocol starts after the 1.2.6 software release. Use the verified portable bundle and record the application version, firmware image SHA-256, card and battery identifiers, receiver configuration, model snapshot and trial conditions. Keep each trial's original logs and brain export. Use lab beacons or an authorized controlled survey route, and use the passive firmware throughout.

## Hardware baseline

1. Run three cold starts in open sky, three brief obstructed passes, and three recovery passes with a co-located reference receiver. Record NMEA delivery, first eligible fix, dropouts, servicing gaps, route gaps and recovery. Compare route distance and receiver positions on mutually verified segments.
2. Run at least three 30-minute recordings per microSD model, with both dashboard and map in use. Check recorded row counts, SD errors, uniqueness, timestamps, scans, route totals and telemetry coverage. Reload the card and compare originals with imported results. Exercise normal stop and a supervised fault on a disposable card with backups.
3. Use known Wi-Fi beacon sources and BLE advertisers with logged announcement schedules. Record accepted results by radio, observable drops, scan durations, and matched opportunities. Independently capture RF behavior with suitable monitoring equipment if available. Verify the documented passive guard behavior during start, stop and profile changes.
4. Record power source, battery readings, display state and any reset. Use an external meter and identical power path, brightness and session schedule for electrical comparisons. Compare mWh per elapsed time and per verified coverage interval. Record the meter resolution, sampling frequency and uncertainty.

## Controlled profile comparison

Use three fixed stations with different signal densities and at least one fixed walking route. Hold carrying orientation, receiver location, hardware and time block constant. Rotate Economy, Balanced and Performance using all six profile orders across replicate blocks. Use at least six completed blocks per route or station before reviewing profile effects. Keep complete blocks together when estimating uncertainty.

Log each trial's confirmed rows, comparable windows, rejections, matched reference observations, foreground delay, verified receiver distance and externally measured energy when available. Compare both per-radio timing coverage and independent reference observations at matched places and periods. Include unavailable or unmatched segments in the denominator summary.

## Learning and adaptation

1. Capture fixed-profile controls in Manual, then repeat the schedule in Learning with a fresh backed-up test brain. Use matching conditions and verify that admitted counts match the evaluation identities in Windows.
2. Repeat in Shadow. Review several decisions at each evidence level, including a deliberate GPS gap and a sparse context. Confirm that the selected profile stays under user control and inspect the actual outcome associated with each suggestion.
3. Run short supervised Autonomous blocks with explicit operator opt-in. Exercise **P** and **L** while a transition is pending, and verify the displayed and recorded outcomes. Validate save/export, reboot to Manual, and restore between blocks.
4. Change one controlled factor within an otherwise matched context, such as announced traffic timing in the lab. Run the same transition from archived pre-change brains on repeated blocks. Measure the opportunities to a stable new preference, accepted utility, switch rate, blocked proposals and unsampled alternatives. Repeat on held-out conditions. Report trials where automation never adapted.

## Acceptance and stop conditions

| Gate | Required evidence before expansion |
| --- | --- |
| Safety and control | Zero automatic transitions in Manual or Shadow, zero applied quarantined profiles, zero prohibited radio operations observed, and zero normal automatic transitions inside the 120-second dwell. Verify at least three restarts/restores and both override actions. |
| Recording and integrity | Zero corrupt or mismatched analysis imports during normal baseline runs. One canonical accepted outcome at most per evaluation. Supervised fault cases preserve previous valid generations and return control as specified. Repeat each planned fault at least three times. |
| Positioning | For the open-sky baseline, target at least 90% reference-matched usable seconds and a median route distance difference at most 5% on the planned walking route. Report the equipment and conditions if a target is missed. Obstruction trials must show gaps and recovery without fabricating measured distance. |
| Responsiveness | Record watchdog resets, stalls and transition latency. Require zero watchdog resets and retain a trace for any foreground gap over two seconds. Use stack high-water and free-heap telemetry during the most demanding normal screen and storage activity. |
| Profile claims | Publish comparable coverage and energy only after reporting blocked/unmatched trials, paired outing-level uncertainty and instrument measurements. Evaluate autonomous utility and switching cost against fixed controls, including confidence intervals and held-out routes. |

Stop a block immediately on unexpected transmission behavior, uncontrolled profile changes, repeated write or power faults, overheating, data corruption, or loss of safe user control. Preserve the affected files, return to Manual, and investigate the recorded fault before resuming.

Timing horizons and evaluator weights are provisional survey proxies. Calibrate them using independent discovery observations, and measure electrical draw before claiming battery savings. A software benchmark supports choosing tests and policies for this protocol. Claims of field coverage, energy savings or autonomous superiority require this physical evidence.
