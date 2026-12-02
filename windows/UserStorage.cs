using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Xml.Linq;

namespace SignalRoute
{
    internal static class UserStorage
    {
        private static readonly string local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        internal static string Root { get { return SpecialDirectory("WARWADDLER_DATA_DIR") ?? Path.Combine(local, AppIdentity.Name); } }
        internal static string LegacyRoot
        {
            get
            {
                return SpecialDirectory("WARWADDLER_LEGACY_DATA_DIR") ??
                    (SpecialDirectory("WARWADDLER_DATA_DIR") == null ? Path.Combine(local, "SignalRoute") : null);
            }
        }
        internal static string Recordings { get { return Path.Combine(Root, "Recordings"); } }
        internal static string Intelligence { get { return Path.Combine(Root, "Intelligence"); } }
        internal static string TileCache { get { return Path.Combine(Root, "MapCache"); } }
        internal static string LegacyTiles { get { return LegacyRoot == null ? null : Path.Combine(LegacyRoot, "TileCache"); } }
        internal static string Logs { get { return Path.Combine(Root, "Logs"); } }

        private static string SpecialDirectory(string variable)
        {
            string path = Environment.GetEnvironmentVariable(variable);
            return !String.IsNullOrWhiteSpace(path) && Path.IsPathRooted(path) ? Path.GetFullPath(path) : null;
        }

        internal static bool IsFileError(Exception error)
        {
            return error is IOException || error is UnauthorizedAccessException || error is System.Security.SecurityException;
        }

        internal static void Log(string area, string message)
        {
            try
            {
                Directory.CreateDirectory(Logs);
                File.AppendAllText(Path.Combine(Logs, "WarWaddler.log"), DateTime.UtcNow.ToString("o", CultureInfo.InvariantCulture) +
                    " " + area + " " + message + Environment.NewLine);
            }
            catch (Exception error) { if (!IsFileError(error)) throw; }
        }

        internal static void MigrateRecordings()
        {
            string legacy = LegacyRoot;
            if (legacy == null) return;
            string previous = Path.Combine(legacy, "Recordings");
            if (!Directory.Exists(previous) || String.Equals(previous, Recordings, StringComparison.OrdinalIgnoreCase)) return;
            try
            {
                string[] sources = Directory.GetFiles(previous, "*.csv");
                if (sources.Length == 0) return;
                Directory.CreateDirectory(Recordings);
                var known = new HashSet<string>(StringComparer.Ordinal);
                var lengths = new HashSet<long>(sources.Select(path => new FileInfo(path).Length));
                foreach (string copy in Directory.EnumerateFiles(Recordings, "*.csv"))
                {
                    if (!lengths.Contains(new FileInfo(copy).Length)) continue;
                    try { using (var file = File.OpenRead(copy)) known.Add(Digest(file)); }
                    catch (Exception error) { if (!IsFileError(error)) throw; Log("migration", "Skipped unreadable destination file."); }
                }
                int copied = 0;
                foreach (string source in sources)
                {
                    try
                    {
                        using (var input = File.Open(source, FileMode.Open, FileAccess.Read, FileShare.Read))
                        {
                            using (var reader = new StreamReader(input, System.Text.Encoding.UTF8, true, 1024, true))
                                if (!Survey.IsRecordingHeader(reader.ReadLine())) continue;
                            input.Position = 0;
                            string hash = Digest(input);
                            if (!known.Add(hash)) continue;
                            input.Position = 0;
                            ArchiveRecording(input, source, hash);
                            ++copied;
                        }
                    }
                    catch (Exception error) { if (!IsFileError(error)) throw; Log("migration", "A legacy recording could not be copied. The original is available."); }
                }
                if (copied > 0) Log("migration", "Copied " + copied.ToString(CultureInfo.InvariantCulture) + " legacy recordings.");
            }
            catch (Exception error) { if (!IsFileError(error)) throw; Log("migration", "Legacy recording migration could not be completed."); }
        }

        private static void ArchiveRecording(Stream input, string source, string hash)
        {
            string temporary = Path.Combine(Recordings, ".migration-" + Guid.NewGuid().ToString("N") + ".tmp");
            try
            {
                using (var copy = File.Open(temporary, FileMode.CreateNew)) input.CopyTo(copy);
                File.SetLastWriteTimeUtc(temporary, File.GetLastWriteTimeUtc(source));
                string baseName = Path.GetFileNameWithoutExtension(source);
                for (int suffix = 1; ; ++suffix)
                {
                    string name = suffix == 1 ? baseName : baseName + "-" + suffix.ToString(CultureInfo.InvariantCulture);
                    string destination = Path.Combine(Recordings, name + ".CSV");
                    try { File.Move(temporary, destination); return; }
                    catch (IOException)
                    {
                        if (!File.Exists(destination)) throw;
                        using (var existing = File.OpenRead(destination))
                            if (existing.Length == input.Length && Digest(existing) == hash) return;
                    }
                }
            }
            finally { if (File.Exists(temporary)) File.Delete(temporary); }
        }

