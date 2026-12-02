using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Threading;
using System.Windows;

namespace SignalRoute
{
    internal static class AtlasRouteTests
    {
        private static readonly CancellationToken Token = CancellationToken.None;
        private const double Latitude = 42.001234567891;
        private const double Start = -71.010;
        private const double Step = .00017;
        private const int Count = 52;

        internal static void Run(string root, Action<bool, string> check)
        {
            string area = Path.Combine(root, "route-tests");
            Directory.CreateDirectory(area);
            string database = Path.Combine(area, "Atlas.sqlite3");
            var store = new AtlasStore(area);
            string baseRoute = Write(area, "first", Latitude, Start, Count);
            string repeated = Write(area, "minor-jitter", Latitude + .000008, Start, Count, true);
            string partial = Write(area, "partial", Latitude, Start + Step * 32, Count);
            string duplicate = Path.Combine(area, "renamed.CSV");
            File.Copy(baseRoute, duplicate);
            Point center = SurveyMap.World(Latitude, Start + Step * (Count / 2));
            var focus = new AtlasViewport(center.X, center.Y, 14700000, 850, 430);
            var close = new AtlasViewport(center.X, center.Y, 32000000, 850, 430);
            var world = new AtlasViewport(.5, .5, 500, 1000, 600);
            check(store.Import(baseRoute, Token) && !store.Import(duplicate, Token), "route import deduplicates identical CSV bytes");
            var first = store.Outings().Single();
            int firstVisible = Screen(store, "", focus).Lines.Count;
            check(firstVisible > 4 && Screen(store, "", world).Lines.Count < firstVisible &&
                store.Routes("", false, close, Token).Count < 300, "route retrieval selects and bounds zoom-specific simplification");
            check(store.Import(repeated, Token), "independent reverse outing retains its own original route");
            int repeatedVisible = Screen(store, "", focus).Lines.Count;
            check(repeatedVisible <= firstVisible * 1.18,
                "minor GPS variation and reverse travel retain one visible trace over the same route");
            check(store.Import(partial, Token), "partially overlapping outing imports");
            var latest = store.Outings()[0];
            var coverage = store.Routes("", false, focus, Token);
            double end = SurveyMap.World(Latitude, Start + Step * 78).X;
            check(coverage.Any(line => Math.Max(line.A.X, line.B.X) > end) && store.Summary("").Visits == 3,
                "partial overlaps preserve the unsurveyed tail while counting distinct outings");
            var newLines = store.Routes(latest.Id, true, focus, Token);
            var known = SurveyMap.World(Latitude, Start + Step * 35);
            check(newLines.Count > 0 && newLines.All(line => AtlasRoute.DistanceSquared(known, line.A, line.B) > 1e-13),
                "new territory indexes only the new geographic portions of partial overlaps");

            TestGaps(area, store, focus, check);
            TestMerge(check);
            TestMigration(database, area, store, first, focus, check);
        }

        private static AtlasLineDisplay Screen(AtlasStore store, string scope, AtlasViewport view)
        {
            return new AtlasLineDisplay(store.Routes(scope, false, view, Token), view);
        }

        private static string Write(string directory, string name, double lat, double start, int count, bool reverse = false)
        {
            string path = Path.Combine(directory, name + ".csv");
            using (var writer = File.CreateText(path))
            {
                writer.WriteLine(Survey.Header);
                writer.WriteLine("# route_track=1");
                for (int i = 0; i < count; ++i) WritePoint(writer, (uint)(1001 + 3000 * i), lat,
                    start + Step * (reverse ? count - 1 - i : i));
            }
            return path;
        }

        private static void WritePoint(TextWriter writer, uint elapsed, double lat, double lon)
        {
            writer.WriteLine(String.Format(CultureInfo.InvariantCulture, "{0},{1:R},{2:R},,,,", elapsed, lat, lon));
        }

