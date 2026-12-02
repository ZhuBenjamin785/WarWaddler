using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Threading;

namespace SignalRoute
{
    internal struct AtlasEvidence
    {
        internal long Covered, New, Visits, Observations, Verified, Estimated, Recent, ExposureOutings;
        internal long WifiScans, WifiHits, WifiSquares, BleScans, BleHits, BleSquares;

        internal long Scans(bool wifi) { return wifi ? WifiScans : BleScans; }
        internal double Mean(bool wifi)
        {
            return Scans(wifi) == 0 ? 0 : (wifi ? WifiHits : BleHits) / (double)Scans(wifi);
        }

        internal double Deviation(bool wifi)
        {
            long n = Scans(wifi);
            double mean = Mean(wifi);
            return n < 2 ? 0 : Math.Sqrt(Math.Max(0,
                ((wifi ? WifiSquares : BleSquares) - n * mean * mean) / (n - 1)));
        }

        internal void Add(AtlasEvidence other)
        {
            Covered += other.Covered;
            New += other.New;
            Observations += other.Observations;
            Verified += other.Verified;
            Estimated += other.Estimated;
            Recent = Math.Max(Recent, other.Recent);
            WifiScans += other.WifiScans; WifiHits += other.WifiHits; WifiSquares += other.WifiSquares;
            BleScans += other.BleScans; BleHits += other.BleHits; BleSquares += other.BleSquares;
        }
    }

    internal sealed class AtlasOuting
    {
        internal readonly string Id, Name;
        internal readonly long Recorded, Exposure;
        internal AtlasOuting(string id, string name, long recorded, long exposure)
        {
            Id = id; Name = name; Recorded = recorded; Exposure = exposure;
        }

        public override string ToString()
        {
            string date = Recorded == 0 ? "Date unknown" :
                DateTimeOffset.FromUnixTimeSeconds(Recorded).ToLocalTime().ToString("yyyy-MM-dd HH:mm");
            return date + "  ·  " + Name + (Exposure == 0 ? "  ·  No comparable scans" : "");
        }
    }

    internal sealed class AtlasView
    {
        internal readonly int Level;
        internal readonly Dictionary<AtlasCell, AtlasEvidence> Cells = new Dictionary<AtlasCell, AtlasEvidence>();
        internal AtlasView(int level) { Level = level; }
    }

    internal sealed partial class AtlasStore
    {
        internal const int MinimumScans = 3;
        private readonly string database, archive;
        private const string Columns = "covered,fresh,visits,observations,verified,estimated,recent,exposure_outings," +
            "wifi_scans,wifi_hits,wifi_squares,ble_scans,ble_hits,ble_squares";
        private static readonly string Upsert = "INSERT INTO cells(scope,level,y,x," + Columns +
            ") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT(scope,level,y,x) DO UPDATE SET " +
            String.Join(",", Columns.Split(',').Select(column => column == "recent"
                ? "recent=max(cells.recent,excluded.recent)"
                : column + "=cells." + column + "+excluded." + column));

        internal AtlasStore(string directory)
        {
            Directory.CreateDirectory(directory);
            database = Path.Combine(directory, "Atlas.sqlite3");
            archive = Path.Combine(directory, "Originals");
            Directory.CreateDirectory(archive);
            using (var db = Open())
            {
                db.Execute("PRAGMA journal_mode=WAL;" +
                    "CREATE TABLE IF NOT EXISTS outings(id TEXT PRIMARY KEY,name TEXT NOT NULL,recorded INTEGER NOT NULL," +
                    "wifi_ble_scans INTEGER NOT NULL);" +
                    "CREATE TABLE IF NOT EXISTS sources(path TEXT PRIMARY KEY COLLATE NOCASE,bytes INTEGER NOT NULL," +
                    "modified INTEGER NOT NULL,id TEXT NOT NULL);" +
                    "CREATE TABLE IF NOT EXISTS cells(scope TEXT NOT NULL,level INTEGER NOT NULL,y INTEGER NOT NULL,x INTEGER NOT NULL," +
                    String.Join(",", Columns.Split(',').Select(column => column + " INTEGER NOT NULL")) +
                    ",PRIMARY KEY(scope,level,y,x)) WITHOUT ROWID;" + RouteSchema + LifetimeSchema + ScanSchema);
            }
        }

        private AtlasSqlite Open() { return new AtlasSqlite(database); }
        internal string Original(AtlasOuting outing) { return ArchivePath(outing.Id); }
        private string ArchivePath(string id) { return Path.Combine(archive, id + ".csv"); }