        private static string Digest(Stream input)
        {
            using (var hash = SHA256.Create()) return Convert.ToBase64String(hash.ComputeHash(input));
        }
    }

    internal sealed class ViewerSettings
    {
        internal bool Basemap = true;
        internal bool GpsOnly;
        internal bool StartInAtlas = true, AtlasBasemap = true, AtlasCells;
        internal AtlasMode AtlasLayer;
        internal HeatmapMode AtlasHeatmap;
        internal bool AtlasDots = true;
        internal AtlasPosition? AtlasViewport;
        internal bool AtlasBluetooth;
        internal uint InterpolationSeconds = Survey.DefaultInterpolationSeconds;
        private static string FilePath { get { return Path.Combine(UserStorage.Root, "Settings.xml"); } }

        internal static ViewerSettings Load()
        {
            var result = new ViewerSettings();
            if (!File.Exists(FilePath)) return result;
            try
            {
                var root = XElement.Load(FilePath);
                bool flag;
                if (Boolean.TryParse((string)root.Attribute("startInAtlas"), out flag)) result.StartInAtlas = flag;
                if (Boolean.TryParse((string)root.Attribute("atlasBasemap"), out flag)) result.AtlasBasemap = flag;
                if (Boolean.TryParse((string)root.Attribute("atlasCells"), out flag)) result.AtlasCells = flag;
                if (Boolean.TryParse((string)root.Attribute("atlasBluetooth"), out flag)) result.AtlasBluetooth = flag;
                if (Boolean.TryParse((string)root.Attribute("atlasDots"), out flag)) result.AtlasDots = flag;
                HeatmapMode heat;
                if (Enum.TryParse((string)root.Attribute("atlasHeatmap"), out heat) && Enum.IsDefined(typeof(HeatmapMode), heat))
                    result.AtlasHeatmap = heat;
                AtlasMode mode;
                if (Enum.TryParse((string)root.Attribute("atlasLayer"), out mode) && Enum.IsDefined(typeof(AtlasMode), mode))
                    result.AtlasLayer = mode;
                var viewport = root.Element("atlasViewport");
                double x, y, zoom;
                if (viewport != null &&
                    Double.TryParse((string)viewport.Attribute("x"), NumberStyles.Float, CultureInfo.InvariantCulture, out x) &&
                    Double.TryParse((string)viewport.Attribute("y"), NumberStyles.Float, CultureInfo.InvariantCulture, out y) &&
                    Double.TryParse((string)viewport.Attribute("zoom"), NumberStyles.Float, CultureInfo.InvariantCulture, out zoom))
                {
                    var position = new AtlasPosition(x, y, zoom);
                    if (position.Valid) result.AtlasViewport = position;
                }
                uint seconds;
                if (Boolean.TryParse((string)root.Attribute("basemap"), out flag)) result.Basemap = flag;
                if (Boolean.TryParse((string)root.Attribute("gpsOnly"), out flag)) result.GpsOnly = flag;
                if (UInt32.TryParse((string)root.Attribute("gpsGapSeconds"), out seconds) && seconds <= UInt32.MaxValue / 1000)
                    result.InterpolationSeconds = seconds;
            }
            catch (Exception error)
            {
                if (!UserStorage.IsFileError(error) && !(error is System.Xml.XmlException)) throw;
                UserStorage.Log("settings", "Could not read viewer preferences.");
            }
            return result;
        }

        internal void Save()
        {
            string path = FilePath;
            string temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                Directory.CreateDirectory(UserStorage.Root);
                new XElement("viewer", new XAttribute("basemap", Basemap), new XAttribute("gpsOnly", GpsOnly),
                    new XAttribute("gpsGapSeconds", InterpolationSeconds),
                    new XAttribute("startInAtlas", StartInAtlas), new XAttribute("atlasBasemap", AtlasBasemap),
                    new XAttribute("atlasCells", AtlasCells), new XAttribute("atlasBluetooth", AtlasBluetooth),
                    new XAttribute("atlasLayer", AtlasLayer), new XAttribute("atlasHeatmap", AtlasHeatmap),
                    new XAttribute("atlasDots", AtlasDots), AtlasViewport.HasValue ?
                        new XElement("atlasViewport", new XAttribute("x", AtlasViewport.Value.X),
                            new XAttribute("y", AtlasViewport.Value.Y), new XAttribute("zoom", AtlasViewport.Value.Zoom)) : null)
                    .Save(temporary);
                if (File.Exists(path)) File.Replace(temporary, path, null);
                else File.Move(temporary, path);
            }
            catch (Exception error)
            {
                if (!UserStorage.IsFileError(error)) throw;
                UserStorage.Log("settings", "Could not save viewer preferences.");
            }
            finally
            {
                try { File.Delete(temporary); }
                catch (Exception error) { if (!UserStorage.IsFileError(error)) throw; }
            }
        }
    }
}
