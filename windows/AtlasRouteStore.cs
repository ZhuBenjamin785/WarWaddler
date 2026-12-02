using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Windows;

namespace SignalRoute
{
    internal sealed partial class AtlasStore
    {
        private const string RouteSchema =
            "CREATE TABLE IF NOT EXISTS route_indexed(outing TEXT PRIMARY KEY) WITHOUT ROWID;" +
            "CREATE TABLE IF NOT EXISTS route_points(outing TEXT NOT NULL,seq INTEGER NOT NULL,elapsed INTEGER NOT NULL," +
            "latitude REAL NOT NULL,longitude REAL NOT NULL,quality INTEGER NOT NULL,break_before INTEGER NOT NULL," +
            "PRIMARY KEY(outing,seq)) WITHOUT ROWID;" +
            "CREATE TABLE IF NOT EXISTS route_strokes(scope TEXT NOT NULL,band INTEGER NOT NULL,y INTEGER NOT NULL," +
            "x INTEGER NOT NULL,kind INTEGER NOT NULL,ax INTEGER NOT NULL,ay INTEGER NOT NULL,bx INTEGER NOT NULL," +
            "by INTEGER NOT NULL,measure INTEGER NOT NULL,PRIMARY KEY(scope,band,y,x,kind)) WITHOUT ROWID;";

        internal int BackfillRoutes(CancellationToken token, IProgress<int> progress = null)
        {
            var pending = new List<string>();
            using (var db = Open())
            using (var query = db.Prepare("SELECT o.id FROM outings o LEFT JOIN route_indexed r ON o.id=r.outing " +
                "LEFT JOIN outing_signal_totals t ON o.id=t.outing LEFT JOIN scan_indexed s ON o.id=s.outing " +
                "WHERE r.outing IS NULL OR t.outing IS NULL OR s.outing IS NULL ORDER BY o.rowid"))
                while (query.Read()) pending.Add(query.Text(0));
            int unavailable = 0;
            for (int i = 0; i < pending.Count; ++i)
            {
                token.ThrowIfCancellationRequested();
                string id = pending[i], file = ArchivePath(id);
                try
                {
                    var exposures = new Dictionary<ulong, Scan>();
                    var survey = ReadOriginal(file, exposures, token);
                    using (var db = Open())
                    {
                        db.Execute("BEGIN IMMEDIATE");
                        try
                        {
                            SaveRoutes(db, id, () => AtlasRoute.Read(survey, token), token);
                            SaveLifetime(db, id, survey);
                            SaveScanSpots(db, id, survey, exposures, token);
                            db.Execute("COMMIT");
                        }
                        catch { db.Execute("ROLLBACK"); throw; }
                    }
                }
                catch (FileNotFoundException) { ++unavailable; }
                catch (UnauthorizedAccessException) { ++unavailable; }
                catch (InvalidDataException) { ++unavailable; }
                if (progress != null && (i % 10 == 0 || i + 1 == pending.Count)) progress.Report(i + 1);
            }
            return unavailable;
        }

        private static void SaveRoutes(AtlasSqlite db, string id, Func<List<AtlasRoutePoint>> read, CancellationToken token)
        {
            using (var known = db.Prepare("SELECT 1 FROM route_indexed WHERE outing=?"))
            {
                known.Set(1, id);
                if (known.Read()) return;
            }
            var route = read();
            using (var point = db.Prepare("INSERT INTO route_points VALUES(?,?,?,?,?,?,?)"))
                for (int i = 0; i < route.Count; ++i)
                {
                    token.ThrowIfCancellationRequested();
                    var mark = route[i];
                    point.Set(1, id); point.Set(2, i); point.Set(3, mark.Sample.Elapsed);
                    point.Set(4, mark.Sample.Latitude); point.Set(5, mark.Sample.Longitude);
                    point.Set(6, (int)mark.Sample.Quality); point.Set(7, mark.BreakBefore ? 1 : 0);
                    point.Run();
                }
            var fresh = new HashSet<AtlasCell>();
            using (var cells = db.Prepare("SELECT x,y FROM cells WHERE scope=? AND level=? AND fresh>0"))
            {
                cells.Set(1, id); cells.Set(2, AtlasGeography.Finest);
                while (cells.Read()) fresh.Add(new AtlasCell((int)cells.Number(0), (int)cells.Number(1)));
            }
            const string sql = "INSERT INTO route_strokes VALUES(?,?,?,?,?,?,?,?,?,?) " +
                "ON CONFLICT(scope,band,y,x,kind) DO UPDATE SET ax=excluded.ax,ay=excluded.ay,bx=excluded.bx," +
                "by=excluded.by,measure=excluded.measure WHERE excluded.measure>route_strokes.measure";
            using (var stroke = db.Prepare(sql))
                AtlasRoute.Build(route, fresh, (band, y, x, kind, line, isNew) =>
                {
                    WriteStroke(stroke, isNew ? "~" + id : id, band, y, x, kind, line);
                    if (!isNew) WriteStroke(stroke, "", band, y, x, kind, line);
                }, token);
            using (var mark = db.Prepare("INSERT INTO route_indexed VALUES(?)"))
            {
                mark.Set(1, id);
                mark.Run();
            }
        }

