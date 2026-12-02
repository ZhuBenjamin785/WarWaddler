using System;
using System.Collections.Generic;
using System.Threading;
using System.Windows;

namespace SignalRoute
{
    internal struct AtlasScanSpot
    {
        internal Point Position;
        internal long Verified, Estimated, Wifi, Ble, Cell;
        internal int Mask, WifiRssi, BleRssi, CellRssi;

        internal long Count(RadioType radio)
        {
            switch (radio)
            {
                case RadioType.Wifi: return Wifi;
                case RadioType.Bluetooth: return Ble;
                case RadioType.Cellular: return Cell;
                default: return Wifi + Ble + Cell;
            }
        }

        internal int Strongest(RadioType radio)
        {
            switch (radio)
            {
                case RadioType.Wifi: return WifiRssi;
                case RadioType.Bluetooth: return BleRssi;
                case RadioType.Cellular: return CellRssi;
                default: return Math.Max(WifiRssi, Math.Max(BleRssi, CellRssi));
            }
        }

        internal bool HasRadio(RadioType radio) { return radio == RadioType.All || (Mask & (1 << (int)radio)) != 0; }

        internal void Observe(Reading reading)
        {
            Mask |= 1 << (int)reading.Radio;
            switch (reading.Radio)
            {
                case RadioType.Wifi: ++Wifi; WifiRssi = Math.Max(WifiRssi, reading.Rssi); break;
                case RadioType.Bluetooth: ++Ble; BleRssi = Math.Max(BleRssi, reading.Rssi); break;
                case RadioType.Cellular: ++Cell; CellRssi = Math.Max(CellRssi, reading.Rssi); break;
            }
        }

        internal void Merge(AtlasScanSpot other)
        {
            if (Mask == 0 || (Verified == 0 && other.Verified != 0)) Position = other.Position;
            Mask |= other.Mask;
            Verified += other.Verified; Estimated += other.Estimated;
            Wifi += other.Wifi; Ble += other.Ble; Cell += other.Cell;
            WifiRssi = Math.Max(WifiRssi, other.WifiRssi);
            BleRssi = Math.Max(BleRssi, other.BleRssi);
            CellRssi = Math.Max(CellRssi, other.CellRssi);
        }

        internal static AtlasScanSpot At(Coordinates position, GpsQuality quality)
        {
            Point point = SurveyMap.World(position.Latitude, position.Longitude);
            point.X -= Math.Floor(point.X);
            return new AtlasScanSpot { Position = point, WifiRssi = -200, BleRssi = -200, CellRssi = -200,
                Verified = quality == GpsQuality.Verified ? 1 : 0, Estimated = quality == GpsQuality.Estimated ? 1 : 0 };
        }
    }

    internal sealed partial class AtlasStore
    {
        private static readonly int[] ScanLevels = { 6, 9, 12, 15, 18, 21, 24 };
        private const string ScanSchema =
            "CREATE TABLE IF NOT EXISTS scan_indexed(outing TEXT PRIMARY KEY) WITHOUT ROWID;" +
            "CREATE TABLE IF NOT EXISTS scan_bins(scope TEXT NOT NULL,level INTEGER NOT NULL,y INTEGER NOT NULL,x INTEGER NOT NULL," +
            "lon INTEGER NOT NULL,lat INTEGER NOT NULL,verified INTEGER NOT NULL,estimated INTEGER NOT NULL,mask INTEGER NOT NULL," +
            "wifi INTEGER NOT NULL,ble INTEGER NOT NULL,cell INTEGER NOT NULL,wifi_peak INTEGER NOT NULL,ble_peak INTEGER NOT NULL," +
            "cell_peak INTEGER NOT NULL,PRIMARY KEY(scope,level,y,x)) WITHOUT ROWID;";
        internal const int ScanPeakReference = 256;