        internal bool Import(string path, CancellationToken token)
        {
            token.ThrowIfCancellationRequested();
            var info = new FileInfo(path);
            long bytes = info.Length, modified = info.LastWriteTimeUtc.Ticks;
            if (KnownSource(info.FullName, bytes, modified)) return false;
            string temporary = Path.Combine(archive, Guid.NewGuid().ToString("N") + ".part");
            try
            {
                string id = ArchiveInput(info.FullName, temporary, token);
                using (var db = Open())
                {
                    if (Exists(db, id))
                    {
                        SaveSource(db, info.FullName, bytes, modified, id);
                        return false;
                    }
                }

                var finest = new Dictionary<AtlasCell, AtlasEvidence>();
                var exposures = new Dictionary<ulong, Scan>();
                Survey survey = ReadOriginal(temporary, exposures, token);
                long recorded = survey.StartUtc.HasValue ? Math.Max(0, survey.StartUtc.Value.ToUnixTimeSeconds()) : 0;
                if (recorded > DateTimeOffset.UtcNow.AddDays(1).ToUnixTimeSeconds()) recorded = 0;
                var verifiedTimes = new HashSet<uint>();
                foreach (var sample in survey.MappedSamples)
                {
                    token.ThrowIfCancellationRequested();
                    AtlasCell cell;
                    if (!AtlasGeography.TryCell(sample.Position, out cell)) continue;
                    AtlasEvidence data;
                    finest.TryGetValue(cell, out data);
                    data.Covered = 1;
                    data.Observations += sample.ObservationCount;
                    if (sample.Quality == GpsQuality.Verified)
                    {
                        ++data.Verified;
                        verifiedTimes.Add(sample.Elapsed);
                    }
                    else ++data.Estimated;
                    if (recorded > 0) data.Recent = Math.Max(data.Recent, recorded + sample.Elapsed / 1000);
                    finest[cell] = data;
                }

                foreach (var scan in exposures.Values)
                {
                    token.ThrowIfCancellationRequested();
                    AtlasEvidence data;
                    finest.TryGetValue(scan.Cell, out data);
                    data.Covered = 1;
                    if (verifiedTimes.Add(scan.Elapsed)) ++data.Verified;
                    if (recorded > 0) data.Recent = Math.Max(data.Recent, recorded + scan.Elapsed / 1000);
                    if (scan.Wifi) { ++data.WifiScans; data.WifiHits += scan.Hits; data.WifiSquares += scan.Hits * scan.Hits; }
                    else { ++data.BleScans; data.BleHits += scan.Hits; data.BleSquares += scan.Hits * scan.Hits; }
                    finest[scan.Cell] = data;
                }
                using (var db = Open())
                {
                    db.Execute("BEGIN IMMEDIATE");
                    try
                    {
                        bool added = !Exists(db, id);
                        if (added)
                        {
                            string original = ArchivePath(id);
                            if (!File.Exists(original)) File.Move(temporary, original);
                            Index(db, id, finest, token);
                            SaveRoutes(db, id, () => AtlasRoute.Read(survey, token), token);
                            SaveLifetime(db, id, survey);
                            SaveScanSpots(db, id, survey, exposures, token);
                            using (var insert = db.Prepare("INSERT INTO outings VALUES(?,?,?,?)"))
                            {
                                insert.Set(1, id); insert.Set(2, info.Name); insert.Set(3, recorded);
                                insert.Set(4, finest.Values.Sum(cell => cell.WifiScans + cell.BleScans));
                                insert.Run();
                            }
                        }
                        SaveSource(db, info.FullName, bytes, modified, id);
                        db.Execute("COMMIT");
                        return added;
                    }
                    catch { db.Execute("ROLLBACK"); throw; }
                }
            }
            finally { if (File.Exists(temporary)) File.Delete(temporary); }
        }

        private static string ArchiveInput(string path, string temporary, CancellationToken token)
        {
            using (var input = File.Open(path, FileMode.Open, FileAccess.Read, FileShare.Read))
            using (var output = File.Open(temporary, FileMode.CreateNew, FileAccess.Write))
            using (var hash = SHA256.Create())
            {
                byte[] buffer = new byte[65536];
                int count;
                while ((count = input.Read(buffer, 0, buffer.Length)) > 0)
                {
                    token.ThrowIfCancellationRequested();
                    hash.TransformBlock(buffer, 0, count, null, 0);
                    output.Write(buffer, 0, count);
                }
                hash.TransformFinalBlock(new byte[0], 0, 0);
                output.Flush(true);
                return BitConverter.ToString(hash.Hash).Replace("-", "").ToLowerInvariant();
            }
        }

        private bool KnownSource(string path, long bytes, long modified)
        {
            using (var db = Open())
            using (var query = db.Prepare("SELECT bytes,modified FROM sources WHERE path=?"))
            {
                query.Set(1, path);
                return query.Read() && query.Number(0) == bytes && query.Number(1) == modified;
            }
        }

