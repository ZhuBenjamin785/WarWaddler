# Signal index investigation

The previous index allocated 128, 256, 512, 1,024, 2,048 and up to 4,096 slots. Each slot used 16 bytes for a 64-bit session identifier and two 32-bit coordinates. One slot had to remain empty to terminate linear probing. The configured maximum was 4,095 entries, but a 1,024-slot allocation could hold only 1,023. The next growth tried to allocate a contiguous 32 KiB while retaining the existing 16 KiB table. Failure was not surfaced until the old table ran out of space. The reported ceiling matches this code path. The field sessions did not capture heap telemetry that identifies insufficient free memory versus fragmentation.

Wi-Fi and BLE shared the same table. The radio type was included in the input to the per-outing keyed digest. Known signals could still add a row when a first GPS fix became available or after approximately 30 metres of movement. Unseen identifiers were skipped before the CSV write after saturation. CSV and GPS route writes remained operational, but the radio data was incomplete. The table was cleared on the session finish path.

Environmental perception used valid raw per-radio observations before index deduplication. It did not treat index capacity as radio truncation. Discovery totals, food progress and recent unique telemetry undercounted. Evaluation recorded an index-capacity incident and counted dropped rows. Sufficiently small losses could still pass the 98% recording-reliability threshold and produce an accepted reward. The learner did not independently reject the incident.

## WarWaddler 1.2.8 behavior

The firmware reserves 1,024 exact entries for the first distinct identifiers. A 2,048-slot array of 16-bit entry indexes keeps the lookup at or below 50% occupancy. IDs use all 64 bits, including zero. Each exact entry retains the last logged GPS place. The first repeat with a valid location and repeats after approximately 30 metres still produce a row. Shorter repeats are suppressed.

The 1,025th distinct identifier switches the dashboard to lower-bound counts, shown with `>=`. The exact entries remain pinned for the outing, and late discoveries continue to the CSV. A 128-entry recent cache suppresses repeats it still recognizes and applies the same GPS rules within that cache. An evicted identifier can produce extra rows on a later detection. Cache equality checks the full identifier, so a cache collision cannot suppress a different identifier. The firmware makes no estimate of total unique identifiers and awards no food for uncertain novelty. Recent unique telemetry is marked unavailable, while raw radio measurements and GPS route recording continue. Windows counts distinct radio and identifier pairs in the complete recording. Existing radio scan limits and SD write errors remain separate from the index limit.

A `# signal_index=limited` comment identifies the transition without changing the observation columns. The affected evaluation and every remaining window of that outing carry the index-capacity incident. The evaluator issues no eligible reward and the learning engine rejects the incident independently of reliability, competing incidents or a caller's eligibility flags. Existing brain and pet files keep their formats. A new outing clears both index tiers and the evaluation latch. Existing recordings remain readable. Previously omitted observations cannot be reconstructed.

## Strategies considered

| Strategy | Tradeoff |
| --- | --- |
| Increase the old table | A 4,096-slot table uses 64 KiB, and resizing from 2,048 needs 96 KiB across both tables. It moves the ceiling and still depends on a large contiguous allocation. |
| Time-aware eviction across the whole table | It retains recent deduplication in bounded space. A returning identifier after eviction looks new, so counting it as a discovery or awarding food would overstate the outing total. |
| Probabilistic membership or cardinality | Bloom filter matches can suppress an unseen signal. A cardinality sketch can supply an estimate, but it cannot locate a prior observation for the GPS repeat rules. |
| SD-backed exact history | It could extend exact membership, with more I/O and complexity in the scan path. Windows already has the complete recording and can compute unique identifiers there. |
| Fixed exact tier plus recent cache | It preserves verified counts and GPS deduplication for the first 1,024 identifiers. It keeps late discoveries and bounds device memory. The CSV can contain additional repeat rows after eviction. |

## Software validation

- The original source reproduced the reported ceiling when a 32,768-byte contiguous allocation was denied. Its learning engine accepted a qualifying window with 100 recorded rows and one index-capacity drop.
- The new index passed deterministic sessions at 1,023, 1,024, 1,025, 10,000 and 100,000 distinct identifiers. Tests verified overflow rows, repeated detections, GPS movement and first fixes, cache eviction, usable counts after reset, timer rollover and the learning guard across several windows.
- The Windows suite passed 79 checks, including an imported 10,000-identifier recording with the limit annotation, a repeated identifier, and a matching identifier from the other radio.
- The fixed index occupies 22,552 bytes, including metadata and padding. It makes zero per-observation heap allocations. PlatformIO reported 143,828 bytes of static RAM (43.9%) and 1,696,281 bytes of flash (50.8%) for the new build.
- The firmware images compiled, and the original sprite check passed across all 11 poses, five food faces and five eye layers. The existing passive-only radio sources and decision-policy parameters matched their prior versions. The validation was software-only.

The previous 1.2.7 firmware used 121,284 bytes of static RAM and 1,673,577 bytes of flash. The new build reserves its index at boot even while idle. The linker confirmed a 22,552-byte index and the three existing Wi-Fi and BLE policy wrappers.
