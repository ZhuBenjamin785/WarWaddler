using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Threading;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SignalRoute
{
    internal static class AtlasScanTests
    {
        private static readonly CancellationToken Token = CancellationToken.None;
        private const double Lat = 42.01, LonA = -71.02, LonB = -71.016, LonC = -71.014, LonZero = -71.011;
        private const int Width = 720, Height = 400;

        internal static void Run(string root, Action<bool, string> check)
        {
            string directory = Path.Combine(root, "scan-test");
            Directory.CreateDirectory(directory);
            var store = new AtlasStore(directory);
            string first = Path.Combine(directory, "first.csv");
            File.WriteAllText(first, Survey.QualityHeader +
                "\n1000,42.01,-71.02,0000000000000001,6,-71,wifi,verified" +
                "\n1000,42.01,-71.02,0000000000000002,,-36,ble,verified" +
                "\n# atlas_scan_v1=1000,42.01,-71.02,wifi,3" +
                "\n2000,42.01,-71.016,0000000000000001,6,-60,wifi,verified" +
                "\n3000,,,0000000000000003,6,-27,wifi,unlocated" +
                "\n4000,42.01,-71.014,0000000000000001,6,-91,wifi,estimated" +
                "\n# atlas_scan_v1=5000,42.01,-71.011,ble,0" +
                "\n6000,42.01,-71.013,,,,,verified\n");
            string second = Path.Combine(directory, "second.csv");
            File.WriteAllText(second, Survey.Header + "\n1000,42.01,-71.02,0000000000000004,6,-45,wifi\n");
            store.Import(first, Token);
            store.Import(second, Token);
            string duplicate = Path.Combine(directory, "copied.csv");
            File.Copy(first, duplicate);
            check(!store.Import(duplicate, Token), "an identical recording cannot inflate Atlas scan heat");
            var view = View(Lat, -71.016, 14500000);
            var all = store.ScanSpots("", view, Token);
            check(all.Count == 4 && all.Sum(spot => spot.Count(RadioType.All)) == 5 &&
                all.Sum(spot => spot.Count(RadioType.Wifi)) == 4 && all.Max(spot => spot.WifiRssi) == -45,
                "scan index includes repeated recorded signals at new positions and excludes unlocated rows and route-only points");
            var a = all.Single(spot => Matches(spot, Lat, LonA));
            var b = all.Single(spot => Matches(spot, Lat, LonB));
            var c = all.Single(spot => Matches(spot, Lat, LonC));
            var zero = all.Single(spot => Matches(spot, Lat, LonZero));
            check(a.Verified == 2 && a.Wifi == 2 && a.Ble == 1 && a.Strongest(RadioType.All) == -36 &&
                b.WifiRssi == -60 && c.Estimated == 1 && c.Verified == 0 &&
                zero.Count(RadioType.All) == 0 && zero.HasRadio(RadioType.Bluetooth) && !zero.HasRadio(RadioType.Wifi),
                "scan metadata merges with its recorded location; empty scans and estimated GPS keep distinct dots");

            var outing = store.Outings().Single(item => item.Name == "first.csv");
            var one = store.ScanSpots(outing.Id, view, Token);
            check(one.Sum(spot => spot.Count(RadioType.All)) == 4 && one.Max(spot => spot.WifiRssi) == -60 &&
                store.ScanSpots("", View(11, 10, 14500000), Token).Count == 0,
                "selected outings and viewport bounds restrict the observations shown");
            var world = store.ScanSpots("", View(0, 0, 500), Token);
            check(world.Count < all.Count && world.Sum(spot => spot.Count(RadioType.All)) == 5 &&
                world.Max(spot => spot.Strongest(RadioType.All)) == -36,
                "zoomed-out scan groups conserve counts and strongest RSSI");

            var originalStats = store.Summary("");
            var originalLifetime = store.Lifetime();
            using (var db = new AtlasSqlite(Path.Combine(directory, "Atlas.sqlite3")))
                db.Execute("DROP TABLE scan_bins; DROP TABLE scan_indexed;");
            store = new AtlasStore(directory);
            check(store.BackfillRoutes(Token) == 0 && store.ScanSpots("", view, Token).Sum(spot => spot.Count(RadioType.All)) == 5 &&
                store.Summary("").Equals(originalStats) && store.Lifetime().Equals(originalLifetime),
                "existing Atlas scan backfill preserves route-layer and lifetime statistics");
            TestRaster(all, view, check);
        }

        private static bool Matches(AtlasScanSpot spot, double lat, double lon)
        {
            return (spot.Position - SurveyMap.World(lat, lon)).LengthSquared < 1e-17;
        }

        private static AtlasViewport View(double lat, double lon, double scale)
        {
            var center = SurveyMap.World(lat, lon);
            return new AtlasViewport(center.X, center.Y, scale, Width, Height);
        }

        private static Point Project(AtlasViewport view, double lat, double lon)
        {
            var point = SurveyMap.World(lat, lon);
            return new Point(view.Width / 2 + (point.X - view.X) * view.Scale, view.Height / 2 + (point.Y - view.Y) * view.Scale);
        }

        private static void TestRaster(System.Collections.Generic.List<AtlasScanSpot> spots, AtlasViewport view,
            Action<bool, string> check)
        {
            var a = Project(view, Lat, LonA);
            var zero = Project(view, Lat, LonZero);
            var dots = new AtlasScanOverlay(spots, view, HeatmapMode.Off, RadioType.All, true, Token);
            check(Pixel(dots, view, a)[3] > 0 && Pixel(dots, view, zero)[3] > 0 &&
                Pixel(dots, view, a + new Vector(0, 10))[3] == 0, "scan dots render at sampled receiver coordinates");
            var strength = new AtlasScanOverlay(spots, view, HeatmapMode.Strength, RadioType.All, false, Token);
            var counts = new AtlasScanOverlay(spots, view, HeatmapMode.DetectionCount, RadioType.All, false, Token);
            var filtered = new AtlasScanOverlay(spots, view, HeatmapMode.Strength, RadioType.Wifi, false, Token);
            byte[] strongPixel = Pixel(strength, view, a), countPixel = Pixel(counts, view, a);
            check(strongPixel[3] > 0 && countPixel[3] > 0 && !strongPixel.SequenceEqual(countPixel) &&
                !Pixel(filtered, view, a).SequenceEqual(strongPixel) && Pixel(counts, view, zero)[3] == 0,
                "both heatmaps render distinctly, honor radio filtering and omit scans with no recorded readings");
        }

        private static byte[] Pixel(AtlasScanOverlay overlay, AtlasViewport view, Point hit)
        {
            var visual = new DrawingVisual();
            using (var drawing = visual.RenderOpen())
            {
                overlay.DrawHeat(drawing, view);
                overlay.DrawDots(drawing, view);
            }
            var bitmap = new RenderTargetBitmap(Width, Height, 96, 96, PixelFormats.Pbgra32);
            bitmap.Render(visual);
            var pixel = new byte[4];
            bitmap.CopyPixels(new Int32Rect((int)hit.X, (int)hit.Y, 1, 1), pixel, 4, 0);
            return pixel;
        }

        internal static void Benchmark(AtlasStore store, Action<bool, string> check)
        {
            var clock = Stopwatch.StartNew();
            int peak = 0;
            for (int i = 0; i < 30; ++i)
            {
                var view = View(11, 15.02 + i * .000005, Math.Pow(2, 9 + i % 16));
                var spots = store.ScanSpots("", view, Token);
                peak = Math.Max(peak, spots.Count);
                var raster = new AtlasScanOverlay(spots, view, i % 2 == 0 ? HeatmapMode.Strength : HeatmapMode.DetectionCount,
                    RadioType.All, true, Token);
            }
            check(peak > 0 && peak <= 6000 && clock.Elapsed.TotalSeconds < 10,
                String.Format(CultureInfo.InvariantCulture, "30 scan queries and heat renders in {0:F1} ms, peak {1:N0} visible groups",
                    clock.Elapsed.TotalMilliseconds, peak));
        }
    }
}