        private static void WriteStroke(AtlasSqlite.Statement put, string scope, int band, int y, int x, int kind, AtlasStroke line)
        {
            put.Set(1, scope); put.Set(2, band); put.Set(3, y); put.Set(4, x); put.Set(5, kind);
            put.Set(6, (long)Math.Round(line.A.X * AtlasRoute.Precision));
            put.Set(7, (long)Math.Round(line.A.Y * AtlasRoute.Precision));
            put.Set(8, (long)Math.Round(line.B.X * AtlasRoute.Precision));
            put.Set(9, (long)Math.Round(line.B.Y * AtlasRoute.Precision));
            put.Set(10, line.Measure);
            put.Run();
        }

        internal List<AtlasStroke> Routes(string scope, bool fresh, AtlasViewport view, CancellationToken token)
        {
            if (fresh && scope.Length == 0) return new List<AtlasStroke>();
            int band = Array.FindLastIndex(AtlasRoute.Levels, bits => Math.Pow(2, bits) <= view.Scale / 9);
            using (var db = Open())
            using (var query = db.Prepare("SELECT ax,ay,bx,by FROM route_strokes WHERE scope=? AND band=? AND y=? AND x BETWEEN ? AND ?"))
                for (band = Math.Max(0, band); band >= 0; --band)
                {
                    var result = ReadBand(query, fresh ? "~" + scope : scope, band, view, token);
                    if (result != null) return result;
                }
            return new List<AtlasStroke>();
        }

        private static List<AtlasStroke> ReadBand(AtlasSqlite.Statement query, string scope, int band,
            AtlasViewport view, CancellationToken token)
        {
            const int maximumStrokes = 20000;
            int size = 1 << AtlasRoute.Levels[band];
            int minY = Math.Max(0, (int)Math.Floor((view.Y - view.Height / (2 * view.Scale)) * size) - 1);
            int maxY = Math.Min(size - 1, (int)Math.Floor((view.Y + view.Height / (2 * view.Scale)) * size) + 1);
            double center = view.X - Math.Floor(view.X);
            int left = (int)Math.Floor((center - view.Width / (2 * view.Scale)) * size) - 1;
            int right = (int)Math.Floor((center + view.Width / (2 * view.Scale)) * size) + 1;
            int start = (left % size + size) % size;
            int span = right - left + 1;
            int[] ranges = span >= size ? new[] { 0, size - 1 } :
                start + span > size ? new[] { start, size - 1, 0, start + span - size - 1 } :
                new[] { start, start + span - 1 };
            var lines = new List<AtlasStroke>();
            for (int y = minY; y <= maxY; ++y)
                for (int range = 0; range < ranges.Length; range += 2)
                {
                    token.ThrowIfCancellationRequested();
                    query.Set(1, scope); query.Set(2, band); query.Set(3, y);
                    query.Set(4, ranges[range]); query.Set(5, ranges[range + 1]);
                    while (query.Read())
                    {
                        if (lines.Count == maximumStrokes) { query.Reset(); return band == 0 ? lines : null; }
                        lines.Add(new AtlasStroke(ToPoint(query, 0), ToPoint(query, 2)));
                    }
                    query.Reset();
                }
            return lines;
        }

        private static Point ToPoint(AtlasSqlite.Statement row, int offset)
        {
            return new Point(row.Number(offset) / (double)AtlasRoute.Precision,
                row.Number(offset + 1) / (double)AtlasRoute.Precision);
        }
    }
}