        private static void SaveScanSpots(AtlasSqlite db, string id, Survey survey,
            Dictionary<ulong, Scan> exposures, CancellationToken token)
        {
            using (var indexed = db.Prepare("SELECT 1 FROM scan_indexed WHERE outing=?"))
            {
                indexed.Set(1, id);
                if (indexed.Read()) return;
            }

            var exact = new Dictionary<Tuple<uint, Point>, AtlasScanSpot>();
            foreach (var sample in survey.MappedSamples)
            {
                token.ThrowIfCancellationRequested();
                if (sample.ObservationCount == 0 || Math.Abs(sample.Latitude) > AtlasGeography.MaxLatitude) continue;
                var spot = AtlasScanSpot.At(sample.Position, sample.Quality);
                foreach (var observation in sample.Observations) spot.Observe(observation.Value);
                var key = Tuple.Create(sample.Elapsed, spot.Position);
                AtlasScanSpot previous;
                if (exact.TryGetValue(key, out previous))
                {
                    spot.Merge(previous);
                    spot.Verified = spot.Verified > 0 ? 1 : 0;
                    spot.Estimated = spot.Verified == 0 ? 1 : 0;
                }
                exact[key] = spot;
            }
            foreach (var exposure in exposures.Values)
            {
                token.ThrowIfCancellationRequested();
                AtlasScanSpot spot = AtlasScanSpot.At(exposure.Position, GpsQuality.Verified);
                var key = Tuple.Create(exposure.Elapsed, spot.Position);
                AtlasScanSpot previous;
                if (exact.TryGetValue(key, out previous))
                {
                    spot = previous;
                    spot.Verified = 1;
                    spot.Estimated = 0;
                }
                spot.Mask |= 1 << (int)(exposure.Wifi ? RadioType.Wifi : RadioType.Bluetooth);
                exact[key] = spot;
            }

            var bins = new Dictionary<AtlasCell, AtlasScanSpot>();
            int size = 1 << ScanLevels[ScanLevels.Length - 1];
            foreach (var spot in exact.Values)
                AddScan(bins, new AtlasCell(Tile(spot.Position.X, size), Tile(spot.Position.Y, size)), spot);

            const string sql = "INSERT INTO scan_bins VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?) " +
                "ON CONFLICT(scope,level,y,x) DO UPDATE SET " +
                "lon=case when scan_bins.verified=0 and excluded.verified>0 then excluded.lon else scan_bins.lon end," +
                "lat=case when scan_bins.verified=0 and excluded.verified>0 then excluded.lat else scan_bins.lat end," +
                "verified=scan_bins.verified+excluded.verified,estimated=scan_bins.estimated+excluded.estimated," +
                "mask=scan_bins.mask|excluded.mask,wifi=scan_bins.wifi+excluded.wifi,ble=scan_bins.ble+excluded.ble," +
                "cell=scan_bins.cell+excluded.cell,wifi_peak=max(scan_bins.wifi_peak,excluded.wifi_peak)," +
                "ble_peak=max(scan_bins.ble_peak,excluded.ble_peak),cell_peak=max(scan_bins.cell_peak,excluded.cell_peak)";
            using (var put = db.Prepare(sql))
                for (int level = ScanLevels.Length - 1; level >= 0 && bins.Count > 0; --level)
                {
                    var parents = new Dictionary<AtlasCell, AtlasScanSpot>();
                    foreach (var bin in bins)
                    {
                        token.ThrowIfCancellationRequested();
                        WriteScan(put, id, level, bin.Key, bin.Value);
                        WriteScan(put, "", level, bin.Key, bin.Value);
                        if (level == 0) continue;
                        int shift = ScanLevels[level] - ScanLevels[level - 1];
                        AddScan(parents, new AtlasCell(bin.Key.X >> shift, bin.Key.Y >> shift), bin.Value);
                    }
                    bins = parents;
                }
            using (var mark = db.Prepare("INSERT INTO scan_indexed VALUES(?)"))
            {
                mark.Set(1, id);
                mark.Run();
            }
        }