        private static void TestGaps(string area, AtlasStore store, AtlasViewport focus, Action<bool, string> check)
        {
            string file = Path.Combine(area, "gps-gaps.csv");
            using (var writer = File.CreateText(file))
            {
                writer.WriteLine(Survey.Header);
                writer.WriteLine("# route_track=1");
                WritePoint(writer, 1001, Latitude + .0004, Start);
                WritePoint(writer, 10001, Latitude + .0004, Start + Step * 8);
                writer.WriteLine("# route_break_ms=21001");
                WritePoint(writer, 21001, Latitude + .0004, Start + Step * 18);
                WritePoint(writer, 30001, Latitude + .0004, Start + Step * 27);
                writer.WriteLine("32000,,,1000000000000001,6,-47,wifi");
                WritePoint(writer, 43001, Latitude + .0004, Start + Step * 40);
                WritePoint(writer, 49001, Latitude + .0004, Start + Step * 48);
            }
            store.Import(file, Token);
            var outing = store.Outings().First(item => item.Name == "gps-gaps.csv");
            var selected = store.Routes(outing.Id, false, focus, Token);
            double gap1 = SurveyMap.World(Latitude, Start + Step * 13).X;
            double gap2 = SurveyMap.World(Latitude, Start + Step * 33).X;
            check(selected.Count > 3 && selected.All(line => !Crosses(line, gap1) && !Crosses(line, gap2)),
                "explicit GPS breaks and unlocated observations never gain a connector");
            var shifted = new AtlasViewport(focus.X, focus.Y + 0.025, focus.Scale, focus.Width, focus.Height);
            check(store.Routes(outing.Id, false, shifted, Token).Count == 0,
                "a disjoint viewport reads no unrelated geometry");
        }

        private static bool Crosses(AtlasStroke line, double x)
        {
            return Math.Min(line.A.X, line.B.X) < x && Math.Max(line.A.X, line.B.X) > x;
        }

        private static void TestMerge(Action<bool, string> check)
        {
            var view = new AtlasViewport(.5, .5, 1000, 600, 500);
            var line = new AtlasStroke(new Point(.45, .5), new Point(.55, .5));
            var jitter = new AtlasStroke(new Point(.45, .5011), new Point(.55, .5011));
            var separate = new AtlasStroke(new Point(.45, .507), new Point(.55, .507));
            var crossing = new AtlasStroke(new Point(.50, .46), new Point(.50, .54));
            var scene = new AtlasLineDisplay(new[] { line, jitter, separate, crossing }, view);
            check(scene.Lines.Count == 3 && scene.Lines.Any(item => item.A.Y == 250 && item.B.Y == 250),
                "screen merging retains a recorded trace, a parallel separate route, and a crossing");
        }

        private static void TestMigration(string database, string area, AtlasStore store, AtlasOuting first,
            AtlasViewport focus, Action<bool, string> check)
        {
            var before = store.Summary("");
            var cellEvidence = store.Query("", focus, Token).Cells;
            byte[] archive = File.ReadAllBytes(store.Original(first));
            using (var db = new AtlasSqlite(database))
            {
                using (var original = db.Prepare("SELECT latitude,longitude,elapsed,break_before FROM route_points WHERE outing=? AND seq=0"))
                {
                    original.Set(1, first.Id);
                    check(original.Read() && original.Real(0) == Latitude && original.Real(1) == Start &&
                        original.Number(2) == 1001 && original.Number(3) == 1,
                        "database preserves original GPS precision, time and leg boundaries");
                }
                db.Execute("DROP TABLE route_points; DROP TABLE route_indexed; DROP TABLE route_strokes;");
            }
            var migrated = new AtlasStore(area);
            check(migrated.BackfillRoutes(Token) == 0 && migrated.Routes(first.Id, false, focus, Token).Count > 0 &&
                migrated.BackfillRoutes(Token) == 0, "existing 1.2.9 Atlas builds routes from originals and can reopen safely");
            check(before.Equals(migrated.Summary("")) && archive.SequenceEqual(File.ReadAllBytes(migrated.Original(first))) &&
                migrated.Query("", focus, Token).Cells.All(pair => cellEvidence[pair.Key].Equals(pair.Value)),
                "route migration preserves aggregate statistics and archived recordings byte for byte");
        }

        internal static void Benchmark(AtlasStore store, Action<bool, string> check)
        {
            var stopwatch = Stopwatch.StartNew();
            int peak = 0;
            for (int i = 0; i < 60; ++i)
            {
                double scale = Math.Pow(2, 9 + i % 15);
                var center = SurveyMap.World(11, 15.01 + .000025 * i);
                var view = new AtlasViewport(center.X, center.Y, scale, 1180, 630);
                peak = Math.Max(peak, Screen(store, "", view).Lines.Count);
            }
            check(peak > 0 && stopwatch.Elapsed.TotalSeconds < 8,
                String.Format("60 indexed route queries and screen merges in {0:F1} ms, peak {1:N0} strokes",
                    stopwatch.Elapsed.TotalMilliseconds, peak));
        }
    }
}

