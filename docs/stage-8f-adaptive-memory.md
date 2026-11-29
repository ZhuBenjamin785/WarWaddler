# Stage 8F adaptive memory

## WarWaddler 1.2.4 audit

The firmware has 108 frozen environmental contexts from movement, normalized radio activity, battery and GNSS quality. Each has Economy, Balanced and Performance. `EnvironmentalTelemetry` and `PerformanceEvaluator` produce comparable windows under the Stage 8A–8D contracts. `LiveLearning` verifies session, window, active profile and frozen context before submitting a complete utility or verified attributable terminal zero. Shadow observes the selected profile and Autonomous uses a separate controller for recording health, cooldown, dwell and manual intervention.

Each of the 324 records stores a lifetime arithmetic mean and count plus a Welford accumulator for outcomes measured since Stage 8E. Distinct outings and the largest outing constrain evidence strength. The policy uses lifetime means for both exploitation and the `mean + 0.40 × radius` challenger score. The Stage 8E hybrid schedules coverage for actions below three measured outcomes, uncertainty-guided challenger probes, and a small uniform component. Probe rates decline with capped per-outing evidence. Cold contexts use Balanced if eligible. The autonomous controller also requires a minimum gain of 0.03 for exploitation transitions.

Lifetime means and counts are appropriate historical summaries. Their use for deciding what works now assumes old and recent reward distributions remain comparable. After 2,000 outcomes, a new outcome moves a lifetime mean by only about 0.05% of its residual. Outing diversity helps with concentration and still says little about recency. Once the hybrid dismisses a historically weak challenger, occasional uniform draws may be its only opportunity to show improvement. Stage 8E validated this policy in stationary workloads. The adaptive tests below exercise distribution changes and deliberately preserve the lifetime statistics.

WDBR format 3 stores lifetime means and counts, measured variance and outing evidence, and explicit reward, evaluator and outcome compatibility under CRC. Earlier compatible layouts retain the historical means and counts available to them. Windows interprets physical layout and semantic compatibility independently and can archive older data without assembling missing observations.

## Separate lifetime and recent evidence

Stage 8F leaves the lifetime mean, accepted count, measured variance and historical outing counters in place. It also maintains a current estimate for each context-profile pair. The same Stage 8D intake updates both sets of statistics when it accepts a comparable full evaluation or a confirmed attributable terminal zero. Incomplete, duplicate, external, uncertain, incompatible and context-mismatched outcomes leave the learned estimates intact. The safety controller can quarantine a profile immediately on attributable failure.

For the first newly accepted outcome, set `Q = x`, the weighted central moment `V = 0`, the sum of squared individual weights `S = 1`, and the sum of squared outing weights `G = 1`. Thereafter use `α = 0.12` and `β = 1 − α`:

- With `δ = x − Q`, update `Q ← Q + αδ` and `V ← β(V + αδ²)`.
- Update `S ← β²S + α²`. The original outcome's weight halves after about 5.4 subsequent accepted outcomes for that arm. The mature weight-only effective sample size is about 15.7.
- The current outing's decayed share is `p = β × outingWeight`, or zero for a new outing. Update `G ← β²G + 2pα + α²` and `outingWeight ← p + α`. Each outing's weights are grouped together before squaring. A long single outing therefore contributes at most roughly one effective outing.
- Display recent standard deviation as `sqrt(V/(1−S))` once two outcomes are available. This corrects the weighted second moment for uneven weights under independent sampling, an assumption that correlated windows or a changing distribution can violate.

