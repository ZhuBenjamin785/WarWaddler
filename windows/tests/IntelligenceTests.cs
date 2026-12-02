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
            MakeSnapshot(one, 1, 2, 6);
            MakeSnapshot(two, 2, 2, 7);
            MakeSnapshot(wrong, 1, 3, 6);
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
            Check(BrainContext.Preference(correct.Snapshot, 0).Label == "Limited evidence" &&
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
            MakeSnapshot(shortPath, 1, 2, 6, invalidScore: true);
            Check(!BrainSnapshot.Read(shortPath).Valid, "valid CRC cannot admit an invalid learned score");
            MakeSnapshot(shortPath, 1, 2, 6, invalidCount: true);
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

            var legacyPath = Path.Combine(sandbox, "stage8a-legacy.bin");
            MakeSnapshot(legacyPath, 4, 1, 6, context: BrainSnapshot.LegacyContextVersion);
            var legacyBrain = BrainSnapshot.Read(legacyPath);
            Check(legacyBrain.Valid && !legacyBrain.CanRestore && correct.Snapshot.CanRestore &&
                !IntelligenceWindow.ComparisonRows(legacyBrain, correct.Snapshot).Any(),
                "schema 1 brain stays readable and separate from current brains");
            var schemaSession = new WaddleSession("RSYNTH1");
            const string fields = "context_version,opening_context,closing_context,stable_context,context_reasons,context_gps_band";
            var schemaFields = fields.Split(',').Select((field, i) => new { field, i }).ToDictionary(entry => entry.field, entry => entry.i);
            var schemaRow = new DiagnosticRow(schemaSession, IntelligenceKind.E, schemaFields,
                "2,17,17,1,0,High".Split(','), 60000, 1);
            var unknownRow = new DiagnosticRow(schemaSession, IntelligenceKind.E, schemaFields,
                "2,108,17,0,0,High".Split(','), 60000, 2);
            var invalidVersion = new DiagnosticRow(schemaSession, IntelligenceKind.E, schemaFields,
                "bad,17,17,1,0,High".Split(','), 60000, 3);
            Check(schemaRow.ContextSchema == 2 && schemaRow.OwnContext.Index == 17 &&
                unknownRow.OwnContext.Index < 0 && !unknownRow.Eligible &&
                invalidVersion.ContextSchema == 0 && invalidVersion.OwnContext.Index < 0,
                "schema 2 uses recorded opening context and preserves invalid evidence");


            RewardV2Checks(correct.Snapshot);
            FailureChecks(correct.Snapshot);
            IntegrityChecks(correct.Snapshot);
            EvidenceChecks();
            AdaptiveChecks();
            var demo = Survey.LoadFile(Path.Combine(repo, "windows", "demo.csv"));
            Check(demo.Networks.Count > 0 && demo.WithGpsInterpolation(15000).Networks.Count == demo.Networks.Count,
                "legacy map and GPS filtering entry points");
            var longRecording = new System.Text.StringBuilder();
            longRecording.AppendLine(Survey.Header);
            for (int i = 0; i < 10000; ++i)
            {
                if (i == 1024) longRecording.AppendLine("# signal_index=limited");
                longRecording.Append(i * 20).Append(",12.3,45.6,").Append(i.ToString("x16"))
                    .AppendLine(i % 2 == 0 ? ",6,-55,wifi" : ",,-62,ble");
            }
            longRecording.AppendLine("200020,12.3,45.6,0000000000001000,6,-58,wifi");
            longRecording.AppendLine("200040,12.3,45.6,0000000000001000,,-62,ble");
            using (var reader = new StringReader(longRecording.ToString()))
                Check(Survey.Load(reader).Networks.Count == 10001,
                    "long recording keeps new signals after the index marker and deduplicates repeats by radio");
            UserDataMigration();
            DuckProfiles();
            CardputerImportTests.Run(sandbox, Check);
            VisualSmoke(library, imported, view);
            Console.WriteLine("Passed {0} Windows regression checks.", passed);
        }

        private static byte[] DuckSnapshot(uint revision, string name, uint captured, ulong id)
        {
            byte[] bytes = new byte[172];
            Array.Copy(System.Text.Encoding.ASCII.GetBytes("WWLF"), bytes, 4);
            bytes[4] = 1; bytes[6] = 172;
            Array.Copy(BitConverter.GetBytes(revision), 0, bytes, 8, 4);
            Array.Copy(BitConverter.GetBytes(id), 0, bytes, 16, 8);
            Array.Copy(BitConverter.GetBytes(100000ul), 0, bytes, 24, 8);
            Array.Copy(BitConverter.GetBytes(7200ul), 0, bytes, 32, 8);
            Array.Copy(BitConverter.GetBytes(2200000ul), 0, bytes, 40, 8);
            Array.Copy(BitConverter.GetBytes(1800000ul), 0, bytes, 48, 8);
            Array.Copy(BitConverter.GetBytes(95000ul), 0, bytes, 80, 8);
            Array.Copy(BitConverter.GetBytes(1800000ul), 0, bytes, 88, 8);
            Array.Copy(BitConverter.GetBytes(1780000000u), 0, bytes, 96, 4);
            Array.Copy(BitConverter.GetBytes(1780100000u), 0, bytes, 100, 4);
            Array.Copy(BitConverter.GetBytes(3600u), 0, bytes, 104, 4);
            bytes[108] = 3; bytes[112] = 2; bytes[116] = 1; bytes[120] = 14; bytes[124] = 90; bytes[128] = 1;
            bytes[132] = 7; bytes[136] = 4; bytes[140] = 1;
            Array.Copy(BitConverter.GetBytes(captured), 0, bytes, 144, 4);
            Array.Copy(BitConverter.GetBytes(-4), 0, bytes, 148, 4);
            bytes[152] = 18; bytes[153] = 7; bytes[154] = 0; bytes[155] = (byte)name.Length;
            Array.Copy(System.Text.Encoding.ASCII.GetBytes(name), 0, bytes, 156, name.Length);
            uint crc = UInt32.MaxValue;
            for (int i = 0; i < bytes.Length; ++i)
            {
                if (i >= 12 && i < 16) continue;
                uint next = (crc ^ bytes[i]) & 255;
                for (int bit = 0; bit < 8; ++bit) next = (next >> 1) ^ ((next & 1) == 0 ? 0u : 0xedb88320u);
                crc = (crc >> 8) ^ next;
            }
            Array.Copy(BitConverter.GetBytes(~crc), 0, bytes, 12, 4);
            return bytes;
        }

        private static void DuckProfiles()
        {
            string previous = Environment.GetEnvironmentVariable("WARWADDLER_DATA_DIR");
            try
            {
                Environment.SetEnvironmentVariable("WARWADDLER_DATA_DIR", Folder("duck-profile-data"));
                string card = Folder("WaddleLife");
                string path = Path.Combine(card, "Duck000.wdl");
                var bytes = DuckSnapshot(1, "Noodle", 1780200000u, 31);
                File.WriteAllBytes(path, bytes);
                var first = DuckProfile.Import(path);
                Check(first.Name == "Noodle" && first.Food == -4 && first.Mood == "Grateful" && first.Walking == 1800000ul &&
                    first.Completed == 3 && first.Meaningful == 2 && first.Interrupted == 1 && first.Achievements.Single() == "First Waddle",
                    "duck snapshot displays original history, recent food and milestone");
                Check(DuckProfile.Age(first.Adoption, first.Captured) == "2 days" &&
                    DuckProfile.Age(first.Adoption, 0) == "Unavailable" && DuckProfile.Utc(0) == "Unavailable",
                    "duck snapshot labels unknown UTC and computes calendar age at capture");
                DuckProfile.Import(path);
                Check(Directory.GetFiles(DuckProfile.Library, "*.wdl").Length == 1 &&
                    DuckProfile.Saved().Single().Fed == 14, "reimporting the same duck snapshot preserves counts");
                string second = Path.Combine(card, "Duck001.wdl");
                File.WriteAllBytes(second, DuckSnapshot(2, "Puddle", 0, 31));
                DuckProfile.Import(second);
                DuckProfile.Import(path);
                Check(DuckProfile.Saved().Single().Generation == 2 && DuckProfile.Saved().Single().Name == "Puddle" &&
                    Directory.GetFiles(DuckProfile.Library, "*.wdl").Length == 2, "renaming keeps the same identity and older exports cannot rewind it");
                File.WriteAllBytes(second, DuckSnapshot(2, "Other", 0, 31));
                bool conflict = false;
                try { DuckProfile.Import(second); } catch (InvalidDataException) { conflict = true; }
                bytes[152] ^= 1;
                bool invalid = false;
                try { DuckProfile.Parse(bytes); } catch (InvalidDataException) { invalid = true; }
                File.WriteAllBytes(Path.Combine(DuckProfile.Library, "broken.wdl"), bytes);
                Check(conflict && invalid && DuckProfile.Saved().Single().Name == "Puddle",
                    "invalid files and revision collisions cannot replace a verified duck snapshot");
                var window = new DuckProfileWindow();
                var content = (FrameworkElement)window.Content;
                content.Measure(new Size(420, 360));
                content.Arrange(new Rect(0, 0, 420, 360));
                var image = new RenderTargetBitmap(420, 360, 96, 96, PixelFormats.Pbgra32);
                image.Render(content);
                window.Close();
                Check(image.PixelWidth == 420, "Duck Profile renders at its compact window size");
                Check(!Directory.Exists(UserStorage.Intelligence), "duck imports use a separate library from WaddleBrain");
            }
            finally { Environment.SetEnvironmentVariable("WARWADDLER_DATA_DIR", previous); }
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

        private static void RewardV2Checks(BrainSnapshot current)
        {
            var legacyPath = Path.Combine(sandbox, "stage8a-reward1-context2.bin");
            MakeSnapshot(legacyPath, 8, 1, 6);
            var historical = BrainSnapshot.Read(legacyPath);
            Check(historical.Valid && !historical.CanRestore && current.CanRestore && !BrainSnapshot.Comparable(historical, current),
                "Reward V1 context-2 brain remains viewable and separate");

            var session = new WaddleSession("R0000012");
            string header = Header(IntelligenceKind.E);
            var columns = header.Split(',').Select((name, i) => new { name, i }).ToDictionary(entry => entry.name, entry => entry.i);
            string complete = Row(header, "session_id=R0000012", "start_elapsed_ms=0", "end_elapsed_ms=60000", "duration_ms=60000",
                "operating_profile=Balanced", "context_version=2", "opening_context=35", "closing_context=35", "stable_context=1",
                "reward_version=2", "reliability=1", "survey_adequacy=1", "resource_efficiency=0.5", "processing_health=1",
                "effective_reliability_weight=0.35", "effective_survey_adequacy_weight=0.30", "effective_resource_efficiency_weight=0.25",
                "effective_processing_health_weight=0.10", "contributor_mask=15", "reward=0.875",
                "reliability_constraint=PASS", "full_window=1", "sufficient_evidence=1", "comparable=1", "suitable_for_learning=1",
                "wifi_opportunities=10", "ble_opportunities=10", "wifi_uncovered_ms=0", "ble_uncovered_ms=0",
                "radio_busy_ms=36000", "display_frames=600", "evaluation_rejection=eligible");
            var evaluated = new DiagnosticRow(session, IntelligenceKind.E, columns, complete.Split(','), 60000, 1);
            var altered = new DiagnosticRow(session, IntelligenceKind.E, columns, complete.Replace(",0.35,", ",0.34,").Split(','), 120000, 2);
            var incomplete = new DiagnosticRow(session, IntelligenceKind.E, columns, complete.Replace(",15,", ",7,").Split(','), 180000, 3);
            var inflated = new DiagnosticRow(session, IntelligenceKind.E, columns, complete.Replace(",0.875,", ",0.980,").Split(','), 240000, 4);
            var describe = typeof(IntelligenceWindow).GetMethod("Describe", BindingFlags.Static | BindingFlags.NonPublic);
            var details = (string)describe.Invoke(null, new object[] { evaluated });
            Check(details.Contains("wifi opportunities 10") && details.Contains("resource efficiency 0.500") &&
                details.Contains("reward version 2") && details.Contains("evaluation eligible") &&
                evaluated.Eligible && evaluated.RewardGroup.StartsWith("Reward 2", StringComparison.Ordinal) &&
                evaluated.UInt("wifi_opportunities") == 10 && evaluated.Score("resource_efficiency") == 0.5 &&
                !altered.Eligible && !incomplete.Eligible && !inflated.Eligible, "Reward V2 composition, proxies and aggregate validation");
            string learningHeader = Header(IntelligenceKind.L);
            var learningColumns = learningHeader.Split(',').Select((name, i) => new { name, i }).ToDictionary(entry => entry.name, entry => entry.i);
            string outcome = Row(learningHeader, "session_id=R0000012", "evaluation_id=1", "elapsed_ms=60000", "evaluation_start_ms=0",
                "operating_profile=Balanced", "context_version=2", "start_context=35", "outcome=accepted", "reward_version=2", "reward=0.875");
            var learned = new DiagnosticRow(session, IntelligenceKind.L, learningColumns, outcome.Split(','), 60000, 1);
            var unlinked = new DiagnosticRow(session, IntelligenceKind.L, learningColumns, outcome.Split(','), 120000, 2);
            session.Logs[IntelligenceKind.E] = new List<DiagnosticRow> { evaluated };
            session.Logs[IntelligenceKind.L] = new List<DiagnosticRow> { learned, unlinked };
            session.Index();
            Check(IntelligenceView.Accepted(learned) && !IntelligenceView.Accepted(unlinked),
                "Reward V2 analytics requires a comparable linked evaluation");
        }

        private static void FailureChecks(BrainSnapshot current)
        {
            string archive = Path.Combine(sandbox, "stage8b-outcome-1.bin");
            MakeSnapshot(archive, 13, 2, 6, outcomes: 1);
            var old = BrainSnapshot.Read(archive);
            Check(old.Valid && !old.CanRestore && current.CanRestore && !BrainSnapshot.Comparable(old, current),
                "Stage 8B Reward V2 brains remain viewable with their original outcome semantics");

            const string sessionId = "R0000013";
            var session = new WaddleSession(sessionId);
            var evaluations = new List<DiagnosticRow>();
            var experiences = new List<DiagnosticRow>();
            var header = Header(IntelligenceKind.E);
            var columns = header.Split(',').Select((name, i) => new { name, i }).ToDictionary(item => item.name, item => item.i);
            var learnHeader = Header(IntelligenceKind.L);
            var learnColumns = learnHeader.Split(',').Select((name, i) => new { name, i }).ToDictionary(item => item.name, item => item.i);
            for (uint id = 1; id <= 3; ++id)
            {
                bool complete = id == 1, terminal = id == 2;
                uint start = (id - 1) * 60000, end = complete ? 60000u : 120000u;
                string outcome = complete ? "complete_v2" : terminal ? "terminal_failure" : "unscored";
                string attribution = complete ? "none" : terminal ? "confirmed_profile" : "external";
                string reward = complete ? "0.95" : terminal ? "0" : "N/A";
                string mode = complete ? "full" : terminal ? "terminal_failure" : "interrupted";
                var source = Row(header, "session_id=" + sessionId, "evaluation_id=" + id, "start_elapsed_ms=" + start,
                    "end_elapsed_ms=" + end, "operating_profile=Performance", "context_version=2", "opening_context=35",
                    "closing_context=35", "stable_context=1", "outcome_version=2", "evaluation_outcome=" + outcome,
                    "failure_type=" + (terminal ? "profile_deadline" : complete ? "none" : "card_removed"),
                    "failure_attribution=" + attribution, "failure_evidence=" + (terminal ? "isolated" : "direct"),
                    "failure_during_transition=0", "failure_elapsed_ms=" + end, "failure_amount=2200", "failure_detail=70",
                    "failure_mask=" + (terminal ? "65536" : complete ? "0" : "2"),
                    "safety_action=" + (terminal ? "stop_and_cooldown" : complete ? "none" : "stop_recording"),
                    "terminal_eligible=" + (terminal ? "1" : "0"), "end_reason=" + mode, "full_window=" + (complete ? "1" : "0"),
                    "sufficient_evidence=" + (complete ? "1" : "0"), "comparable=" + (complete ? "1" : "0"),
                    "suitable_for_learning=" + (complete ? "1" : "0"), "reward_version=2", "reward=" + reward,
                    "contributor_mask=" + (complete ? "15" : "0"), "reliability_constraint=" + (complete ? "PASS" : "N/A"),
                    "reliability=" + (complete ? "1" : "N/A"), "survey_adequacy=" + (complete ? "1" : "N/A"),
                    "resource_efficiency=" + (complete ? "0.8" : "N/A"), "processing_health=" + (complete ? "1" : "N/A"),
                    "effective_reliability_weight=" + (complete ? "0.35" : "0"), "effective_survey_adequacy_weight=" + (complete ? "0.30" : "0"),
                    "effective_resource_efficiency_weight=" + (complete ? "0.25" : "0"), "effective_processing_health_weight=" + (complete ? "0.10" : "0"));
                evaluations.Add(new DiagnosticRow(session, IntelligenceKind.E, columns, source.Split(','), end, (int)id + 2));

                var decision = Row(learnHeader, "session_id=" + sessionId, "evaluation_id=" + id, "elapsed_ms=" + end,
                    "evaluation_start_ms=" + start, "operating_profile=Performance", "context_version=2", "start_context=35",
                    "outcome_version=2", "reward_version=2", "reward=" + reward, "evaluation_outcome=" + outcome,
                    "failure_attribution=" + attribution, "outcome=" + (complete ? "accepted" : terminal ? "negative" : "rejected"));
                experiences.Add(new DiagnosticRow(session, IntelligenceKind.L, learnColumns, decision.Split(','), end, (int)id));
            }
            session.Logs[IntelligenceKind.E] = evaluations;
            session.Logs[IntelligenceKind.L] = experiences;
            session.Index();
            var view = new IntelligenceView(new[] { session }, new IntelligenceFilter());
            var run = view.OperationalResults().Single();
            Check(evaluations[1].TerminalEligible && !evaluations[1].Eligible &&
                session.EvaluationLink(experiences[1]) == evaluations[1] && IntelligenceView.Accepted(experiences[1]) &&
                !IntelligenceView.Accepted(experiences[2]), "explicit IDs link terminal negatives while excluding external failures");
            Check(run.Attempts == 3 && run.Completed == 1 && run.Positive == 1 && run.Negative == 1 && run.Rejected == 1 &&
                run.External == 1 && run.Confirmed == 1 && run.Safety == 2 && Math.Abs(run.OutsideLearning - 1.0 / 3.0) < 0.00001 &&
                run.AcceptedMean == 0.95 && run.AcceptedOutcomeMean == 0.475,
                "operational statistics expose rejection, intermittent failure and mean including negatives");
            var describe = typeof(IntelligenceWindow).GetMethod("Describe", BindingFlags.Static | BindingFlags.NonPublic);
            var detail = (string)describe.Invoke(null, new object[] { evaluations[1] });
            Check(detail.Contains("Terminal outcome utility 0") && detail.Contains("confirmed_profile") &&
                detail.Contains("failure detail 70") && detail.Contains("stop_and_cooldown"),
                "incident details expose evidence, terminal eligibility and safety action");
        }

        private static void IntegrityChecks(BrainSnapshot current)
        {
            string migrated = Path.Combine(sandbox, "stage8c-format1.bin");
            string unsupported = Path.Combine(sandbox, "stage8d-unsupported-config.bin");
            MakeSnapshot(migrated, 14, 2, 6, legacyFormat: true);
            MakeSnapshot(unsupported, 15, 2, 6, configuration: BrainSnapshot.CanonicalConfiguration ^ 1u);
            var old = BrainSnapshot.Read(migrated);
            var unknown = BrainSnapshot.Read(unsupported);
            string contract = File.ReadAllText(Path.Combine(repo, "firmware", "src", "RewardContract.h"));
            Check(contract.Contains("stage8CConfigurationId = " + BrainSnapshot.CanonicalConfiguration + "u") &&
                contract.Contains("stage8CCompositionId = " + BrainSnapshot.CanonicalComposition + "u") &&
                old.CanRestore && old.Format == 1 && current.Format == 4 && BrainSnapshot.Comparable(old, current),
                "firmware and Windows agree on the 8C migration contract across both layouts");
            Check(unknown.Valid && !unknown.CanRestore && !BrainSnapshot.Comparable(unknown, current) &&
                unknown.Status.Contains("archival export"), "CRC-valid unknown evaluator configurations are archival only");

            var session = new WaddleSession("R0000014");
            string header = Header(IntelligenceKind.E, contract: true);
            var columns = header.Split(',').Select((field, i) => new { field, i }).ToDictionary(item => item.field, item => item.i);
            Func<uint, uint, uint, DiagnosticRow> outcome = (id, start, configuration) =>
            {
                uint end = start + 60000;
                string row = Row(header, "session_id=R0000014", "evaluation_id=" + id, "start_elapsed_ms=" + start,
                    "end_elapsed_ms=" + end, "duration_ms=60000", "end_reason=full", "operating_profile=Balanced",
                    "context_version=2", "opening_context=35", "closing_context=35", "stable_context=1", "outcome_version=2",
                    "evaluation_outcome=complete_v2", "reward_version=2", "reward=0.9", "contributor_mask=15",
                    "reward_composition_id=" + BrainSnapshot.CanonicalComposition, "evaluator_config_id=" + configuration, "session_token=15",
                    "reliability=0.9", "survey_adequacy=0.9", "resource_efficiency=0.9", "processing_health=0.9",
                    "effective_reliability_weight=0.35", "effective_survey_adequacy_weight=0.30", "effective_resource_efficiency_weight=0.25",
                    "effective_processing_health_weight=0.10", "reliability_constraint=PASS", "full_window=1",
                    "sufficient_evidence=1", "comparable=1", "suitable_for_learning=1");
                return new DiagnosticRow(session, IntelligenceKind.E, columns, row.Split(','), end, (int)id);
            };
            var good = outcome(1, 0, BrainSnapshot.CanonicalConfiguration);
            var wrong = outcome(2, 60000, BrainSnapshot.CanonicalConfiguration + 1);
            var unstamped = outcome(3, 120000, 0);
            session.Logs[IntelligenceKind.E] = new List<DiagnosticRow> { good, wrong, unstamped };
            session.Index();
            var view = new IntelligenceView(new[] { session }, new IntelligenceFilter());
            var summaries = view.OperationalResults().ToArray();
            Check(good.Eligible && !wrong.Eligible && !unstamped.Eligible && summaries.Length == 3 &&
                summaries.Count(item => item.CompleteMean == 0.9) == 1 && summaries.Sum(item => item.Incompatible) == 2 &&
                !summaries.Any(item => item.AcceptedOutcomeMean.HasValue), "unknown contracts stay visible without entering reward comparisons");
            var duplicateSession = new WaddleSession("R0000015");
            var first = outcome(1, 0, BrainSnapshot.CanonicalConfiguration);
            var second = outcome(1, 0, BrainSnapshot.CanonicalConfiguration);
            duplicateSession.Logs[IntelligenceKind.E] = new List<DiagnosticRow> { first, second };
            duplicateSession.Index();
            Check(first.ConflictingEvaluation && second.ConflictingEvaluation && !first.Eligible && !second.Eligible,
                "conflicting explicit window IDs cannot enter averages");

            string learningHeader = Header(IntelligenceKind.L, contract: true);
            var learningColumns = learningHeader.Split(',').Select((field, i) => new { field, i })
                .ToDictionary(item => item.field, item => item.i);
            foreach (bool conflict in new[] { false, true })
            {
                session = new WaddleSession("R0000014");
                var evaluation = outcome(1, 0, BrainSnapshot.CanonicalConfiguration);
                Func<int, string, DiagnosticRow> learned = (rowNumber, result) => new DiagnosticRow(session,
                    IntelligenceKind.L, learningColumns, Row(learningHeader, "session_id=R0000014", "evaluation_id=1",
                        "elapsed_ms=60000", "evaluation_start_ms=0", "operating_profile=Balanced", "context_version=2",
                        "start_context=35", "evaluated_context=35", "outcome_version=2", "reward_version=2",
                        "evaluation_outcome=complete_v2", "reward=0.9", "reward_composition_id=" + BrainSnapshot.CanonicalComposition,
                        "evaluator_config_id=" + BrainSnapshot.CanonicalConfiguration, "session_token=15",
                        "outcome=" + result, "reason=entry_" + rowNumber).Split(','), 60000, rowNumber);
                var rows = new List<DiagnosticRow> { learned(1, "accepted"), learned(2, conflict ? "rejected" : "accepted") };
                session.Logs[IntelligenceKind.E] = new List<DiagnosticRow> { evaluation };
                session.Logs[IntelligenceKind.L] = rows;
                session.Index();
                var revised = new IntelligenceView(new[] { session }, new IntelligenceFilter());
                Check(revised.Learning.Count(IntelligenceView.Accepted) == (conflict ? 0 : 1) &&
                    revised.OperationalResults().Single().Positive == (conflict ? 0 : 1) &&
                    session.Warnings.Any(message => message.Contains("Conflicting learning rows")) == conflict &&
                    session.Rows(IntelligenceKind.L).Count() == 2,
                    conflict ? "contradictory learning rows remain visible with no canonical outcome" :
                        "learning progression and counts accept one canonical row per evaluation");
            }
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
            string e = String.Join(",", Header(IntelligenceKind.E).Split(',').Select(column =>
                column.Replace("survey_adequacy", "energy").Replace("resource_efficiency", "processing")
                      .Replace("processing_health", column.StartsWith("effective_", StringComparison.Ordinal) ? "gps" : "gps_quality")));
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

        private static string Header(IntelligenceKind kind, bool contract = false)
        {
            string file = kind == IntelligenceKind.T ? "EnvironmentalTelemetry" :
                kind == IntelligenceKind.E ? "EvaluationCsv" : kind == IntelligenceKind.L ? "LearningCsv" :
                kind == IntelligenceKind.S ? "ShadowCsv" : "AutonomousCsv";
            string content = File.ReadAllText(Path.Combine(repo, "firmware", "src", file + ".cpp"));
            var literal = Regex.Match(content, @"CsvHeader\[\]\s*=([\s\S]*?);").Groups[1].Value;
            string header = String.Concat(Regex.Matches(literal, "\"([^\"]*)\"").Cast<Match>().Select(match => match.Groups[1].Value));
            header = header.Replace(@"\n", "");
            return contract ? header : header.Replace(",reward_composition_id,evaluator_config_id,session_token", "");
        }

        private static string Row(string header, params string[] values)
        {
            var fields = values.Select(pair => pair.Split(new[] { '=' }, 2)).ToDictionary(pair => pair[0], pair => pair[1]);
            return String.Join(",", header.Split(',').Select(name => fields.ContainsKey(name) ? fields[name] : "N/A"));
        }

        private static void EvidenceChecks()
        {
            string legacy = Path.Combine(sandbox, "stage8d-format2.bin");
            string current = Path.Combine(sandbox, "stage8e-measured.bin");
            MakeSnapshot(legacy, 25, 2, 6, priorFormat: true);
            var previous = BrainSnapshot.Read(legacy);
            var legacyArm = previous.Actions[1];
            Check(previous.CanRestore && previous.Format == 2 && legacyArm.Count == 3 && legacyArm.Estimate == .7f &&
                legacyArm.Measured == 0 && !legacyArm.StdDev.HasValue && legacyArm.Strength == "Limited",
                "format 2 retains Stage 8D utility and counts with variance and outings unavailable");

            var varying = new BrainAction(.5f, 3, .5f, .5f, 3, 1, 3);
            MakeSnapshot(current, 26, 2, 6, measuredArm: varying);
            var loaded = BrainSnapshot.Read(current);
            var action = loaded.Actions[1];
            var sameMean = new BrainAction(.5f, 3, .5f, 0, 3, 1, 3);
            Check(loaded.CanRestore && BrainSnapshot.Comparable(previous, loaded) && action.Valid &&
                action.MeasuredMean == .5f && action.Variance == .25 && action.StdDev == .5 &&
                action.Outings == 1 && action.Concentration == 1 && action.Width > sameMean.Width,
                "current snapshots restore the firmware lifetime mean, sample variance, outing concentration and uncertainty");

            loaded.Actions[0] = new BrainAction(.55f, 24, .55f, 0, 24, 8, 3);
            loaded.Actions[1] = new BrainAction(.59f, 24, .59f, 0, 24, 8, 3);
            loaded.Actions[2] = new BrainAction(.87f, 24, .87f, 0, 24, 8, 3);
            var preference = BrainContext.Preference(loaded, 0);
            Check(loaded.Actions.All(a => a.Measured == 0 || a.Strength == "Established") &&
                preference.Profile == 2 && preference.Evidence == .85 &&
                Math.Abs(loaded.Actions[2].Width - .13 / Math.Sqrt(8)) < .000001,
                "distinct outings and separated uncertainty reproduce the firmware established lead");
            loaded.Actions[1] = new BrainAction(.86f, 24, .86f, 0, 24, 8, 3);
            preference = BrainContext.Preference(loaded, 0);
            Check(preference.Profile == -1 && preference.Evidence == .55, "overlapping widths withhold an established lead");
            loaded.Actions[1] = new BrainAction(.59f, 24, .59f, 0, 24, 1, 24);
            preference = BrainContext.Preference(loaded, 0);
            Check(preference.Profile == -1 && preference.Evidence == .25, "one dense outing remains limited evidence");

            MakeSnapshot(current, 27, 2, 6, measuredArm: new BrainAction(.5f, 3, .5f, -.5f, 3, 1, 3));
            Check(!BrainSnapshot.Read(current).Valid, "valid CRC cannot admit a negative second central moment");
            MakeSnapshot(current, 28, 2, 6, measuredArm: new BrainAction(.5f, 3, .5f, 0, 3, 1, 2));
            Check(!BrainSnapshot.Read(current).Valid, "valid CRC cannot admit inconsistent outing counters");
        }

        private static void AdaptiveChecks()
        {
            string file = Path.Combine(sandbox, "stage8f-adaptive.bin");
            var lifetime = new BrainAction(.5f, 3, .5f, .5f, 3, 2, 2);
            MakeSnapshot(file, 29, 2, 6, measuredArm: lifetime, statisticalFormat: true);
            var previous = BrainSnapshot.Read(file);
            var old = previous.Actions[1];
            Check(previous.CanRestore && previous.Format == 3 && old.Variance == .25 && old.Outings == 2 &&
                old.Recent.Samples == 0 && old.PolicyUtility == .5 && old.RecentStrength == "Limited",
                "Stage 8E snapshots retain historical variance and outings with an explicitly limited adaptive prior");
            const float variance = (.81f * .145f * .145f + .09f * .355f * .355f + .10f * .855f * .855f) / (1 - .6742f);
            var recent = new RecentEvidence(.145f, variance * (1 - .6742f), .6742f, .82f, 24, 3);
            MakeSnapshot(file, 30, 2, 6, measuredArm: new BrainAction(.5f, 3, .5f, .5f, 3, 2, 2, recent));
            var current = BrainSnapshot.Read(file);
            var action = current.Actions[1];
            Check(current.CanRestore && current.Format == 4 && BrainSnapshot.Comparable(previous, current) &&
                Math.Abs(action.PolicyUtility - .145) < .000001 && action.Estimate == .5f &&
                Math.Abs(action.Recent.StdDev.Value - Math.Sqrt(variance)) < .000001 &&
                Math.Abs(action.Recent.Effective - .5 / .82) < .000001 && action.Recent.Age == 24,
                "format 4 reproduces firmware weighted variance, support, freshness and separate utilities");
            MakeSnapshot(file, 31, 2, 6, measuredArm: new BrainAction(.5f, 3, .5f, .5f, 3, 2, 2,
                new RecentEvidence(.145f, .1f, .9f, .82f, 24, 3)));
            Check(!BrainSnapshot.Read(file).Valid, "a valid CRC cannot admit inconsistent squared outing weights");
            MakeSnapshot(file, 32, 2, 6, measuredArm: new BrainAction(.5f, 3, .5f, .5f, 3, 2, 2, recent),
                reservedAdaptiveByte: 1);
            Check(!BrainSnapshot.Read(file).Valid, "a valid CRC cannot hide an unknown adaptive encoding");

            current.Actions[0] = new BrainAction(.9f, 24, .9f, 0, 24, 8, 3, new RecentEvidence(.3f, 0, .06f, .13f, 6, 24));
            current.Actions[1] = new BrainAction(.5f, 24, .5f, 0, 24, 8, 3, new RecentEvidence(.6f, 0, .06f, .13f, 4, 24));
            current.Actions[2] = new BrainAction(.6f, 24, .6f, 0, 24, 8, 3, new RecentEvidence(.9f, 0, .06f, .13f, 0, 24));
            Check(BrainContext.Preference(current, 0).Profile == 0 && BrainContext.Preference(current, 0, recent: true).Profile == 2,
                "the same snapshot can display different lifetime and adaptive leads");

            string heading = "event,context,context_version,evidence_version,eligible_profile_mask,probe_kind,performance_reward," +
                "performance_adaptive_utility,performance_utility_delta,performance_evidence_age,performance_adaptive_origin";
            var fields = heading.Split(',').Select((name, index) => new { name, index }).ToDictionary(item => item.name, item => item.index);
            var decision = new DiagnosticRow(new WaddleSession("R0000001"), IntelligenceKind.S, fields,
                "decision,21,2,2,6,stale,0.60000,0.90000,+0.30000,60,observed".Split(','), 60000, 1);
            var describe = typeof(IntelligenceWindow).GetMethod("Describe", BindingFlags.Static | BindingFlags.NonPublic);
            string explanation = (string)describe.Invoke(null, new object[] { decision });
            Check(explanation.Contains("probe stale") && explanation.Contains("Performance recent utility 0.90000") &&
                explanation.Contains("Performance eligible") && explanation.Contains("Economy excluded") && decision.Decimal("performance_utility_delta") == .3,
                "adaptive decision details explain stale probes, eligibility and recorded current utility");
        }

        private static void MakeSnapshot(string filename, ulong generation, ushort version, uint firstTotal,
                                         bool invalidScore = false, bool invalidCount = false, ushort context = BrainSnapshot.ContextVersion,
                                         ushort outcomes = BrainSnapshot.AlgorithmVersion, bool legacyFormat = false,
                                         uint configuration = BrainSnapshot.CanonicalConfiguration, bool priorFormat = false,
                                         BrainAction? measuredArm = null, bool statisticalFormat = false, byte reservedAdaptiveByte = 0)
        {
            uint total = firstTotal + 3;
            using (var stream = new MemoryStream())
            using (var writer = new BinaryWriter(stream))
            {
                writer.Write(new[] { (byte)'W', (byte)'D', (byte)'B', (byte)'R' });
                var old = legacyFormat || version == BrainSnapshot.LegacyRewardVersion || outcomes == 1;
                ushort format = old ? (ushort)1 : priorFormat ? (ushort)2 : statisticalFormat ? (ushort)3 : (ushort)4;
                foreach (ushort field in new ushort[] { format, 1, version == BrainSnapshot.LegacyRewardVersion ? (ushort)1 : outcomes, version, context, 1, 108, 3 }) writer.Write(field);
                writer.Write(old ? 2640u : priorFormat ? 2648u : statisticalFormat ? 9128u : 15608u);
                writer.Write(generation); writer.Write(0u);
                if (!old) { writer.Write(BrainSnapshot.CanonicalComposition); writer.Write(configuration); }
                foreach (uint value in new[] { total, 0u, 1u, 1u, 3u, 3u, 1u, total - 1, 1u, 0u, 1u, 2u }) writer.Write(value);
                for (int i = 0; i < 324; ++i)
                {
                    writer.Write(i == 0 ? (invalidScore ? Single.NaN : 0f) : i == 1 ? (measuredArm.HasValue ? measuredArm.Value.Estimate : .7f) : i == 2 ? .4f : 0f);
                    writer.Write(i == 0 ? firstTotal - (invalidCount ? 2u : 3u) : i < 3 ? 3u : 0u);
                    if (format >= 3)
                    {
                        BrainAction evidence = i == 1 ? measuredArm.GetValueOrDefault() : default(BrainAction);
                        writer.Write(evidence.MeasuredMean); writer.Write(evidence.M2); writer.Write(evidence.Measured);
                        writer.Write(evidence.Outings); writer.Write(evidence.LargestOuting);
                        if (format == 4)
                        {
                            var adaptive = evidence.Recent;
                            writer.Write(adaptive.Mean); writer.Write(adaptive.Moment); writer.Write(adaptive.WeightSquares);
                            writer.Write(adaptive.OutingSquares); writer.Write(adaptive.Age); writer.Write(adaptive.Samples);
                            writer.Write(i == 1 ? reservedAdaptiveByte : (byte)0);
                        }
                    }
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
