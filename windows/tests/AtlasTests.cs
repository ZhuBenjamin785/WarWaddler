using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Threading;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SignalRoute
{
    internal static class AtlasTests
    {
        private static int passed;
        private static readonly CancellationToken NoCancel = CancellationToken.None;
        private const string PointCsv = "42.002500,-71.003000";

        [STAThread]
        private static int Main(string[] args)
        {
            try
            {
                string root = args[0], database = Path.Combine(root, "Atlas");
                var store = new AtlasStore(database);
                string legacy = Write(root, "legacy", Survey.LegacyHeader + "\n1000," + PointCsv + ",aaaaaaaaaaaaaaaa,6,-55\n" +
                    "1000," + PointCsv + ",aaaaaaaaaaaaaaaa,6,-55\n2000,,,bbbbbbbbbbbbbbbb,6,-65\n");
                string first = Modern(root, "first", "2025-09-01", PointCsv, "1000000000000001");
                string second = Modern(root, "second", "2025-09-02", PointCsv, "2000000000000002");
                string duplicate = Path.Combine(root, "duplicate.CSV");
                File.Copy(first, duplicate);
                Check(store.Import(legacy, NoCancel), "legacy outing with no exposure still contributes coverage");
                Check(store.Summary("").WifiScans == 0, "historical raw observations never infer scan exposure");
                Check(store.Import(first, NoCancel) && !store.Import(duplicate, NoCancel) &&
                    !store.Import(first, NoCancel), "SHA-256 prevents duplicate import after rename");
                var one = store.Summary("");
                Check(one.WifiScans == 3 && one.Mean(true) == 4 && one.Mean(false) == 2 &&
                    one.WifiHits == 12 && one.Deviation(true) == 4, "per-radio exposure counts include zero scans, reject malformed data and keep variation");
                Check(store.Import(second, NoCancel), "second independent outing imports");
                var two = store.Summary("");
                Check(two.Covered == one.Covered && two.Visits == 3 && two.WifiScans == 6 &&
                    two.Mean(true) == one.Mean(true) && two.Observations > one.Observations,
                    "repeat visits increase frequency and raw volume without inflating area or detections per scan");
                Check(two.Recent > one.Recent && two.ExposureOutings == 2 && two.Verified == 13 &&
                    store.Outings()[0].Name == "second.csv" && store.Outings()[2].Recorded == 0,
                    "recency uses recorded time, counts verified points once and sorts unknown times last");
                Check(store.Summary(store.Outings()[0].Id).Visits == 1 &&
                    store.Summary(store.Outings()[0].Id).New == 0, "outings isolate evidence and exclude repeated territory");
                Check(File.ReadAllBytes(store.Original(store.Outings()[1])).SequenceEqual(File.ReadAllBytes(first)) &&
                    Survey.LoadFile(first).IgnoredRows == 0, "archive is byte-exact and scan comments leave individual parsing intact");

                TestView(root, store);
                TestDateLine(root, store);
                AtlasRouteTests.Run(root, Check);
                TestLifetime(root);
                TestRecordingScope();
                AtlasScanTests.Run(root, Check);
                TestLarge(root, store);
                AtlasRouteTests.Benchmark(store, Check);
                AtlasScanTests.Benchmark(store, Check);
                TestPreferences(root);
                var reopened = new AtlasStore(database);
                Check(reopened.Summary("").Visits == store.Summary("").Visits, "Atlas survives reopening independently of map caching");
                Console.WriteLine("Passed {0} Atlas checks.", passed);
                return 0;
            }
            catch (Exception error) { Console.Error.WriteLine(error); return 1; }
        }

        private static string Modern(string root, string name, string day, string coordinate, string id)
        {
            return Write(root, name, Survey.Header + "\n# route_track=1\n# session_start_utc=" + day + "T01:02:03Z\n" +
                "1000," + coordinate + "," + id + ",6,-46,wifi\n" +
                "# atlas_scan_v1=1000," + coordinate + ",wifi,4\n" +
                "# atlas_scan_v1=2000," + coordinate + ",wifi,8\n" +
                "# atlas_scan_v1=2000," + coordinate + ",wifi,8\n" +
                "# atlas_scan_v1=3000," + coordinate + ",wifi,0\n" +
                "# atlas_scan_v1=4000," + coordinate + ",ble,1\n" +
                "# atlas_scan_v1=5000," + coordinate + ",ble,2\n" +
                "# atlas_scan_v1=6000," + coordinate + ",ble,3\n" +
                "# atlas_scan_v1=7000,NaN,0,wifi,100\n" +
                "# atlas_scan_v1=8000," + coordinate + ",ble,129\n");
        }

        private static string Write(string root, string name, string data)
        {
            string path = Path.Combine(root, name + ".csv");
            File.WriteAllText(path, data);
            return path;
        }

        private static void Check(bool condition, string name)
        {
            if (!condition) throw new InvalidOperationException(name);
            Console.WriteLine("PASS " + name);
            ++passed;
        }

        private static void TestView(string root, AtlasStore store)
        {
            string cache = Path.Combine(root, "MapCache");
            Directory.CreateDirectory(cache);
            string path = Path.Combine(cache, "0-0-0.png");
            using (var output = File.Create(path))
            {
                var pixels = new byte[256 * 256 * 4];
                for (int i = 0; i < pixels.Length; i += 4)
                {
                    pixels[i] = 200; pixels[i + 1] = 178; pixels[i + 2] = 150; pixels[i + 3] = 255;
                }
                var bitmap = BitmapSource.Create(256, 256, 96, 96, PixelFormats.Bgra32, null, pixels, 1024);
                var png = new PngBitmapEncoder();
                png.Frames.Add(BitmapFrame.Create(bitmap));
                png.Save(output);
            }
            File.SetLastWriteTimeUtc(path, DateTime.UtcNow.AddDays(2));
            using (var http = new HttpClient(new NoNetwork()))
            {
                var tiles = new StreetTiles(http, cache);
                var map = new SurveyMap(tiles);
                var layer = new AtlasLayer(map);
                var grid = new Grid();
                grid.Children.Add(map); grid.Children.Add(layer);
                grid.Measure(new Size(420, 300));
                grid.Arrange(new Rect(0, 0, 420, 300));
                grid.UpdateLayout();
                map.ShowWorld();
                Check(StreetTiles.LoadCache(path, null) != null, "tile fixture has valid raster data and expiry");
                SynchronizationContext.SetSynchronizationContext(
                    new System.Windows.Threading.DispatcherSynchronizationContext());
                tiles.Get(0, 0, 0);
                var frame = new System.Windows.Threading.DispatcherFrame();
                System.Windows.Threading.Dispatcher.CurrentDispatcher.BeginInvoke(
                    System.Windows.Threading.DispatcherPriority.Background, new Action(() => frame.Continue = false));
                System.Windows.Threading.Dispatcher.PushFrame(frame);
                Check(tiles.Get(0, 0, 0) != null, "existing on-disk raster tile works with network disabled");
                var world = store.Query("", map.CaptureAtlasView(), NoCancel);
                var onlyCell = world.Cells.Single();
                layer.SetView(world, AtlasMode.Coverage, true, cells: true);
                map.SetStreets(true);
                AtlasViewport worldViewport = map.CaptureAtlasView();
                double lat = 42.0025 * Math.PI / 180, sin = Math.Sin(lat);
                double x = (180 - 71.003) / 360;
                double y = .5 - Math.Log((1 + sin) / (1 - sin)) / (4 * Math.PI);
                var at = new Point(210 + (x - .5) * worldViewport.Scale, 150 + (y - .5) * worldViewport.Scale);
                Check(map.AtlasRectangles(onlyCell.Key, world.Level).Any(rect => rect.Contains(at)),
                    "Atlas cell contains the same geographic position as the visible raster projection");
                byte[] withTiles = Pixel(map, layer, at);
                map.SetStreets(false);
                byte[] withoutTiles = Pixel(map, layer, at);
                AtlasEvidence evidence;
                Check(layer.TryAt(at, out evidence) && evidence.Visits == 3, "Atlas hit testing preserves evidence after basemap toggle");
                Check(!withTiles.SequenceEqual(withoutTiles),
                    "basemap can be toggled while preserving the same Atlas evidence");
                layer.SetView(null, AtlasMode.Coverage, true);
                byte[] plain = Pixel(map, layer, at);
                Check(!withoutTiles.SequenceEqual(plain), "advanced Atlas cells render over the offline grid");
                layer.SetView(world, AtlasMode.Coverage, true,
                    new[] { new AtlasStroke(new Point(x - .015, y), new Point(x + .015, y)) });
                var offLine = new Point(at.X, at.Y + 4);
                byte[] onRoute = Pixel(map, layer, at), offRoute = Pixel(map, layer, offLine);
                layer.SetView(null, AtlasMode.Coverage, true);
                Check(!plain.SequenceEqual(onRoute) && Pixel(map, layer, offLine).SequenceEqual(offRoute),
                    "default overlay renders a rounded route stroke without filling its cell");

                map.FitAtlas(store.Extent("").Value);
                var zoom = store.Query("", map.CaptureAtlasView(), NoCancel);
                var center = new Point(210, 150);
                Check(zoom.Level > world.Level && zoom.Cells.Count == 1 &&
                    map.AtlasCellAt(center, zoom.Level).Equals(zoom.Cells.Single().Key) &&
                    map.AtlasRectangles(zoom.Cells.Single().Key, zoom.Level).Any(rect => rect.Contains(center)),
                    "Fit uses the original projection and zoom selects a finer viewport aggregation");
            }
            File.Delete(path);
            Directory.Delete(cache);
            Check(store.Summary("").Visits == 3, "clearing the tile cache leaves the Atlas database intact");
        }

        private static byte[] Pixel(SurveyMap map, AtlasLayer layer, Point at)
        {
            var bitmap = new RenderTargetBitmap(420, 300, 96, 96, PixelFormats.Pbgra32);
            var visual = new DrawingVisual();
            var flags = System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.NonPublic;
            using (var drawing = visual.RenderOpen())
            {
                typeof(SurveyMap).GetMethod("OnRender", flags).Invoke(map, new object[] { drawing });
                typeof(AtlasLayer).GetMethod("OnRender", flags).Invoke(layer, new object[] { drawing });
            }
            bitmap.Render(visual);
            var result = new byte[4];
            bitmap.CopyPixels(new Int32Rect((int)at.X, (int)at.Y, 1, 1), result, 4, 0);
            return result;
        }

        private static void TestDateLine(string root, AtlasStore store)
        {
            string path = Write(root, "dateline", Survey.Header +
                "\n1000,0,179.999,3000000000000003,6,-70,wifi\n50000,0,-179.999,3000000000000004,6,-70,wifi\n");
            store.Import(path, NoCancel);
            var outing = store.Outings().Single(item => item.Name == "dateline.csv");
            var extent = store.Extent(outing.Id).Value;
            var view = store.Query(outing.Id, new AtlasViewport(0, .5, 20000000, 400, 300), NoCancel);
            Check(extent.SouthEast.Longitude - extent.NorthWest.Longitude < 0.01 && view.Cells.Count == 2,
                "antimeridian fits locally and the wrapped viewport sees both measured cells without bridging a gap");

            AtlasCell equator, high;
            AtlasGeography.TryCell(new Coordinates(0, 0), out equator);
            AtlasGeography.TryCell(new Coordinates(75, 0), out high);
            Func<AtlasCell, double> area = cell =>
            {
                var nw = AtlasGeography.Corner(cell.X, cell.Y, AtlasGeography.Finest);
                var se = AtlasGeography.Corner(cell.X + 1, cell.Y + 1, AtlasGeography.Finest);
                double rad = Math.PI / 180;
                return 6371.0088 * 6371.0088 * (se.Longitude - nw.Longitude) * rad *
                    (Math.Sin(nw.Latitude * rad) - Math.Sin(se.Latitude * rad));
            };
            Check(Math.Abs(area(equator) - area(high)) < 1e-9 &&
                Math.Abs(area(high) - AtlasGeography.SquareKm(AtlasGeography.Finest)) < 1e-9,
                "physical cell area is consistent at the equator and 75 degrees north");
        }

        private static void TestRecordingScope()
        {
            var a = Survey.Load(new StringReader(Survey.Header +
                "\n1000,4,5,0000000000000001,6,-45,wifi\n" +
                "# atlas_scan_v1=1000,4,5,wifi,1\n" +
                "# atlas_scan_v1=1100,4,5,ble,0\n" +
                "2000,,,0000000000000002,,-60,ble\n"));
            var b = Survey.Load(new StringReader(Survey.Header +
                "\n1000,4,5,0000000000000001,6,-48,wifi\n" +
                "3000,,,0000000000000003,6,-60,wifi\n"));
            var combined = Survey.LibrarySummary(new[] { a.WithGpsInterpolation(15000), b.WithGpsInterpolation(15000) });
            Check(a.SavedScans(RadioType.All) == 3 && a.SavedScans(RadioType.All, true) == 2 &&
                a.SavedScans(RadioType.Bluetooth) == 2 && a.Networks.Count == 2,
                "scan totals include unlocated and evidence-only scans without counting documented observations twice");
            Check(combined.SavedScans(RadioType.All) == 5 && combined.SavedScans(RadioType.All, true) == 3 &&
                combined.SavedScans(RadioType.Wifi) == 3 && combined.Networks.Count == 4 &&
                combined.Samples.Count == 0 && combined.UnlocatedObservations == 2,
                "the all-recordings view adds independent scan groups without merging identifiers or routes");
        }

        private static void TestLifetime(string root)
        {
            string directory = Path.Combine(root, "lifetime");
            var store = new AtlasStore(directory);
            string original = Write(root, "lifetime-first", Survey.Header +
                "\n1000,42,-71,1000000000000001,6,-55,wifi\n" +
                "2000,,,1000000000000001,6,-57,wifi\n" +
                "3000,,,1000000000000002,6,-55,wifi\n" +
                "4000,,,1000000000000001,,-63,ble\n" +
                "5000,42,-71,1000000000000003,,-70,cell\n");
            string next = Write(root, "lifetime-second", Survey.Header +
                "\n2000,,,1000000000000001,6,-60,wifi\n" +
                "3000,,,1000000000000001,,-63,ble\n");
            string copy = Path.Combine(root, "lifetime-duplicate.csv");
            File.Copy(original, copy);
            Check(store.Import(original, NoCancel) && !store.Import(copy, NoCancel), "lifetime totals skip a renamed duplicate recording");
            var added = store.Lifetime();
            Check(added.Total == 3 && added.Wifi == 2 && added.Bluetooth == 1 && added.WifiObservations == 3 &&
                added.BluetoothObservations == 1 && store.Summary("").Observations == 2,
                "lifetime includes unmapped discoveries, deduplicates within each radio and leaves map statistics intact");
            store.Import(next, NoCancel);
            var totals = store.Lifetime();
            Check(totals.Total == 5 && totals.Wifi == 3 && totals.Bluetooth == 2 && totals.MissingOutings == 0,
                "new outings update lifetime Wi-Fi and BLE totals without correlating IDs across outings");
            var before = store.Summary("");
            using (var db = new AtlasSqlite(Path.Combine(directory, "Atlas.sqlite3")))
                db.Execute("DROP TABLE outing_signal_totals;");
            var upgraded = new AtlasStore(directory);
            Check(upgraded.Lifetime().MissingOutings == 2 && upgraded.BackfillRoutes(NoCancel) == 0 &&
                upgraded.Lifetime().Equals(totals) && upgraded.Summary("").Equals(before),
                "existing Atlas archives backfill lifetime signals without altering geography");
        }

        private static void TestPreferences(string root)
        {
            string profile = Path.Combine(root, "preferences");
            Environment.SetEnvironmentVariable("WARWADDLER_DATA_DIR", profile);
            var settings = ViewerSettings.Load();
            Check(settings.StartInAtlas && !settings.AtlasCells, "new profiles launch in Atlas with routes");
            settings.StartInAtlas = false;
            settings.AtlasLayer = AtlasMode.Recency;
            settings.AtlasViewport = new AtlasPosition(.345345, .651234, 12.5);
            settings.AtlasBasemap = false;
            settings.AtlasHeatmap = HeatmapMode.DetectionCount;
            settings.AtlasDots = false;
            settings.Save();
            settings = ViewerSettings.Load();
            var restored = settings.AtlasViewport.Value;
            Check(!settings.StartInAtlas && settings.AtlasLayer == AtlasMode.Recency && !settings.AtlasBasemap &&
                restored.X == .345345 && restored.Y == .651234 && restored.Zoom == 12.5 &&
                settings.AtlasHeatmap == HeatmapMode.DetectionCount && !settings.AtlasDots,
                "default map, route layer, basemap, zoom and center persist in the existing settings");
            File.WriteAllText(Path.Combine(profile, "Settings.xml"), "<viewer basemap='false' />");
            Check(ViewerSettings.Load().StartInAtlas && !ViewerSettings.Load().AtlasViewport.HasValue,
                "older viewer settings migrate to Atlas without losing existing settings");
        }

        private static void TestLarge(string root, AtlasStore store)
        {
            var clock = Stopwatch.StartNew();
            for (int outing = 0; outing < 250; ++outing)
            {
                string path = Path.Combine(root, "large" + outing + ".csv");
                using (var csv = File.CreateText(path))
                {
                    csv.WriteLine(Survey.Header);
                    for (int row = 0; row < 400; ++row)
                        csv.WriteLine(String.Format(CultureInfo.InvariantCulture, "{0},{1:F6},{2:F6},{3},6,-50,wifi",
                            1000 + row * 1000, 11 + outing * .00001, 15 + row * .0001, row.ToString("x16")));
                }
                store.Import(path, NoCancel);
            }
            double importSeconds = clock.Elapsed.TotalSeconds;
            clock.Restart();
            for (int i = 0; i < 30; ++i)
            {
                var viewport = new AtlasViewport(.541667 + i * .00000015, .469255, 1100000, 1000, 700);
                var view = store.Query("", viewport, NoCancel);
                if (view.Cells.Count > 6000) throw new InvalidOperationException("Viewport read was not bounded.");
            }
            double queryMs = clock.Elapsed.TotalMilliseconds;
            Check(store.Outings().Count == 254 && store.Summary("").Observations >= 100000 &&
                queryMs < 5000, String.Format("250 outings and 100,000 observations indexed in {0:F2}s; 30 viewport reads in {1:F1}ms",
                    importSeconds, queryMs));
        }

        private sealed class NoNetwork : HttpMessageHandler
        {
            protected override System.Threading.Tasks.Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken token)
            {
                throw new HttpRequestException("network disabled for test");
            }
        }
    }
}