This normalized recurrence combines exponentially weighted utility, discounting of old weights, and a stable central moment update. It uses constant memory and has no subtraction of raw squared sums. Discounted and sliding-window bandits motivate this comparison. Their published guarantees do not transfer to the WarWaddler policy or its survey data. [Garivier and Moulines on nonstationary bandits](https://doi.org/10.1007/978-3-642-24412-4_16)

An exact 16-outcome trailing mean has constant update time with a ring. Its reward floats alone would take 20,736 bytes across 324 pairs, before any clustering metadata. It also forgets samples abruptly at the window boundary. Stage 8F instead adds 24 bytes per in-memory entry for the mean, weighted variance, outing proxy, sample readiness and freshness. The firmware uses binary32 values, bounds valid moment and weight ranges, saturates the eight-bit sample counter and 16-bit freshness counter, and keeps the Stage 8D lifetime counter saturation rule.

In a separate paired scalar experiment, the trailing mean had lower stable mean squared error (0.000826 versus 0.000996 for the EWMA). After an abrupt decline, the EWMA had lower error (0.001719 versus 0.002109). They first came within 0.05 of the new truth after about 14.6 and 14.0 outcomes, respectively. The EWMA offers similar tracking speed with a smaller state and a direct weighted outing calculation.

### Freshness, uncertainty and evidence strength

A profile gains one age unit per eligible decision opportunity in its context until a valid outcome resets its age. During a boot, a gap in context activity adds one age unit for every complete 30 minutes. The code uses unsigned monotonic time differences, accepts rollover within half of the 32-bit timer range, and ignores ambiguous backward gaps. A restored measured estimate keeps its saved age or uses 16 if the saved age is lower. That floor represents unknown downtime conservatively. It does not estimate how long the device was off. Aging leaves utility and measured variance unchanged.

Current effective support is `min(recent samples, 1/S, 1/G) / (1 + age/24)`. The product of outing weights limits the influence of a dense outing. Separate outings may still be correlated through route, time, weather or repeated conditions. Neither the effective value nor the radius is a calibrated confidence interval.

The policy radius is `clamp((.13 + .80 × SD)/sqrt(max(.25, support)) + .10 × age/(24 + age), .025, .65)`. With one outcome it uses an SD allowance of 0.5 for decision uncertainty. With no recent outcomes it uses a radius of 0.65 and reports the measured SD as unavailable. A historical prior has limited evidence. Measured evidence is limited when it has fewer than four recent outcomes, effective support below 1.5 or age at least 36. It is established when it has at least 12 outcomes, at least four effective units, age below 24, and radius at most 0.18. Other measured evidence is developing. An established comparative lead additionally requires at least two eligible arms, established evidence for all eligible alternatives, and a leader's lower heuristic bound above each alternative's upper bound.

### Selection and safety

The Stage 8E coverage-first and uniform probe paths remain. A context with no eligible history uses Balanced if available. If Balanced is excluded, a valid context may hold its eligible active profile. Invalid contexts receive no exploratory proposal. Exploitation compares decision utilities for profiles with at least three accepted outcomes. The deployed independent controller requires a gain greater than 0.05 and a two-minute dwell before a normal exploitation transition. The Stage 8F simulation below used a simplified controller with a 0.03 gain threshold.

For ordinary probes the base rate is `max(.20 × ε, ε/(1 + summed effective support / 12))`, with a quarter reserved for uniform eligible draws. Coverage probes target the least measured arms when an eligible arm is below three newly measured outcomes, temporarily raising the probe rate to at least `2.4 × ε` with a cap of 1. Afterwards the uncertainty path ranks alternatives by decision utility plus `0.40 × radius`. An alternative with six recent outcomes that remains more than 0.04 below the incumbent even with that bonus leaves the targeted pool.

An eligible non-incumbent with evidence age at least 60 can be scheduled for re-exploration, even when the incumbent's observed utility stays unchanged. The oldest eligible alternative is considered first, with random tie-breaking. Each context allows a scheduled recheck at most once per eight proposal opportunities. A blocked proposal earns no reward. Eligibility, dwell, ongoing recording, cooldown, manual intervention and the requirement to observe the actual executed profile remain independent. Restrictions can legitimately prevent an arm from being tested. A small randomized path still provides opportunities between scheduled rechecks.

## Comparative simulation

`firmware/tests/AdaptiveMemoryTests.cpp` runs the frozen Stage 8E selector and the Stage 8F release selector under 24 paired seeds, 960 decision opportunities per workload and a simple execution model with two-window dwell, a 0.03 exploitation gain and an eligibility mask. The native controller tests exercise the actual transition and safety code separately. The simulation generates utility independently of each selector's random draws, applies matched exclusions for external interruptions, and uses context-specific dynamic optima. The deep-history workload preloads 2,400 outcomes per arm. The variable workload repeats a noise draw across each six-window outing.

Adaptation time starts at the regime change, or at the end of the gradual ramp, and ends at the first 12 scored primary-context windows with nine on the post-change optimal profile. Times count elapsed proposal opportunities. Incomplete runs are included at the remaining simulation horizon and the success counts are shown separately. Utility is the realized sum per run. Regret sums the current best eligible mean minus the executed profile's mean for scored windows. The reported benchmark is software-only.

| Workload | Stage 8E utility / regret | Stage 8F utility / regret | Adaptation windows, 8E → 8F | Adapted runs, 8E → 8F |
|---|---:|---:|---:|---:|
| Balanced stable optimum | 799.45 / 7.07 | 784.04 / 22.49 | — | — |
| Economy drops, Performance rises | 664.60 / 155.70 | 787.46 / 32.85 | 489.4 → 76.2 | 6 → 24 |
| Gradual deterioration | 707.84 / 77.77 | 765.46 / 20.15 | 167.5 → 12.3 | 24 → 24 |
| Five-window disturbance | 779.05 / 7.28 | 765.73 / 20.59 | — | — |
| 2,400 historical outcomes per arm | 585.78 / 231.54 | 788.97 / 28.35 | 540.0 → 64.0 | 0 → 24 |
| Unselected profile improves | 725.78 / 74.13 | 769.28 / 30.62 | 532.1 → 100.0 | 2 → 24 |
| Near-equivalent profiles | 701.28 / 9.29 | 704.11 / 6.46 | — | — |
| Variable, correlated outings | 706.48 / 5.44 | 691.81 / 20.11 | — | — |
| Sparse context and masked alternatives | 692.33 / 118.43 | 780.43 / 30.33 | 500.7 → 63.8 | 5 → 24 |
| External interruptions | 437.19 / 96.53 | 510.06 / 23.66 | 488.7 → 102.9 | 6 → 24 |

The stable fixture moved from 2.16% to 5.89% probe proposals and from 2.63% to 8.76% actual switches. In the near-equivalent fixture, proposals probed 11.70% of the time and actual switches rose from 2.73% to 12.29%. Both policies had zero established leads in that fixture. Across the ten workloads, the release made 2,938 established recommendations, six of which trailed the eligible synthetic optimum by more than 0.03. Stage 8E made 45,268 established recommendations with 16,422 such misses, concentrated in the changing and deep-history cases. Strong recommendations are less frequent under the adaptive evidence rules. These counts describe the specified workloads. There were no out-of-mask proposals and the same 8,121 external cases were excluded by each policy in the interruption workload.

### Parameter sensitivity and change detection

At an age threshold of 36, learning rates of 0.02 and 0.05 took about 463 and 216 opportunities to adapt to the hidden improvement. A rate of 0.10 needed 102 and 0.15 needed 64. At the 60-opportunity threshold, 0.10, 0.12 and 0.15 needed 128, 100 and 80 respectively. In the near-equivalent fixture their switch rates were 11.35%, 12.29% and 13.27%. The 0.15 candidate produced very few established recommendations in stable conditions. The release uses 0.12 to preserve more evidence and limit switching while improving response over 0.10.

At a rate of 0.10, rechecking at age 24 used 10.08% of stable opportunities for probes and incurred 43.13 regret. Thresholds 36, 48 and 60 incurred 31.58, 25.55 and 22.23. Removing scheduled rechecks lowered stable regret further to 13.01. It took about 184 windows to recognize a hidden improvement, with timing dependent on random and uncertainty draws. Stage 8F retains scheduled rechecks to uncover improvements in alternatives that seldom run. More aggressive scheduling can trade survey stability for faster discovery of hidden improvements.

The experimental deviation trigger doubled the 0.10 learning rate, capped at 0.25, when the measured recent and lifetime means differed by at least 0.14 after six observations. With age 36 it improved deep-history delay from 65.7 to 60.4 and left the hidden-improvement delay at 102.3. It slightly increased regret in the disturbance and variable workloads. The release uses a fixed learning rate. The displayed utility difference is a descriptive quantity and carries no change-point or cause claim.

## Persistence and Windows

The **15,644-byte WDBR format 4** extends each 28-byte historical action record to 48 bytes. Its additional fields are four binary32 values for `Q`, `V`, `S` and `G`, two bytes for age, a saturated recent sample byte, and a reserved zero byte. The container layout fixes the adaptive policy configuration for this release. The reward, composition, evaluator and outcome identities are unchanged. CRC covers the new fields and readers reject malformed moments, weights and counters. The current outing subtotal and context clocks are transient. The global outing concentration remains preserved through the stored squared outing weights. Save cadence, verification, atomic rotation, archive and on-device restore confirmation use the existing workflow.

Compatible format 3 brains preserve every available lifetime statistic. Compatible formats 1 and 2 also retain their lifetime means and counts. The policy initially uses a migrated lifetime mean as a limited-evidence prior. The first new outcome starts a real adaptive accumulator. For the first and second new observations, the decision utility blends one-third and two-thirds observed adaptive utility, respectively, with the current lifetime mean. After the third, the decision utility comes entirely from the adaptive estimate. Historical adaptive variance, age and outing weights stay unavailable until observations establish them. Pre-8F firmware does not understand format 4, so an older archive is needed for active restore after a downgrade.

Evidence version 2 adds lifetime and recent utility, the difference, decision utility, recent SD and effective support, age, radius, and origin to the existing bounded Shadow and Autonomous rows. Rechecks appear as `stale` probes alongside coverage, uncertainty and uniform probes. The Windows Intelligence Center displays the two memories, current preference, archived preference comparisons, migration status and diagnostic details. Its time chart uses the recorded per-context decision rows only. Older imports continue to display their actual recorded history.

## Verification and remaining limitations

Firmware policy changes are in `AdaptiveEvidence.cpp`, `LearningEngine.h/.cpp`, `BanditStatistics.cpp`, `LiveLearning.h/.cpp`, and `AutonomousController.cpp`. Snapshot and decision integration changes are in `BrainStorage.h`, `BrainCodec.cpp`, `DecisionEvidenceCsv.h`, `ShadowAdvisor.h/.cpp`, `ShadowCsv.cpp`, `AutonomousCsv.cpp`, and `DuckDashboard.cpp`. The Windows changes are in `IntelligenceBrain.cs`, `IntelligenceDashboard.cs`, `IntelligenceManagement.cs` and `IntelligenceSessions.cs`. Native and Windows tests cover weighted moments, rollover and saturation, attributable zeroes and rejected outcomes, old and new snapshots, eligibility and safety, and the display of adaptive evidence.

Each fixed model table uses 18,144 bytes, an increase of 7,776 bytes. Persistence uses one equally sized staging table. The learner also uses 864 bytes for context clocks. Decisions use fixed arrays of three actions and existing 1,024-byte row buffers. No reward history is allocated dynamically. A single comparison does constant work per eligible arm. The only whole-table operation added to the hot lifecycle is clearing the adaptive outing subtotal alongside the existing per-outing reset. Host timings include the timer call and do not measure ESP32 latency, power or peak stack.

- The Cardputer ADV `flash_images` build succeeded. Static RAM is **120,980 of 327,680 bytes (36.9%)** and flash is **1,658,949 of 3,342,336 bytes (49.6%)**. Relative to Stage 8E this adds 16,584 bytes of RAM and 3,924 bytes of flash. ELF symbols show 19,192 bytes for LiveLearning and 18,296 for BrainStorage. The linked image contains the passive Wi-Fi and BLE scan wrappers and the Wi-Fi association guard.
- The optimized native release selector averaged about 0.15–0.17 µs per proposal on the test host. The Stage 8E reference has additional native-only instrumentation for the shared benchmark. These measurements serve as host smoke checks of constant-time selection.
- The native firmware suite passed under software simulation, including independent dwell, profile cooldown and radio guard tests. The Windows suite passed 65 Intelligence Center checks including compatible format 3 restores, matching format 4 weighted examples, malformed adaptive records, historic analytics, export and seven WPF view layouts.

Later field validation can use repeated outings through the same routes in comparable conditions, with different routes held out. Log eligible opportunities, cooldowns, predicted utility, outcomes and transition frequency. Analyze full outings as blocks and record battery use independently of the resource proxy. The outstanding questions are how frequently real contexts revisit old profiles, how common purely temporary disturbances are, and whether field utility justifies the observed switching cost in stable conditions.
