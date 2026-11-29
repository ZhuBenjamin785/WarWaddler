# Stage 8E statistical confidence audit

## WarWaddler 1.2.3 audit

- LearningEngine stores 108 contexts by three profiles. Each eight-byte action stores an arithmetic running mean and accepted count. Stage 8D admits canonical complete Reward V2 outcomes and verified attributable terminal zeroes through LiveLearning, which binds the result to its session, window, active profile, and frozen context. The evaluator and telemetry still supply eligibility and safety diagnostics independently.
- The old confidence heuristic multiplies the least sampled profile's count relative to 20 by the two leading means' separation relative to 0.15. Shadow then scales that by aggregate coverage and applies additional thresholds. The heuristic treats consecutive windows in one outing as repeated evidence, cannot detect variable profiles, and uses all three profiles even when some are ineligible. Windows independently estimates a supported lead from counts and mean gaps.
- The learner selects randomly with 20% probability. That branch favors profiles under three samples and eventually samples any eligible action uniformly. The other branch picks the highest mean with at least three samples. Balanced is the default, with Autonomous allowed to explore valid cold contexts. Unknown contexts fall back conservatively. Shadow logs a suggestion, and Autonomous rechecks the action mask, restrictions, dwell, recording health and user overrides before applying it. The learned selection score does not drive safety.
- WDBR format 2 stores 324 mean/count pairs and history under CRC with explicit outcome and reward identities. No variability, outing, or concentration information can be recovered from those pairs. Stage 8D's ordinary and terminal utility definitions remain unchanged.

## Utility and outing evidence

The lifetime count and mean retain all compatible accepted canonical utility, including attributable terminal zeroes. The Stage 8D intake still excludes incomplete windows, uncertain and external failures, incompatible outcomes, and mismatched session, window, profile, or context. Shadow recommendations do not generate outcomes.