        private static void SaveSource(AtlasSqlite db, string path, long bytes, long modified, string id)
        {
            using (var insert = db.Prepare("INSERT OR REPLACE INTO sources VALUES(?,?,?,?)"))
            {
                insert.Set(1, path); insert.Set(2, bytes);
                insert.Set(3, modified); insert.Set(4, id);
                insert.Run();
            }
        }

        private static bool Exists(AtlasSqlite db, string id)
        {
            using (var query = db.Prepare("SELECT 1 FROM outings WHERE id=?"))
            {
                query.Set(1, id);
                return query.Read();
            }
        }

        private struct Scan
        {
            internal bool Wifi;
            internal int Hits;
            internal uint Elapsed;
            internal AtlasCell Cell;
            internal Coordinates Position;
        }

        private static void ReadExposure(string line, Dictionary<ulong, Scan> scans)
        {
            if (!line.StartsWith(Survey.AtlasScanTag, StringComparison.Ordinal)) return;
            var fields = line.Substring(Survey.AtlasScanTag.Length).Split(',');
            uint elapsed;
            int hits;
            Coordinates point;
            AtlasCell cell;
            bool wifi = fields.Length == 5 && fields[3] == "wifi";
            if (fields.Length != 5 || (!wifi && fields[3] != "ble") ||
                !UInt32.TryParse(fields[0], NumberStyles.None, CultureInfo.InvariantCulture, out elapsed) ||
                !Coordinates.TryParse(fields[1], fields[2], out point) || !AtlasGeography.TryCell(point, out cell) ||
                !Int32.TryParse(fields[4], NumberStyles.None, CultureInfo.InvariantCulture, out hits) ||
                hits < 0 || hits > (wifi ? 256 : 128)) return;
            ulong key = ((ulong)elapsed << 1) | (wifi ? 1UL : 0UL);
            if (!scans.ContainsKey(key)) scans.Add(key, new Scan { Wifi = wifi, Hits = hits, Elapsed = elapsed,
                Cell = cell, Position = point });
        }

        private static void Index(AtlasSqlite db, string id, Dictionary<AtlasCell, AtlasEvidence> cells,
            CancellationToken token)
        {
            using (var exists = db.Prepare("SELECT 1 FROM cells WHERE scope='' AND level=? AND y=? AND x=?"))
            using (var upsert = db.Prepare(Upsert))
            {
                for (int level = AtlasGeography.Finest; level >= 0 && cells.Count != 0; --level)
                {
                    var parents = new Dictionary<AtlasCell, AtlasEvidence>();
                    foreach (var entry in cells)
                    {
                        token.ThrowIfCancellationRequested();
                        AtlasCell cell = entry.Key;
                        AtlasEvidence data = entry.Value;
                        if (level == AtlasGeography.Finest)
                        {
                            exists.Set(1, level); exists.Set(2, cell.Y); exists.Set(3, cell.X);
                            data.New = exists.Read() ? 0 : 1;
                            exists.Reset();
                        }
                        data.Visits = 1;
                        data.ExposureOutings = data.WifiScans + data.BleScans == 0 ? 0 : 1;
                        WriteCell(upsert, id, level, cell, data);
                        AtlasEvidence total = data;
                        total.Covered = data.New;
                        WriteCell(upsert, "", level, cell, total);
                        if (level == 0) continue;
                        AtlasEvidence parent;
                        parents.TryGetValue(cell.Parent, out parent);
                        parent.Add(data);
                        parents[cell.Parent] = parent;
                    }
                    cells = parents;
                }
            }
        }

        private static void WriteCell(AtlasSqlite.Statement insert, string scope, int level, AtlasCell cell, AtlasEvidence data)
        {
            insert.Set(1, scope); insert.Set(2, level); insert.Set(3, cell.Y); insert.Set(4, cell.X);
            insert.Set(5, data.Covered); insert.Set(6, data.New); insert.Set(7, data.Visits);
            insert.Set(8, data.Observations); insert.Set(9, data.Verified); insert.Set(10, data.Estimated);
            insert.Set(11, data.Recent); insert.Set(12, data.ExposureOutings);
            insert.Set(13, data.WifiScans); insert.Set(14, data.WifiHits); insert.Set(15, data.WifiSquares);
            insert.Set(16, data.BleScans); insert.Set(17, data.BleHits); insert.Set(18, data.BleSquares);
            insert.Run();
        }

