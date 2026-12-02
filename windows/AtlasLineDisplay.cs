using System;
using System.Collections.Generic;
using System.Linq;
using System.Windows;

namespace SignalRoute
{
    internal struct AtlasScreenLine
    {
        internal readonly Point A, B, WorldMid;
        internal AtlasScreenLine(Point a, Point b, Point worldMid) { A = a; B = b; WorldMid = worldMid; }
    }

    internal sealed class AtlasLineDisplay
    {
        private const double BucketSize = 24, MatchDistance = 2.2;
        private readonly Dictionary<AtlasCell, List<AtlasScreenLine>> buckets =
            new Dictionary<AtlasCell, List<AtlasScreenLine>>();
        internal readonly List<AtlasScreenLine> Lines = new List<AtlasScreenLine>();

        internal AtlasLineDisplay(IEnumerable<AtlasStroke> strokes, AtlasViewport view)
        {
            if (view.Width <= 0 || view.Height <= 0) return;
            var visible = new Rect(-8, -8, view.Width + 16, view.Height + 16);
            foreach (var stroke in strokes.OrderByDescending(line => line.Measure))
            {
                Point mid = stroke.A + (stroke.B - stroke.A) * .5;
                double offset = Math.Floor(mid.X - view.X + .5);
                Point a = new Point(view.Width / 2 + (stroke.A.X - view.X - offset) * view.Scale,
                    view.Height / 2 + (stroke.A.Y - view.Y) * view.Scale);
                Point b = a + (stroke.B - stroke.A) * view.Scale;
                if (Math.Max(a.Y, b.Y) < visible.Top || Math.Min(a.Y, b.Y) > visible.Bottom) continue;
                double first = Math.Ceiling((visible.Left - Math.Max(a.X, b.X)) / view.Scale);
                double last = Math.Floor((visible.Right - Math.Min(a.X, b.X)) / view.Scale);
                for (double world = first; world <= last; ++world)
                {
                    var copy = new Vector(world * view.Scale, 0);
                    Point start = a + copy, end = b + copy;
                    if (Clip(visible, ref start, ref end))
                        Add(new AtlasScreenLine(start, end, mid));
                }
            }
        }

        private void Add(AtlasScreenLine line)
        {
            // Suppress only segments already covered by a nearby, similarly oriented stroke.
            // Geometry never moves to a lattice edge or to another track.
            Point mid = line.A + (line.B - line.A) * .5;
            Vector direction = line.B - line.A;
            double length = direction.Length;
            foreach (var other in Near(mid, MatchDistance))
            {
                Vector along = other.B - other.A;
                if (length > .6 && (along.Length < .6 ||
                    Math.Abs(Vector.Multiply(along, direction)) < .90 * along.Length * length)) continue;
                if (AtlasRoute.DistanceSquared(line.A, other.A, other.B) <= MatchDistance * MatchDistance &&
                    AtlasRoute.DistanceSquared(line.B, other.A, other.B) <= MatchDistance * MatchDistance) return;
            }
            Lines.Add(line);
            int x0 = Bucket(Math.Min(line.A.X, line.B.X)), x1 = Bucket(Math.Max(line.A.X, line.B.X));
            int y0 = Bucket(Math.Min(line.A.Y, line.B.Y)), y1 = Bucket(Math.Max(line.A.Y, line.B.Y));
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x)
                {
                    var key = new AtlasCell(x, y);
                    List<AtlasScreenLine> bucket;
                    if (!buckets.TryGetValue(key, out bucket)) buckets[key] = bucket = new List<AtlasScreenLine>();
                    bucket.Add(line);
                }
        }

        internal bool TryAt(Point point, out Point world)
        {
            world = default(Point);
            double distance = 36;
            bool found = false;
            foreach (var line in Near(point, 6))
            {
                double error = AtlasRoute.DistanceSquared(point, line.A, line.B);
                if (error >= distance) continue;
                world = line.WorldMid;
                distance = error;
                found = true;
            }
            return found;
        }

        private IEnumerable<AtlasScreenLine> Near(Point point, double radius)
        {
            for (int y = Bucket(point.Y - radius); y <= Bucket(point.Y + radius); ++y)
                for (int x = Bucket(point.X - radius); x <= Bucket(point.X + radius); ++x)
                {
                    List<AtlasScreenLine> bucket;
                    if (!buckets.TryGetValue(new AtlasCell(x, y), out bucket)) continue;
                    foreach (var item in bucket) yield return item;
                }
        }

        private static int Bucket(double value) { return (int)Math.Floor(value / BucketSize); }

        private static bool Clip(Rect rect, ref Point a, ref Point b)
        {
            Vector difference = b - a;
            double begin = 0, end = 1;
            if (!Limit(a.X, difference.X, rect.Left, rect.Right, ref begin, ref end) ||
                !Limit(a.Y, difference.Y, rect.Top, rect.Bottom, ref begin, ref end)) return false;
            b = a + difference * end;
            a += difference * begin;
            return true;
        }

        private static bool Limit(double from, double delta, double low, double high, ref double begin, ref double end)
        {
            if (delta == 0) return from >= low && from <= high;
            double x = (low - from) / delta, y = (high - from) / delta;
            begin = Math.Max(begin, Math.Min(x, y));
            end = Math.Min(end, Math.Max(x, y));
            return begin <= end;
        }
    }
}

