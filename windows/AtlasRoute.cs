using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Windows;

namespace SignalRoute
{
    internal struct AtlasRoutePoint
    {
        internal readonly Sample Sample;
        internal readonly bool BreakBefore;
        internal AtlasRoutePoint(Sample sample, bool breakBefore) { Sample = sample; BreakBefore = breakBefore; }
    }

    internal struct AtlasStroke
    {
        internal readonly Point A, B;
        internal readonly long Measure;
        internal AtlasStroke(Point a, Point b)
        {
            A = a; B = b;
            Measure = (long)Math.Round((b - a).Length * AtlasRoute.Precision);
        }
    }

    internal static class AtlasRoute
    {
        internal const long Precision = 1L << 34;
        // Half a block at street level, progressively coarser at regional and world zoom.
        internal static readonly int[] Levels = { 5, 8, 11, 14, 17, 20, 22 };

        internal static List<AtlasRoutePoint> Read(Survey survey, CancellationToken token)
        {
            var route = new List<AtlasRoutePoint>(survey.RouteSamples.Count);
            var missing = survey.Samples.Where(sample => !sample.HasLocation).Select(sample => sample.Elapsed).ToArray();
            int nextMissing = 0;
            Sample previous = null;
            bool omitted = false;
            foreach (Sample sample in survey.RouteSamples)
            {
                token.ThrowIfCancellationRequested();
                AtlasCell unused;
                bool outside = !AtlasGeography.TryCell(sample.Position, out unused);
                while (previous != null && nextMissing < missing.Length && missing[nextMissing] <= previous.Elapsed)
                    ++nextMissing;
                double elapsed = previous == null ? 0 : sample.Elapsed - (double)previous.Elapsed;
                double maximumDistance = elapsed > Survey.MaximumRouteGapMs ? 100 : 35 + 75 * (elapsed / 1000);
                bool broken = omitted || outside || previous == null || !survey.ContinuesRoute(previous, sample) ||
                    (nextMissing < missing.Length && missing[nextMissing] < sample.Elapsed) ||
                    Survey.DistanceMeters(previous, sample) > maximumDistance;
                route.Add(new AtlasRoutePoint(sample, broken));
                previous = sample;
                omitted = outside;
            }
            return route;
        }

        internal static void Build(List<AtlasRoutePoint> route, HashSet<AtlasCell> fresh,
            Action<int, int, int, int, AtlasStroke, bool> output, CancellationToken token)
        {
            var leg = new List<Point>();
            foreach (var mark in route)
            {
                token.ThrowIfCancellationRequested();
                if (mark.BreakBefore && leg.Count != 0)
                {
                    IndexLeg(leg, false, output, token);
                    IndexNew(leg, fresh, output, token);
                    leg.Clear();
                }
                AtlasCell unused;
                if (!AtlasGeography.TryCell(mark.Sample.Position, out unused)) continue;
                Point point = SurveyMap.World(mark.Sample.Latitude, mark.Sample.Longitude);
                if (leg.Count > 0)
                {
                    double previous = leg[leg.Count - 1].X;
                    point.X -= Math.Floor(point.X - previous + .5);
                }
                leg.Add(point);
            }
            if (leg.Count != 0)
            {
                IndexLeg(leg, false, output, token);
                IndexNew(leg, fresh, output, token);
            }
        }

        private static void IndexNew(List<Point> leg, HashSet<AtlasCell> fresh,
            Action<int, int, int, int, AtlasStroke, bool> output, CancellationToken token)
        {
            if (fresh.Count == 0) return;
            var part = new List<Point>();
            AtlasCell previousCell = default(AtlasCell);
            Point previous = leg[0];
            if (leg.Count == 1 && fresh.Contains(AtlasGeography.CellAt(previous.X, previous.Y, AtlasGeography.Finest)))
                IndexLeg(leg, true, output, token);
            for (int i = 1; i < leg.Count; ++i)
            {
                token.ThrowIfCancellationRequested();
                Point current = leg[i];
                var cuts = new List<double> { 0, 1 };
                Crossings(previous.X, current.X, 1 << AtlasGeography.Finest, cuts);
                if (current.Y != previous.Y)
                {
                    int a = AtlasGeography.CellAt(previous.X, previous.Y, AtlasGeography.Finest).Y;
                    int b = AtlasGeography.CellAt(current.X, current.Y, AtlasGeography.Finest).Y;
                    for (int boundary = Math.Min(a, b) + 1; boundary <= Math.Max(a, b); ++boundary)
                    {
                        var corner = AtlasGeography.Corner(0, boundary, AtlasGeography.Finest);
                        double y = SurveyMap.World(corner.Latitude, corner.Longitude).Y;
                        double t = (y - previous.Y) / (current.Y - previous.Y);
                        if (t > 0 && t < 1) cuts.Add(t);
                    }
                }
                cuts.Sort();
                for (int c = 1; c < cuts.Count; ++c)
                {
                    if (cuts[c] - cuts[c - 1] < 1e-10) continue;
                    Point at = Mix(previous, current, (cuts[c] + cuts[c - 1]) / 2);
                    AtlasCell cell = AtlasGeography.CellAt(at.X, at.Y, AtlasGeography.Finest);
                    if (fresh.Contains(cell))
                    {
                        if (part.Count != 0 && !cell.Equals(previousCell))
                        {
                            IndexLeg(part, true, output, token);
                            part.Clear();
                        }
                        previousCell = cell;
                        if (part.Count == 0) part.Add(Mix(previous, current, cuts[c - 1]));
                        part.Add(Mix(previous, current, cuts[c]));
                    }
                    else if (part.Count > 0)
                    {
                        IndexLeg(part, true, output, token);
                        part.Clear();
                    }
                }
                previous = current;
            }
            if (part.Count != 0) IndexLeg(part, true, output, token);
        }

