# WarWaddler Atlas

Open **Atlas** beside **Fit route** in the Windows viewer. Atlas indexes saved recordings in the background. Use **Import CSVs** to add supported WarWaddler recordings from another folder and **Open outing** to inspect the original route in the individual viewer. **Fit Atlas** frames all sampled coverage. **World** returns to the existing global view. Turn off **Basemap** to use the grid offline. Cached OpenStreetMap tiles work through the same cache and expiry rules as the individual map.

| Layer | Meaning |
| --- | --- |
| Coverage | A ground cell contains a recorded GPS position, a labeled estimate, or a GPS-located scan. Repeated visits do not add area. |
| Normalized radio activity | Mean detections per complete comparable scan, displayed separately for Wi-Fi and BLE. Grey cells have fewer than three supported scans for that radio. Hover for the number of scans and sample standard deviation. |
| Survey frequency | Number of distinct outings that contributed evidence to a cell. Each outing counts once at every zoom level. |
| Recency | Time of the latest dated evidence in a cell. Undated recordings can contribute coverage and frequency but cannot set a recency date. |
| Evidence quality | Proportion of recorded positions backed by GPS versus marked as estimated. Unlocated observations stay in the original CSV. |
| Newly surveyed territory | Cells the selected outing first added to this Atlas in import order. In All outings, this layer highlights cells first added by the latest dated outing. The app falls back to most recently added when dates are unavailable for every outing. |

Atlas uses a hierarchical equal-area grid over the latitudes supported by Web Mercator. A finest-resolution cell covers approximately 0.0074 km² on the spherical model. Its ground width and height vary by latitude. Reported area is the union of sampled cells and describes the coverage of the receiver. Cell boundaries use the existing Web Mercator renderer. Atlas never joins route segments from different outings or draws lines through GPS outages. Original routes remain available in the individual viewer.

Historical recordings still contribute mapped CSV observation counts and all applicable GPS layers. The separate normalized layer uses only verified, complete scan counts on a fixed passive scan procedure. WarWaddler 1.2.9 firmware adds a comment in the main recording for each qualifying scan, including scans with no detections. Saturated or incomplete radio batches and scans without reliable GPS at both ends are excluded. The per-scan numerator is measured before session deduplication and counts detections, so it does not imply a count of unique devices across outings. Scan counts indicate sampling effort and standard deviation indicates variation. The viewer does not impute exposure from historical discovery rows or WaddleBrain diagnostic summaries.

Original CSVs imported into Atlas are archived byte for byte under %LOCALAPPDATA%\WarWaddler\Atlas\Originals. SHA-256 identifies identical recordings, even under different filenames. Atlas.sqlite3 stores outing metadata and preaggregated cells at multiple resolutions. Viewport reads return only indexed cells in view and coarsen when zooming out. The existing Recordings folder, brain library, and MapCache remain separate. Clearing MapCache has no effect on Atlas. Atlas does not cross-reference device identifiers among outings. It makes no tile requests beyond the existing visible OpenStreetMap viewport.

Run windows\tests\Test-Atlas.ps1 to exercise deduplication, exposure, GPS evidence, projection, viewport aggregation, offline raster rendering, and persistence with synthetic recordings. Run windows\tests\Test-Intelligence.ps1 for the existing Windows regression suite.