        private static AtlasEvidence Evidence(AtlasSqlite.Statement row, int offset)
        {
            return new AtlasEvidence
            {
                Covered = row.Number(offset), New = row.Number(offset + 1), Visits = row.Number(offset + 2),
                Observations = row.Number(offset + 3), Verified = row.Number(offset + 4), Estimated = row.Number(offset + 5),
                Recent = row.Number(offset + 6), ExposureOutings = row.Number(offset + 7),
                WifiScans = row.Number(offset + 8), WifiHits = row.Number(offset + 9), WifiSquares = row.Number(offset + 10),
                BleScans = row.Number(offset + 11), BleHits = row.Number(offset + 12), BleSquares = row.Number(offset + 13)
            };
        }

        internal string SourceOuting(string path)
        {
            using (var db = Open())
            using (var get = db.Prepare("SELECT id FROM sources WHERE path=?"))
            {
                get.Set(1, Path.GetFullPath(path));
                return get.Read() ? get.Text(0) : null;
            }
        }

        internal List<AtlasOuting> Outings()
        {
            var outings = new List<AtlasOuting>();
            using (var db = Open())
            using (var query = db.Prepare("SELECT id,name,recorded,wifi_ble_scans FROM outings ORDER BY recorded DESC,rowid DESC"))
                while (query.Read())
                    outings.Add(new AtlasOuting(query.Text(0), query.Text(1), query.Number(2), query.Number(3)));
            return outings;
        }

        internal AtlasEvidence Summary(string scope)
        {
            using (var db = Open())
            using (var query = db.Prepare("SELECT " + Columns + " FROM cells WHERE scope=? AND level=0"))
            {
                query.Set(1, scope);
                return query.Read() ? Evidence(query, 0) : default(AtlasEvidence);
            }
        }

        internal AtlasExtent? Extent(string scope)
        {
            int size = 1 << AtlasGeography.Finest, half = size / 2;
            string shifted = "((x+" + half + ")%" + size + ")";
            using (var db = Open())
            using (var query = db.Prepare("SELECT count(*),min(x),max(x),min(y),max(y),min(" + shifted + "),max(" +
                shifted + ") FROM cells WHERE scope=? AND level=?"))
            {
                query.Set(1, scope); query.Set(2, AtlasGeography.Finest);
                if (!query.Read() || query.Number(0) == 0) return null;
                int left = (int)query.Number(1), right = (int)query.Number(2);
                if (query.Number(6) - query.Number(5) < right - left)
                {
                    left = (int)query.Number(5) + half;
                    right = (int)query.Number(6) + half;
                }
                return new AtlasExtent(AtlasGeography.Corner(left, (int)query.Number(3), AtlasGeography.Finest),
                    AtlasGeography.Corner(right + 1, (int)query.Number(4) + 1, AtlasGeography.Finest));
            }
        }

        internal AtlasView Query(string scope, AtlasViewport viewport, CancellationToken token)
        {
            int level = AtlasGeography.ViewLevel(viewport);
            int[] bounds = AtlasGeography.ViewBounds(viewport, level);
            while (level > 0 && AtlasGeography.BoundSize(bounds) > 6000)
                bounds = AtlasGeography.ViewBounds(viewport, --level);
            var result = new AtlasView(level);
            // A separate indexed seek per y keeps both dimensions constrained even in a dense Atlas.
            using (var db = Open())
            using (var query = db.Prepare("SELECT x," + Columns + " FROM cells WHERE scope=? AND level=? AND y=? AND x BETWEEN ? AND ?"))
                for (int y = bounds[0]; y <= bounds[1]; ++y)
                    for (int range = 2; range < bounds.Length; range += 2)
                    {
                        token.ThrowIfCancellationRequested();
                        query.Set(1, scope); query.Set(2, level); query.Set(3, y);
                        query.Set(4, bounds[range]); query.Set(5, bounds[range + 1]);
                        while (query.Read())
                            result.Cells[new AtlasCell((int)query.Number(0), y)] = Evidence(query, 1);
                        query.Reset();
                    }
            return result;
        }

        private static Survey ReadOriginal(string path, Dictionary<ulong, Scan> exposures, CancellationToken token)
        {
            using (var input = new RecordingReader(path, line => ReadExposure(line, exposures)))
            {
                if (!Survey.IsRecordingHeader(input.PeekHeader()))
                    throw new InvalidDataException("Atlas requires a WarWaddler recording CSV.");
                return Survey.Load(input, token);
            }
        }

        // Keep metadata parsing local to Atlas. The normal outing parser remains unchanged.
        private sealed class RecordingReader : StreamReader
        {
            private readonly Action<string> metadata;
            private string header;
            internal RecordingReader(string path, Action<string> metadata) : base(path) { this.metadata = metadata; }
            internal string PeekHeader() { return header = base.ReadLine(); }

            public override string ReadLine()
            {
                if (header != null)
                {
                    string first = header;
                    header = null;
                    return first;
                }
                string line = base.ReadLine();
                if (line != null && line.Length != 0 && line[0] == '#') metadata(line);
                return line;
            }
        }
    }
}