Each context-profile pair also tracks the measured count `n`, mean `μ`, and second central moment `M₂` starting from its first Stage 8E outcome. For each accepted value `x`, increment `n`, compute `δ = x − μ`, update `μ ← μ + δ/n`, then add `δ(x − μ)` to `M₂`. Sample variance is `M₂/(n−1)` and sample standard deviation is its square root. Both are unavailable until two measurements exist. This online update uses constant space and avoids subtracting two nearly equal sums. [Welford's corrected sums of squares](https://doi.org/10.1080/00401706.1962.10490022)

ESP32 stores IEEE-754 single-precision accumulators and unsigned 32-bit counters. Input outside `[0,1]`, including non-finite values, is rejected. Tiny negative roundoff in `M₂` is clamped to zero. Entries stop accepting updates at the lifetime count limit, and validation uses 64-bit products for concentration checks. Single precision can lose very small increments at large counts. No individual historical rewards are stored.

For each pair the learner counts an outing when its first accepted observation arrives, then tracks the number of windows in that outing and the largest outing it has observed for that pair. The largest outing's share is its count divided by measured windows. A new recording clears the transient counters once. The implementation does not equate matching session identifiers across independent recording starts, keep a list of session IDs, or replay pre-restart windows. A restart or restore starts with cleared transient counters. The last committed snapshot retains evidence it already saved from an interrupted outing. Unsaved windows remain subject to the existing checkpoint behavior.

Different outings can still share weather, routes, hardware and radio conditions. The proxy penalizes concentration but cannot recover all within-outing correlations or quantify the independence of different outings.

## Evidence categories and cold start

The operational uncertainty radius is `clamp((0.13 + 0.8s)/sqrt(e) + 0.28h, 0.025, 0.65)`, where `e = min(distinct outings, measured windows / largest outing)`, `s` is measured standard deviation or 0.5 for one sample, and `h` is the fraction of lifetime outcomes without Stage 8E measurements. With no measured evidence the policy uses a radius of 0.65 and the display shows historical variability as unavailable. These radii and labels are heuristics. They carry no nominal coverage probability.

| Action evidence | Requirement |
|---|---|
| Unknown | No accepted outcomes |
| Limited | Fewer than four measured windows, fewer than two outings, or over 75% of measured windows from one outing |
| Developing | Clears the limited-evidence criteria |
| Established | At least 12 measured windows and four outings, largest outing at most half of measured windows, at least 75% of lifetime outcomes measured and radius at most 0.18 |

A profile can have established utility evidence while its lead remains developing. An established lead requires at least two eligible profiles, established action evidence for every eligible option, and the selected mean minus its radius above each competitor's mean plus its radius. Exploration proposals receive a separate description and never assert an established lead. Numeric evidence indicators in compatibility views encode ordinal categories. The Windows snapshot view compares all three installed profiles. Individual decision logs use their actual eligibility masks.

- Unseen valid contexts start with Balanced if available. If Balanced is excluded, a valid context may hold its currently eligible profile. Invalid contexts disable probes and leave the controller's conservative fallback and safety rules in force.
- Partially sampled contexts probe coverage sooner. Exploitation requires three lifetime outcomes for an action. Unknown means display as unknown. When the available evidence is sparse or conflicting, the learner can report limited or developing evidence even while selecting a tentative action.
- A dense outing can raise the accepted count while leaving outing evidence limited and resisting early decay of probing. A profile can move above or below its previous strength category as evidence arrives.

## Exploration policy comparison

The deterministic comparison used four selectors with the same canonical-outcome intake.

- **Fixed epsilon-greedy** models Stage 8D autonomous selection. It probes at 20%, first sampling the least-tested profiles below three windows, then sampling uniformly. Exploitation chooses the highest mean among sampled eligible profiles.
- **UCB reference** initializes eligible arms then maximizes mean plus `sqrt(2 log(N+1)/n)`. This demonstrates index-driven exploration. Standard stationary bandit guarantees do not apply to the correlated survey simulations. [Auer, Cesa-Bianchi and Fischer's UCB1 paper](https://doi.org/10.1023/A%3A1013689704352)
- **Bounded optimistic reference** starts Balanced, gives priority to actions with fewer than three samples, then maximizes `min(1, mean + 0.40 × radius)` without a scheduled random floor. It supplies a simple conservative cap on optimistic scores and a reference for the cost of ongoing probes.
- **Selected hybrid** starts conservatively and uses an adaptive probe schedule. Its base rate is the greater of `0.20 × ε` and `ε / (1 + Σ min(measured, 6 × outings) / 30)` over eligible pairs. One quarter of that base rate is reserved for uniform eligible probes. While any eligible arm has fewer than three new measured outcomes, the total probe rate is at least `2.4 × ε`, capped at 1. Coverage probes target the least measured arms. Afterwards, targeted probes consider alternatives to the incumbent by mean plus `0.40 × radius`. A contender with at least four outings and whose score falls more than 0.04 below the incumbent mean drops out of targeted probing. With no targeted candidate, only the uniform component remains. Default `ε = 0.20` means a 48% coverage-period probe rate and a mature uniform floor of 1% in known contexts with multiple eligible profiles. This gives each eligible action a positive probability of being revisited. It does not bound the time until another visit.

The controller still owns restrictions, reservations, dwell, cooldowns, recording health and manual overrides. All probes use the provided mask. Decision logs keep the observed mean, sample counts, outing counts, sample standard deviation, radius, bonus, decision score, fallback text, and policy/actual controller outcomes distinct. Uniform and coverage draws have no numerical decision score. The firmware adds these fields to existing bounded Shadow and Autonomous rows.

### Reproducible benchmark

`firmware/tests/Test-Stage8A.ps1` runs the optimized `BanditStatisticsTests.cpp` harness. It evaluates 32 paired seeds for each workload and policy, with 900 proposal opportunities per seed. Outcomes and simulated interruptions are keyed to scenario, seed and window rather than dependent on the selector's random draws. Repeated blocks correlate windows within an outing. The sparse fixture has a second context every 37 windows with different optimal profiles and some late-available arms. The terminal fixture gives Performance a 32% attributable zero rate. The external fixture omits 40% of windows from both utility and intake.

Each cell below gives average realized cumulative utility / average model-based regret per run. Regret sums the expected utility gap to the best eligible profile for each scored window. In the correlated fixture the action can depend on outcomes earlier in the same block. Consequently, realized utility and regret against the fixed per-context expected means can rank policies differently.

| Synthetic workload | Fixed ε | UCB | Bounded optimistic | Selected hybrid |
|---|---:|---:|---:|---:|
| Clear lead | 741.24 / 41.81 | 739.27 / 44.09 | 781.36 / 1.74 | 777.01 / 6.08 |
| Near tie | 650.05 / 6.10 | 646.52 / 10.81 | 651.62 / 5.48 | 652.55 / 5.35 |
| Variable utility | 689.97 / 21.26 | 671.13 / 40.77 | 704.23 / 6.14 | 704.92 / 6.10 |
| Sparse contexts and late arms | 689.47 / 28.72 | 698.69 / 19.12 | 716.46 / 1.82 | 713.13 / 5.23 |
| Correlated outings | 670.70 / 25.38 | 712.79 / 44.29 | 672.77 / 26.13 | 689.49 / 6.39 |
| Attributable terminal failures | 615.57 / 14.40 | 589.65 / 40.30 | 627.83 / 2.19 | 625.91 / 3.98 |
| External interruptions | 436.46 / 25.83 | 427.82 / 34.54 | 460.92 / 1.56 | 458.07 / 4.39 |

Recognition means the first primary-context window with all three arms at three samples and the empirical leader equal to the synthetic optimum. Unrecognized runs are counted at the 900-window horizon and reported separately. In the order above, the baseline recognized useful profiles in 28.9, 94.7, 32.4, 32.9, 66.4, 35.1 and 52.2 windows on average. The hybrid took 14.4, 169.5, 38.3, 15.2, 25.4, 22.0 and 23.5. Fixed ε reached the criterion in all 32 runs per workload. Hybrid reached it in 27 of 32 near-tie runs and all other runs. The harness reports the per-workload counts for all four selectors.

The hybrid probed in 2.11%–4.98% of opportunities versus 20.13% under fixed ε. UCB chose a non-greedy or initially untrained action in 12.88%–61.45% of opportunities. The bounded optimistic reference did so in 0.89%–7.11%. There were zero masked proposals across these workloads. Separate native tests sent a high-bonus proposal through the independent controller to verify that restrictions and dwell still reject it.

The hybrid issued 8,995 established recommendations and none selected a suboptimal eligible action. The old raw confidence proxy at a 0.75 cutoff also recorded zero errors and labeled 65,474 recommendations high. This proxy omits Stage 8D's device-wide coverage adjustment. These workloads do not estimate a false-confidence rate. A separate test gives two learners identical utility and count, with one trained in a single outing and the other trained across eight. Only the latter establishes a lead. Neither reference index publishes a confidence category.

The hybrid gave lower modeled regret than fixed ε across all seven fixtures, and lowered regret under correlated outcomes compared with the bounded reference. That reference performed better on several clear-lead fixtures. Its deterministic choice can stop sampling a disadvantaged arm indefinitely. The hybrid keeps the small random channel to give eligible alternatives a route back into consideration. Near ties can take longer to resolve, and the learner may never obtain enough evidence from rare or heavily concentrated contexts to report an established lead. These synthetic findings do not establish field performance.

### Costs, persistence, and validation

- The learner uses 324 × 32 bytes, or 10,368 bytes, for its action table. The persistence staging table uses another 10,368 bytes. The increase is 7,776 bytes per table compared with Stage 8D. ELF symbols report 10,552 bytes for LiveLearning and 10,520 bytes for BrainStorage including their tables. CSV buffers are 1,024 bytes per call, 576 more than the previous 448-byte buffers. The decision uses small fixed-size action arrays with no per-reward heap allocation. Peak stack and battery draw were not measured.
- The final ESP32-S3 build used **104,396 / 327,680 bytes of static RAM (31.9%)** and **1,655,025 / 3,342,336 bytes of flash (49.5%)**. The Stage 8D baseline was 88,652 bytes of RAM and 1,650,877 bytes of flash. Optimized native Windows timing was roughly 0.11–0.12 µs per baseline selection and 0.13–0.18 µs per hybrid selection on the test host. Timer overhead and shared test code are included. These timings do not measure ESP32 execution.
- WDBR format 3 keeps the existing identifier, checksum, generation, semantic identity and historical counters. The action record increases from 8 to 28 bytes by adding the measured mean, `M₂`, measured count, outing count, and largest outing count. The full snapshot is 9,164 bytes including its 36-byte header. Both firmware and Windows validate CRC and statistical counter consistency. Compatible layouts 1 and 2 keep their accepted counts and means and start with zero new measured windows. Older incompatible reward or context contracts stay viewable in Windows for archival export. Firmware saves new snapshots using its existing atomic validation and rotation. Windows keeps archival bytes and restore backups. Format 3 cannot be loaded as an active brain by pre-8E firmware.
- Software validation covers native moment calculations, concentrated evidence, complete versus terminal intake, exclusions, limit counters, cold start, alternative eligibility, deterministic replay, migration, CRC, logging, dwell, cooldown, manual override and passive radio wrappers. The Windows suite passed 59 checks, including Stage 8D migration, matching evidence examples, malformed statistics, historical imports, backup/export and rendering all seven Intelligence Center sections. The linked ESP32-S3 image contains the passive Wi-Fi and BLE scan wrappers and the Wi-Fi association guard.

### Changed implementation

Firmware statistics and policy live in `BanditStatistics.cpp`, `LearningEngine.h/.cpp` and `LiveLearning.cpp`. The recorder and policy diagnostics use `main.cpp`, `ShadowAdvisor.h/.cpp`, `ShadowCsv.cpp`, `AutonomousCsv.cpp` and `DecisionEvidenceCsv.h`. The WDBR layout and validation are in `BrainStorage.h` and `BrainCodec.cpp`. Windows displays and loads the evidence through `IntelligenceBrain.cs`, `IntelligenceDashboard.cs`, `IntelligenceManagement.cs` and `IntelligenceSessions.cs`. Firmware and Windows test fixtures and `windows/ReleaseVersion.xml` accompany the update.

## Future field validation and Stage 8F

For a later controlled evaluation, compare profile behavior in randomized blocks over replicated outings with similar route and time conditions. Use the outing as an analysis unit and record eligible profiles, cooldown time, context drift, interrupted windows, resource proxies and comparable utility. Hold out entire outings for evaluation. Measure on-device timing and battery use independently before interpreting resource claims. No hardware was used for Stage 8E.

Stage 8F can keep the lifetime mean and count for reporting and version a separate recent-evidence estimate for action selection. If recent evidence drives selection, the probe rate and confidence category should reflect recent effective coverage and recent outings. Lifetime volume alone can mask changes in conditions.