        private static void AddScan<T>(Dictionary<T, AtlasScanSpot> data, T key, AtlasScanSpot spot)
        {
            AtlasScanSpot previous;
            if (data.TryGetValue(key, out previous)) { previous.Merge(spot); data[key] = previous; }
            else data[key] = spot;
        }

        private static int Tile(double normalized, int size) { return Math.Min(size - 1, Math.Max(0, (int)Math.Floor(normalized * size))); }

        private static void WriteScan(AtlasSqlite.Statement put, string scope, int level, AtlasCell cell, AtlasScanSpot scan)
        {
            put.Set(1, scope); put.Set(2, level); put.Set(3, cell.Y); put.Set(4, cell.X);
            put.Set(5, (long)Math.Round(scan.Position.X * AtlasRoute.Precision));
            put.Set(6, (long)Math.Round(scan.Position.Y * AtlasRoute.Precision));
            put.Set(7, scan.Verified); put.Set(8, scan.Estimated); put.Set(9, scan.Mask);
            put.Set(10, scan.Wifi); put.Set(11, scan.Ble); put.Set(12, scan.Cell);
            put.Set(13, scan.WifiRssi); put.Set(14, scan.BleRssi); put.Set(15, scan.CellRssi);
            put.Run();
        }

        internal List<AtlasScanSpot> ScanSpots(string scope, AtlasViewport view, CancellationToken token)
        {
            int level = Math.Max(0, Array.FindLastIndex(ScanLevels, bits => (1 << bits) <= view.Scale / 5));
            using (var db = Open())
            using (var query = db.Prepare("SELECT lon,lat,verified,estimated,mask,wifi,ble,cell,wifi_peak,ble_peak,cell_peak " +
                "FROM scan_bins WHERE scope=? AND level=? AND y=? AND x BETWEEN ? AND ?"))
                for (; level >= 0; --level)
                {
                    var spots = ReadSpots(query, scope, level, view, token);
                    if (spots != null) return spots;
                }
            return new List<AtlasScanSpot>();
        }

        private static List<AtlasScanSpot> ReadSpots(AtlasSqlite.Statement query, string scope, int level,
            AtlasViewport view, CancellationToken token)
        {
            const int maxSpots = 6000;
            int size = 1 << ScanLevels[level];
            double halfWidth = (view.Width / 2 + 40) / view.Scale, halfHeight = (view.Height / 2 + 40) / view.Scale;
            int top = Tile(view.Y - halfHeight, size), bottom = Tile(view.Y + halfHeight, size);
            double x = view.X - Math.Floor(view.X);
            int left = (int)Math.Floor((x - halfWidth) * size), right = (int)Math.Floor((x + halfWidth) * size);
            int span = right - left + 1, first = (left % size + size) % size;
            int[] ranges = span >= size ? new[] { 0, size - 1 } :
                first + span > size ? new[] { first, size - 1, 0, first + span - size - 1 } :
                new[] { first, first + span - 1 };

            // Bound both the result size and the number of index seeks on large/high-DPI windows.
            if (level > 0 && (long)span * (bottom - top + 1) > 50000) return null;
            var spots = new List<AtlasScanSpot>();
            for (int y = top; y <= bottom; ++y)
                for (int range = 0; range < ranges.Length; range += 2)
                {
                    token.ThrowIfCancellationRequested();
                    query.Set(1, scope); query.Set(2, level); query.Set(3, y);
                    query.Set(4, ranges[range]); query.Set(5, ranges[range + 1]);
                    while (query.Read())
                    {
                        if (spots.Count == maxSpots) { query.Reset(); return null; }
                        spots.Add(new AtlasScanSpot { Position = ToPoint(query, 0), Verified = query.Number(2),
                            Estimated = query.Number(3), Mask = (int)query.Number(4), Wifi = query.Number(5),
                            Ble = query.Number(6), Cell = query.Number(7), WifiRssi = (int)query.Number(8),
                            BleRssi = (int)query.Number(9), CellRssi = (int)query.Number(10) });
                    }
                    query.Reset();
                }
            return spots;
        }
    }
}

