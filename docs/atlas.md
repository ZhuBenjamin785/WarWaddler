# WarWaddler Atlas

Atlas opens in the original map panel and adds outings imported through USB or CSV. Choose **Outing map** to see the current outing, or select **Inspect outing** to load a recording from the Atlas library. **Fit Atlas** frames accumulated coverage and **World** shows the global map. Under **Options**, **Open Atlas at launch** selects the starting map and **Show cells** displays the aggregation grid. Atlas remembers your layer, zoom and center. Turn off **Basemap** for the offline grid, or pan through previously cached OpenStreetMap tiles.

The **Waddle summary** keeps the current outing’s discovery, observation and GPS breakdown. **Lifetime signals** sums the distinct Wi-Fi and BLE discoveries in the imported library, including recordings without GPS. A signal counts once within an outing and can count again in another. The app does not correlate private identifiers across outings. Hover over the lifetime totals for the observation counts. Older archives are counted in the background. If an archive is unavailable, the summary marks the totals as partial.

| Layer | Meaning |
| --- | --- |
| Coverage | A ground cell contains a recorded GPS position, a labeled estimate, or a GPS-located scan. Repeated visits do not add area. |
| Normalized radio activity | Mean detections per complete comparable scan, displayed separately for Wi-Fi and BLE. Grey cells have fewer than three supported scans for that radio. Hover for the number of scans and sample standard deviation. |
| Survey frequency | Number of distinct outings that contributed evidence to a cell. Each outing counts once at every zoom level. |
| Recency | Time of the latest dated evidence in a cell. Undated recordings can contribute coverage and frequency but cannot set a recency date. |
| Evidence quality | Proportion of recorded positions backed by GPS versus marked as estimated. Unlocated observations stay in the original CSV. |
| Newly surveyed territory | Cells the selected outing first added to this Atlas in import order. In All outings, this layer highlights cells first added by the latest dated outing. The app falls back to most recently added when dates are unavailable for every outing. |

Atlas uses a hierarchical equal-area grid over the latitudes supported by Web Mercator. A finest-resolution cell covers approximately 0.0074 km² on the spherical model. Its ground width and height vary by latitude. Reported area is the union of sampled cells and describes the coverage of the receiver. Atlas keeps this grid for statistics, colors, and advanced inspection. The default map draws rounded routes over the same Web Mercator basemap. Original route geometry remains available in the individual viewer and in the Atlas database with its original time, GPS quality, and coordinates.

Historical recordings still contribute mapped CSV observation counts and all applicable GPS layers. The separate normalized layer uses only verified, complete scan counts on a fixed passive scan procedure. WarWaddler 1.2.9 firmware adds a comment in the main recording for each qualifying scan, including scans with no detections. Saturated or incomplete radio batches and scans without reliable GPS at both ends are excluded. The per-scan numerator is measured before session deduplication and counts detections, so it does not imply a count of unique devices across outings. Scan counts indicate sampling effort and standard deviation indicates variation. The viewer does not impute exposure from historical discovery rows or WaddleBrain diagnostic summaries.

Original CSVs imported into Atlas are archived byte for byte under %LOCALAPPDATA%\WarWaddler\Atlas\Originals. SHA-256 identifies identical recordings, even under different filenames. Atlas.sqlite3 stores outing metadata and preaggregated cells at multiple resolutions. Viewport reads return only indexed cells and simplified route pieces in view, using coarser detail when zooming out. The existing Recordings folder, brain library, and MapCache remain separate. Clearing MapCache has no effect on Atlas. Atlas does not cross-reference device identifiers among outings. It makes no tile requests beyond the existing visible OpenStreetMap viewport.

## How overlapping tracks are drawn

Atlas splits each recording at GPS breaks, unlocated intervals and implausible jumps. It simplifies each remaining leg at several zoom levels, then retains representative observed pieces within small map regions based on direction, lateral position, and entry or exit edges. The display suppresses similarly oriented strokes already covered within about two screen pixels. Crossings and unshared tails remain visible. Route colors use the cell evidence behind each piece. The new-territory layer clips its highlights to the finest cells the selected outing first added.

Nearby parallel tracks can merge at lower zoom levels and short loops may appear as a point. Older CSVs without a dedicated route use their recorded survey positions and preserve any available gap evidence. A long leg with sparse fixes can have gaps even when the device kept recording. An isolated known position is drawn as a dot. Atlas can backfill older route geometry when the original CSV is still available. The statistics remain available in **Show cells** when the original is unavailable.

Run windows\tests\Test-Atlas.ps1 to exercise overlapping tracks, GPS gaps, viewport aggregation, database migration, and offline rendering with synthetic recordings. Run windows\tests\Test-Intelligence.ps1 for the existing Windows regression suite.

