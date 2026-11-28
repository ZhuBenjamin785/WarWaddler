using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.RegularExpressions;
using System.Threading;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SignalRoute
{
    internal static class IntelligenceTests
    {
        private static readonly CultureInfo Invariant = CultureInfo.InvariantCulture;
        private static readonly CancellationToken Token = CancellationToken.None;
        private static string repo, sandbox;
        private static int passed;

        [STAThread]
        public static void Main(string[] args)
        {
            repo = args[0]; sandbox = args[1];
            string card = Folder("card");
            var library = new IntelligenceLibrary(Path.Combine(sandbox, "archive"));
            BuildSession(card);
            var work = Path.Combine(card, "WaddleBrain");
            Directory.CreateDirectory(work);
            Directory.CreateDirectory(Path.Combine(work, "Exports"));
            string one = Path.Combine(work, "brain.bin");
            string two = Path.Combine(work, "Exports", "Brain001.bin");
            string wrong = Path.Combine(work, "brain.bak");
            MakeSnapshot(one, 1, 1, 6);
            MakeSnapshot(two, 2, 1, 7);
            MakeSnapshot(wrong, 1, 2, 6);
            Write(Path.Combine(card, "R0000002.CSV"), Survey.LegacyHeader, "500,40,-74,1111111111111111,2,-42");
            Write(Path.Combine(card, "legacy.csv"), Survey.LegacyHeader, "100,40,-74,2222222222222222,2,-48");
            File.WriteAllText(Path.Combine(card, "unknown.csv"), "unsupported,header\n123,456\n");
            string corrupt = Path.Combine(card, "WaddleBrain", "broken.bin");
            var bytes = File.ReadAllBytes(two);
            bytes[40] ^= 128;
            File.WriteAllBytes(corrupt, bytes);

            var imported = library.Import(new[] { Path.Combine(card, "L0000001.CSV") }, Token, Ignore);
            Check(imported.Added == 6 && imported.Sessions.Count == 1, "select one diagnostic, import all six siblings");
            imported = library.Import(new[] { card }, Token, Ignore);
            Check(imported.Brains.Count == 4 && imported.Sessions.Count == 3 && imported.Duplicates == 6 &&
                imported.ImportWarnings.Count == 1, "microSD, historical, partial, duplicate, unsupported");
            var unchanged = library.Import(new[] { corrupt, one, two }, Token, Ignore);
            Check(unchanged.Added == 0 && unchanged.Duplicates == 3, "snapshot dedup and persistent reload");
            var session = imported.Sessions.Single(model => model.Id == "R0000001");
            var correct = imported.Brains.Single(item => item.OriginalPath == one);
            var advanced = imported.Brains.Single(item => item.OriginalPath == two);
            var unsupported = imported.Brains.Single(item => item.OriginalPath == wrong);
            Check(session.Present.Count == 6 && session.Survey.Networks.Count == 1 && session.Observations == 2 &&
                session.Duration == 240000 && session.Survey.HasRecordedDistance, "complete session, unique count, exact duration and measured distance");
            Check(imported.Sessions.Single(s => s.Id == "R0000002").Rows(IntelligenceKind.E).Count() == 0 &&
                imported.Sessions.Single(s => s.Id == "R0000002").Survey.Networks.Count == 1, "legacy radio imports without sidecars");

            var evals = session.Rows(IntelligenceKind.E).ToArray();
            var learn = session.Rows(IntelligenceKind.L).ToArray();
            var shadow = session.Rows(IntelligenceKind.S).ToArray();
            var auto = session.Rows(IntelligenceKind.A).ToArray();
            Check(evals.Length == 4 && learn.Length == 2 && session.Warnings.Any(w => w.Contains("malformed")),
                "malformed evaluation and duplicate learning row handled");
            Check(session.EvaluationLink(learn[0]) == evals[0] && session.EvaluationLink(learn[1]) == evals[1] &&
                session.EvaluationLink(shadow[1]) == evals[0] && session.EvaluationLink(shadow[0]) == null &&
                session.EvaluationLink(auto[2]) == evals[1], "validated ID and elapsed links across logs");
            Check(evals[0].OwnContext.Index == 35 && evals[2].RewardGroup != evals[1].RewardGroup &&
                !evals[3].Eligible, "firmware context ordering and version/composition checks");

            var view = new IntelligenceView(new[] { session }, new IntelligenceFilter());
            var perf = view.ProfileResults("All").ToArray();
            Check(perf.Length == 3 && perf.Single(row => row.Profile == "Economy").Median == 0.75 &&
                perf.Count(row => row.Profile == "Balanced") == 2 &&
                perf.Any(row => row.Failures == 1) && perf.All(row => row.Score("energy") == "Unavailable"),
                "eligible statistics, confidence and energy availability");
            var values = new[] { evals[0], evals[0], evals[0] };
            var grouping = new ProfileResult(evals[0].RewardGroup, "Test", "Economy", values);
            Check(grouping.Mean == 0.75 && grouping.Samples.Length == 3, "means preserve sample counts");
            var decision = view.DecisionRecords().ToArray();
            Check(decision.Length == 3 && decision.Count(item => item.Recommendation != null) == 2 &&
                decision.Count(item => item.Followed) == 1 && decision.Count(item => item.Applied) == 1 &&
                decision.Count(item => item.ManualOverride) == 1 &&
                decision.Single(item => item.Applied).ReliabilityFailure, "recommendation, execution, override and observed failure separated");
            Check(view.ProfileTimes().Count() == 3 && view.ProfileTimes().Any(row => Math.Abs(row.Value - 1) < 0.001),
                "profile totals from end telemetry");

            var walking = new IntelligenceView(new[] { session }, new IntelligenceFilter { Movement = "Warwalking", Profile = "Balanced" });
            Check(walking.Evaluations.Length == 3 && walking.Learning.Length == 1 && !walking.ProfileTimes().Any(),
                "combined filters and no partial duration fabrication");
            var dated = new IntelligenceView(imported.Sessions.ToArray(), new IntelligenceFilter {
                From = new DateTime(2026, 11, 28), Through = new DateTime(2026, 11, 28) });
            Check(dated.Evaluations.Length == 4 && !dated.Filter.Matches(session, 0) &&
                !dated.Filter.Matches(imported.Sessions.Single(s => s.Id == "R0000002"), 500),
                "UTC date rolls over with elapsed time; legacy dates remain unknown");
            var filtered = new IntelligenceView(new[] { session }, new IntelligenceFilter { RewardVersion = 2 });
            Check(filtered.Evaluations.Length == 1 && !filtered.ProfileResults("All").Any(), "unknown reward version visible but not comparable");

            var position = session.Locate(60000);
            Check(position.HasValue && Math.Abs(position.Value.Latitude - 40.006) < 0.0006 &&
                !session.Locate(119999).HasValue && !session.Locate(240000).HasValue,
                "bounded route interpolation, gap rejection and no extrapolation");
            var route = IntelligenceRoute.Build(session, view, IntelligenceRoute.Modes[1]);
            Check(route.Pins.Any(pin => pin.Row.Elapsed == 60000) && route.Colors.Count > 0 &&
                route.Pins.All(pin => session.Locate(pin.Row.Elapsed).HasValue), "map events and profile overlays share actual session clocks");

            Check(correct.Snapshot.Valid && correct.Snapshot.Actions[0].Count == 3 && correct.Snapshot.Actions[0].Estimate == 0 &&
                correct.Snapshot.Actions[3].Reward == "UNTRAINED" && correct.Snapshot.Counters[0] == 9 &&
                Math.Abs(correct.Snapshot.Coverage - 3 / 324.0) < 0.000001, "brain codec trained zero, version, counters, coverage");
            Check(BrainContext.Preference(correct.Snapshot, 0).Profile == 1 &&
                BrainContext.Preference(correct.Snapshot, 1).Label == "UNTRAINED", "supported preference and cold start");
            Check(unsupported.Snapshot.Integrity == BrainIntegrity.Incompatible &&
                BrainSnapshot.Read(corrupt).Integrity == BrainIntegrity.Corrupt &&
                !BrainSnapshot.Comparable(correct.Snapshot, unsupported.Snapshot), "invalid checksum and incompatible versions");
            Check(IntelligenceWindow.ComparisonRows(correct.Snapshot, advanced.Snapshot).Count() == 324 &&
                IntelligenceWindow.ComparisonRows(correct.Snapshot, advanced.Snapshot).First().Cells[7] == "More experience" &&
                !IntelligenceWindow.ComparisonRows(correct.Snapshot, unsupported.Snapshot).Any(),
                "comparison delta and compatibility gate");

            string shortPath = Path.Combine(sandbox, "short.bin");
            File.WriteAllBytes(shortPath, File.ReadAllBytes(one).Take(50).ToArray());
            Check(!BrainSnapshot.Read(shortPath).Valid, "truncated brain rejected");
            MakeSnapshot(shortPath, 1, 1, 6, invalidScore: true);
            Check(!BrainSnapshot.Read(shortPath).Valid, "valid CRC cannot admit an invalid learned score");
            MakeSnapshot(shortPath, 1, 1, 6, invalidCount: true);
            Check(!BrainSnapshot.Read(shortPath).Valid, "valid CRC cannot admit mismatched counters");

            byte[] exact = File.ReadAllBytes(one);
            IntelligenceLibrary.Label(correct, "Reference duck", "Baseline only", "Reference brains");
            var relabeled = library.Load(Token).Brains.Single(item => item.File == correct.File);
            Check(relabeled.Name == "Reference duck" && relabeled.Notes == "Baseline only" &&
                relabeled.DisplayName == "Reference brains / Reference duck" &&
                File.ReadAllBytes(correct.File).SequenceEqual(exact), "brain library labels persist separately");
            string exported = Path.Combine(sandbox, "exported.bin");
            IntelligenceLibrary.ExactCopy(correct, exported);
            Check(File.ReadAllBytes(exported).SequenceEqual(exact) && BrainSnapshot.Read(exported).Valid &&
                Throws(() => IntelligenceLibrary.ExactCopy(advanced, exported)), "byte-identical verified export refuses overwrites");
            string fresh = Path.Combine(sandbox, "fresh.bin");
            IntelligenceLibrary.ExportEmpty(fresh);
            var empty = BrainSnapshot.Read(fresh);
            Check(empty.Valid && empty.Generation == 1 && empty.Counters.All(value => value == 0) &&
                empty.Actions.All(action => action.Count == 0) && Throws(() => IntelligenceLibrary.ExportEmpty(fresh)),
                "valid fresh-brain export keeps all existing files");

            var target = Folder("target");
            var brainFolder = Path.Combine(target, "WaddleBrain");
            Directory.CreateDirectory(brainFolder);
            string active = Path.Combine(brainFolder, "brain.bin");
            File.Copy(two, active);
            var existing = File.ReadAllBytes(active);
            Check(library.PrepareRestore(correct, target, prompt => false) == null && !File.Exists(Path.Combine(brainFolder, "Import.bin")),
                "declined confirmation produces no pending import");
            string pending = library.PrepareRestore(correct, target, prompt => prompt.Contains("Reference duck") && prompt.Contains("Generation"));
            Check(Directory.GetFiles(Path.Combine(sandbox, "archive", "Restore backups"), "brain.bin", SearchOption.AllDirectories).Length == 1 &&
                File.ReadAllBytes(pending).SequenceEqual(exact) && File.ReadAllBytes(active).SequenceEqual(existing) &&
                Throws(() => library.PrepareRestore(advanced, target, prompt => true)),
                "confirm, back up existing brain, stage exact bytes, decline pending overwrite");

            var recovery = Folder("partial");
            string recoveryPath = Path.Combine(recovery, "T0000001.CSV");
            var fullTelemetry = File.ReadAllBytes(Path.Combine(card, "T0000001.CSV"));
            File.WriteAllBytes(recoveryPath, fullTelemetry.Take(fullTelemetry.Length / 2).ToArray());
            var reimport = library.Import(new[] { recoveryPath }, Token, Ignore);
            Check(reimport.Sessions.Single(s => s.Id == session.Id).Rows(IntelligenceKind.T).Count() ==
                session.Rows(IntelligenceKind.T).Count(), "prefix from interrupted copy preserves longest original without duplicating");
            File.WriteAllText(recoveryPath, Header(IntelligenceKind.T) + "\ncorruption differs from prefix\n");
            reimport = library.Import(new[] { recoveryPath }, Token, Ignore);
            Check(reimport.Sessions.Single(s => s.Id == session.Id).Warnings.Any(text => text.Contains("Different originals")),
                "conflicting session archives withhold associations");

            var large = Folder("large");
            string telemetryFile = Path.Combine(large, "T0000003.CSV");
            var timer = Stopwatch.StartNew();
            const int rows = 32000;
            using (var output = File.CreateText(telemetryFile))
            {
                string header = Header(IntelligenceKind.T);
                output.WriteLine(header);
                for (int i = 0; i < rows; ++i)
                    output.WriteLine(Row(header, "session_id=R0000003", "elapsed_ms=" + 1000u * i, "movement_mode=Warwalking",
                        "radio_activity=Moderate", "gps_status=Fix acquired", "gps_coverage_pct=85", "battery_pct=66",
                        "operating_profile=Balanced", "event=snapshot"));
            }
            var heavy = library.Import(new[] { large }, Token, Ignore);
            var stats = new IntelligenceView(heavy.Sessions.ToArray(), new IntelligenceFilter { Movement = "Warwalking" });
            Console.WriteLine("Parsed and filtered {0:N0} telemetry rows in {1:0.00}s.", rows, timer.Elapsed.TotalSeconds);
            Check(stats.Telemetry.Length == rows && timer.Elapsed < TimeSpan.FromSeconds(45), "large archive performance");
            var cancel = new CancellationTokenSource();
            cancel.Cancel();
            bool cancelled = false;
            try { library.Import(new[] { large }, cancel.Token, Ignore); }
            catch (OperationCanceledException) { cancelled = true; }
            cancel.Dispose();
            Check(cancelled, "cancellable importer");

            var demo = Survey.LoadFile(Path.Combine(repo, "windows", "demo.csv"));
            Check(demo.Networks.Count > 0 && demo.WithGpsInterpolation(15000).Networks.Count == demo.Networks.Count,
                "legacy map and GPS filtering entry points");
            UserDataMigration();
            VisualSmoke(library, imported, view);
            Console.WriteLine("Passed {0} Stage 7 checks.", passed);
        }

        private static void UserDataMigration()
        {
            string previousData = Environment.GetEnvironmentVariable("WARWADDLER_DATA_DIR");
            string previousLegacy = Environment.GetEnvironmentVariable("WARWADDLER_LEGACY_DATA_DIR");
            try
            {
                Environment.SetEnvironmentVariable("WARWADDLER_DATA_DIR", Folder("user-data"));
                Environment.SetEnvironmentVariable("WARWADDLER_LEGACY_DATA_DIR", Folder("legacy-data"));
                string recordings = Path.Combine(UserStorage.LegacyRoot, "Recordings");
                Directory.CreateDirectory(recordings);
                Directory.CreateDirectory(UserStorage.Recordings);
                var source = Path.Combine(recordings, "R7654321.CSV");
                var distinct = Path.Combine(UserStorage.Recordings, "R7654321.CSV");
                Write(source, Survey.LegacyHeader, "100,40,-74,1111111111111111,2,-48");
                Write(distinct, Survey.LegacyHeader, "200,40,-74,2222222222222222,2,-48");
                File.Copy(source, Path.Combine(recordings, "duplicated.csv"));
                Write(Path.Combine(recordings, "broken.csv"), "not a recording");
                UserStorage.MigrateRecordings();
                UserStorage.MigrateRecordings();
                var stored = Directory.GetFiles(UserStorage.Recordings);
                Check(stored.Length == 2 && stored.Any(path => File.ReadAllBytes(path).SequenceEqual(File.ReadAllBytes(source))) &&
                    File.ReadAllText(distinct).Contains("2222222222222222") && Directory.GetFiles(recordings).Length == 3,
                    "legacy recording migration keeps both distinct originals and skips repeated copies");

                Directory.CreateDirectory(UserStorage.LegacyTiles);
                var tile = Path.Combine(UserStorage.LegacyTiles, "1-0-0.png");
                var cache = Path.Combine(UserStorage.TileCache, "1-0-0.png");
                var encoder = new PngBitmapEncoder();
                encoder.Frames.Add(BitmapFrame.Create(BitmapSource.Create(256, 256, 96, 96, PixelFormats.Bgra32, null,
                    new byte[256 * 256 * 4], 256 * 4)));
                using (var output = File.Create(tile)) encoder.Save(output);
                File.SetLastWriteTimeUtc(tile, DateTime.UtcNow.AddHours(1));
                Check(StreetTiles.LoadCache(tile, cache) != null && File.ReadAllBytes(tile).SequenceEqual(File.ReadAllBytes(cache)) &&
                    File.GetLastWriteTimeUtc(cache) == File.GetLastWriteTimeUtc(tile), "tile migration keeps the original and expiry");
                File.SetLastWriteTimeUtc(tile, DateTime.UtcNow.AddMinutes(-1));
                Check(StreetTiles.LoadCache(tile, null) == null, "expired legacy tiles are not reused");

                new ViewerSettings { Basemap = false, GpsOnly = true, InterpolationSeconds = 23 }.Save();
                var saved = ViewerSettings.Load();
                Check(!saved.Basemap && saved.GpsOnly && saved.InterpolationSeconds == 23, "viewer settings survive reopening");
            }
            finally
            {
                Environment.SetEnvironmentVariable("WARWADDLER_DATA_DIR", previousData);
                Environment.SetEnvironmentVariable("WARWADDLER_LEGACY_DATA_DIR", previousLegacy);
            }
        }

        private static void VisualSmoke(IntelligenceLibrary library, IntelligenceCatalog catalog, IntelligenceView view)
        {
            SynchronizationContext.SetSynchronizationContext(new System.Windows.Threading.DispatcherSynchronizationContext());
            var window = new IntelligenceWindow(library);
            var type = typeof(IntelligenceWindow);
            const BindingFlags flags = BindingFlags.Instance | BindingFlags.NonPublic;
            type.GetField("view", flags).SetValue(window, view);
            type.GetField("catalog", flags).SetValue(window, catalog);
            var picker = (System.Windows.Controls.ComboBox)type.GetField("brain", flags).GetValue(window);
            type.GetField("updating", flags).SetValue(window, true);
            picker.ItemsSource = catalog.Brains;
            picker.SelectedItem = catalog.Brains.First(brain => brain.Snapshot.Valid);
            type.GetField("updating", flags).SetValue(window, false);
            var render = type.GetMethod("Render", flags | BindingFlags.DeclaredOnly, null, Type.EmptyTypes, null);
            var root = (FrameworkElement)window.Content;
            int rendered = 0;
            foreach (double width in new[] { 890.0, 1330.0 })
            {
                for (int i = 0; i < 7; ++i)
                {
                    type.GetField("page", flags).SetValue(window, i);
                    render.Invoke(window, null);
                    root.Measure(new Size(width, 820));
                    root.Arrange(new Rect(0, 0, width, 820));
                    root.UpdateLayout();
                    var image = new RenderTargetBitmap((int)width, 820, 96, 96, PixelFormats.Pbgra32);
                    image.Render(root);
                    ++rendered;
                }
            }
            window.Close();
            Check(rendered == 14, "all seven WPF sections render at minimum and desktop sizes");
        }

        private static void BuildSession(string path)
        {
            Write(Path.Combine(path, "R0000001.CSV"), Survey.Header,
                "# session_start_utc=2026-11-27T23:59:30Z", "# route_track=1",
                "1001,40.000000,-74.000000,,,,", "55001,40.005500,-74.000000,,,,", "65001,40.006500,-74.000000,,,,",
                "75001,40.007500,-74.000000,,,,", "# route_break_ms=120001", "120001,40.010000,-74.000000,,,,",
                "140001,40.011000,-74.000000,,,,", "59000,40.0059,-74,aaaaaaaaaaaaaaaa,1,-52,wifi",
                "64000,,,aaaaaaaaaaaaaaaa,1,-55,wifi", "# route_distance_mm=1609344", "# movement_mode=Warwalking,180000,1609344");

            string t = Header(IntelligenceKind.T);
            Write(Path.Combine(path, "T0000001.CSV"), t,
                Telemetry(t, 51000, "Balanced", "snapshot"), Telemetry(t, 71000, "Balanced", "snapshot"),
                Telemetry(t, 81000, "Balanced", "snapshot"), Telemetry(t, 120050, "Balanced", "profile_transition"),
                Telemetry(t, 240000, "Balanced", "session_end"));
            string e = Header(IntelligenceKind.E);
            Write(Path.Combine(path, "E0000001.CSV"), e,
                Evaluation(e, 0, 60000, "Economy", "0.75", "PASS", 1, true),
                Evaluation(e, 60000, 120000, "Balanced", "0.00", "FAIL", 1, true),
                Evaluation(e, 120000, 180000, "Balanced", "0.50", "PASS", 1, false),
                Evaluation(e, 180000, 240000, "Balanced", "0.90", "PASS", 2, true),
                "truncated,row");
            string l = Header(IntelligenceKind.L);
            string positive = Row(l, "session_id=R0000001", "evaluation_id=1", "elapsed_ms=60000", "evaluation_start_ms=0",
                "operating_profile=Economy", "evaluated_context=35", "outcome=accepted", "reward_version=1", "reward=0.75");
            Write(Path.Combine(path, "L0000001.CSV"), l, positive, positive,
                Row(l, "session_id=R0000001", "evaluation_id=2", "elapsed_ms=120000", "evaluation_start_ms=60000",
                    "operating_profile=Balanced", "evaluated_context=35", "outcome=negative", "reward_version=1", "reward=0"));
            string s = Header(IntelligenceKind.S);
            Write(Path.Combine(path, "S0000001.CSV"), s,
                Row(s, "session_id=R0000001", "decision_id=1", "event=decision", "elapsed_ms=0", "window_start_ms=0",
                    "context=35", "active_profile=Economy", "recommended_profile=Balanced", "selection_type=exploration"),
                Row(s, "session_id=R0000001", "decision_id=1", "event=evaluation_closed", "elapsed_ms=60000", "window_start_ms=0",
                    "context=35", "active_profile=Economy", "recommended_profile=Balanced", "evaluation_id=1", "followed_manually=1"));
            string a = Header(IntelligenceKind.A);
            Write(Path.Combine(path, "A0000001.CSV"), a,
                Auto(a, 1, 59000, "decision", "queued"),
                Auto(a, 1, 60000, "transition", "applied"),
                Auto(a, 1, 120050, "evaluation", "applied"),
                Auto(a, 2, 130000, "manual_override", "manual_control"));
        }

        private static string Auto(string header, int id, int elapsed, string type, string outcome)
        {
            return Row(header, "session_id=R0000001", "decision_id=" + id, "event=" + type, "elapsed_ms=" + elapsed,
                "context=35", "previous_profile=Economy", "controller_outcome=" + outcome, "recommended_profile=Balanced",
                "actual_profile=" + (type == "decision" ? "Economy" : "Balanced"), "selection_type=exploitation",
                "manual_override=" + (type == "manual_override" ? 1 : 0), "evaluation_id=" + (type == "evaluation" ? "2" : "N/A"));
        }

        private static string Evaluation(string header, int start, int end, string profile, string reward, string gate, int version, bool gps)
        {
            return Row(header, "session_id=R0000001", "start_elapsed_ms=" + start, "end_elapsed_ms=" + end, "duration_ms=" + (end - start),
                "operating_profile=" + profile, "end_reason=full", "movement_mode=Warwalking", "radio_activity=Low", "battery_pct=65",
                "gps_fix_fraction=0.90000", "gps_valid_sentences=24", "gps_live_ms=50000", "reliability=" + (gate == "FAIL" ? "0.90" : "1.00"),
                "processing=0.80", "gps_quality=" + (gps ? "1" : "N/A"), "reward=" + reward,
                "confidence=0.69", "reliability_constraint=" + gate, "full_window=1", "sufficient_evidence=1", "comparable=1",
                "reward_version=" + version, "contributor_mask=" + (gps ? "13" : "5"), "effective_energy_weight=0.00000",
                "effective_reliability_weight=" + (gps ? "0.64286" : "0.69231"),
                "effective_processing_weight=" + (gps ? "0.28571" : "0.30769"), "effective_gps_weight=" + (gps ? "0.07143" : "0.00000"));
        }

        private static string Telemetry(string header, int time, string profile, string type)
        {
            return Row(header, "session_id=R0000001", "elapsed_ms=" + time, "gps_speed_mph=3.2", "smoothed_speed_mph=3.0",
                "movement_mode=Warwalking", "radio_activity=Low", "battery_pct=65", "gps_coverage_pct=90", "gps_status=Fix acquired",
                "operating_profile=" + profile, "event=" + type, "previous_profile=Economy", "economy_session_ms=60000",
                "balanced_session_ms=180000", "performance_session_ms=0");
        }

        private static string Header(IntelligenceKind kind)
        {
            string file = kind == IntelligenceKind.T ? "EnvironmentalTelemetry" :
                kind == IntelligenceKind.E ? "EvaluationCsv" : kind == IntelligenceKind.L ? "LearningCsv" :
                kind == IntelligenceKind.S ? "ShadowCsv" : "AutonomousCsv";
            string content = File.ReadAllText(Path.Combine(repo, "firmware", "src", file + ".cpp"));
            var literal = Regex.Match(content, @"CsvHeader\[\]\s*=([\s\S]*?);").Groups[1].Value;
            string header = String.Concat(Regex.Matches(literal, "\"([^\"]*)\"").Cast<Match>().Select(match => match.Groups[1].Value));
            return header.Replace(@"\n", "");
        }

        private static string Row(string header, params string[] values)
        {
            var fields = values.Select(pair => pair.Split(new[] { '=' }, 2)).ToDictionary(pair => pair[0], pair => pair[1]);
            return String.Join(",", header.Split(',').Select(name => fields.ContainsKey(name) ? fields[name] : "N/A"));
        }

        private static void MakeSnapshot(string filename, ulong generation, ushort version, uint firstTotal,
                                         bool invalidScore = false, bool invalidCount = false)
        {
            uint total = firstTotal + 3;
            using (var stream = new MemoryStream())
            using (var writer = new BinaryWriter(stream))
            {
                writer.Write(new[] { (byte)'W', (byte)'D', (byte)'B', (byte)'R' });
                foreach (ushort field in new ushort[] { 1, 1, 1, version, 1, 1, 108, 3 }) writer.Write(field);
                writer.Write(2640u); writer.Write(generation); writer.Write(0u);
                foreach (uint value in new[] { total, 0u, 1u, 1u, 3u, 3u, 1u, total - 1, 1u, 0u, 1u, 2u }) writer.Write(value);
                for (int i = 0; i < 324; ++i)
                {
                    writer.Write(i == 0 ? (invalidScore ? Single.NaN : 0f) : i == 1 ? 0.7f : i == 2 ? 0.4f : 0f);
                    writer.Write(i == 0 ? firstTotal - (invalidCount ? 2u : 3u) : i < 3 ? 3u : 0u);
                }
                var data = stream.ToArray();
                // Independent CRC-32/ISO-HDLC table-style algorithm.
                uint crc = UInt32.MaxValue;
                for (int i = 0; i < data.Length; ++i)
                {
                    if (i >= 32 && i < 36) continue;
                    uint value = (crc ^ data[i]) & 255;
                    for (int bit = 0; bit < 8; ++bit) value = (value & 1) != 0 ? (value >> 1) ^ 0xEDB88320u : value >> 1;
                    crc = (crc >> 8) ^ value;
                }
                Array.Copy(BitConverter.GetBytes(~crc), 0, data, 32, 4);
                File.WriteAllBytes(filename, data);
            }
        }

        private static bool Throws(Action action)
        {
            try { action(); return false; }
            catch (Exception error) { if (!IntelligenceLibrary.FileError(error)) throw; return true; }
        }

        private static string Folder(string name) { string path = Path.Combine(sandbox, name); Directory.CreateDirectory(path); return path; }
        private static void Write(string file, params string[] lines) { File.WriteAllLines(file, lines); }
        private static void Ignore(string message) { }
        private static void Check(bool result, string detail)
        {
            if (!result) throw new InvalidOperationException(detail);
            ++passed;
            Console.WriteLine("PASS " + detail);
        }
    }
}