        private static void IndexLeg(List<Point> leg, bool fresh,
            Action<int, int, int, int, AtlasStroke, bool> output, CancellationToken token)
        {
            for (int band = 0; band < Levels.Length; ++band)
            {
                token.ThrowIfCancellationRequested();
                int size = 1 << Levels[band];
                var shape = Simplify(leg, 1.0 / (size * 15.0), token);
                if (shape.Count == 1) Add(shape[0], shape[0], size, band, fresh, output);
                for (int i = 1; i < shape.Count; ++i)
                {
                    Point a = shape[i - 1], b = shape[i];
                    var cuts = new List<double> { 0, 1 };
                    Crossings(a.X, b.X, size, cuts);
                    Crossings(a.Y, b.Y, size, cuts);
                    cuts.Sort();
                    for (int c = 1; c < cuts.Count; ++c)
                        if (cuts[c] - cuts[c - 1] > 1e-10)
                            Add(Mix(a, b, cuts[c - 1]), Mix(a, b, cuts[c]), size, band, fresh, output);
                }
            }
        }

        private static void Add(Point a, Point b, int size, int band, bool fresh,
            Action<int, int, int, int, AtlasStroke, bool> output)
        {
            Point at = Mix(a, b, .5);
            int left = (int)Math.Floor(at.X * size), top = Math.Min(size - 1, Math.Max(0, (int)Math.Floor(at.Y * size)));
            double localX = at.X * size - left, localY = at.Y * size - top;
            Vector dir = b - a;
            if (dir.X < 0) dir = -dir;
            double across;
            int kind;
            if (dir.LengthSquared == 0) { kind = 4; across = 0; }
            else if (dir.X >= 2 * Math.Abs(dir.Y)) { kind = 0; across = localY; }
            else if (Math.Abs(dir.Y) >= 2 * dir.X) { kind = 1; across = localX; }
            else if (dir.Y > 0) { kind = 2; across = (localY - localX + 1) / 2; }
            else { kind = 3; across = (localY + localX) / 2; }
            int lane = Math.Max(0, Math.Min(3, (int)(across * 4)));
            // Retain interior endpoints as well as full tile crossings, so partial overlaps keep their tails.
            int portal = Portals(a, left, top, size) | Portals(b, left, top, size);
            double shift = Math.Floor(at.X);
            a.X -= shift; b.X -= shift;
            output(band, top, (left % size + size) % size, (kind * 4 + lane) * 16 + portal,
                new AtlasStroke(a, b), fresh);
        }

        private static int Portals(Point p, int x, int y, int size)
        {
            double left = p.X * size - x, top = p.Y * size - y;
            return (left < 1e-7 ? 1 : 0) | (left > 1 - 1e-7 ? 2 : 0) |
                   (top < 1e-7 ? 4 : 0) | (top > 1 - 1e-7 ? 8 : 0);
        }

        private static void Crossings(double a, double b, int size, List<double> cuts)
        {
            if (a == b) return;
            int end = (int)Math.Ceiling(Math.Max(a, b) * size);
            for (int n = (int)Math.Floor(Math.Min(a, b) * size) + 1; n < end; ++n)
                cuts.Add((n / (double)size - a) / (b - a));
        }

        private static Point Mix(Point a, Point b, double fraction) { return a + (b - a) * fraction; }

        private static List<Point> Simplify(List<Point> points, double tolerance, CancellationToken token)
        {
            if (points.Count < 3) return points;
            var keep = new bool[points.Count];
            var todo = new Stack<Tuple<int, int>>();
            keep[0] = keep[points.Count - 1] = true;
            todo.Push(Tuple.Create(0, points.Count - 1));
            while (todo.Count != 0)
            {
                token.ThrowIfCancellationRequested();
                var range = todo.Pop();
                double error = tolerance * tolerance;
                int pivot = -1;
                for (int i = range.Item1 + 1; i < range.Item2; ++i)
                {
                    double distance = DistanceSquared(points[i], points[range.Item1], points[range.Item2]);
                    if (distance > error) { error = distance; pivot = i; }
                }
                if (pivot == -1) continue;
                keep[pivot] = true;
                todo.Push(Tuple.Create(range.Item1, pivot));
                todo.Push(Tuple.Create(pivot, range.Item2));
            }
            var simplified = points.Where((point, index) => keep[index]).ToList();
            if (simplified.Count == 2 && simplified[0] == simplified[1]) simplified.RemoveAt(1);
            return simplified;
        }

        internal static double DistanceSquared(Point point, Point a, Point b)
        {
            Vector direction = b - a;
            double fraction = direction.LengthSquared == 0 ? 0 :
                Math.Max(0, Math.Min(1, Vector.Multiply(point - a, direction) / direction.LengthSquared));
            return (point - (a + direction * fraction)).LengthSquared;
        }
    }
}

