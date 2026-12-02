using System;

namespace SignalRoute
{
    internal struct AtlasCell : IEquatable<AtlasCell>
    {
        internal readonly int X, Y;
        internal AtlasCell(int x, int y) { X = x; Y = y; }
        internal AtlasCell Parent { get { return new AtlasCell(X >> 1, Y >> 1); } }
        public bool Equals(AtlasCell other) { return X == other.X && Y == other.Y; }
        public override bool Equals(object other) { return other is AtlasCell && Equals((AtlasCell)other); }
        public override int GetHashCode() { return unchecked(X * 397 ^ Y); }
    }

    internal struct AtlasPosition
    {
        internal readonly double X, Y, Zoom;
        internal AtlasPosition(double x, double y, double zoom) { X = x; Y = y; Zoom = zoom; }
        internal bool Valid
        {
            get { return X >= 0 && X <= 1 && Y >= 0 && Y <= 1 && Zoom >= 0 && Zoom <= 19; }
        }
    }

    internal struct AtlasViewport
    {
        internal readonly double X, Y, Scale, Width, Height;
        internal AtlasViewport(double x, double y, double scale, double width, double height)
        {
            X = x; Y = y; Scale = scale; Width = width; Height = height;
        }
    }

    internal struct AtlasExtent
    {
        internal readonly Coordinates NorthWest, SouthEast;
        internal AtlasExtent(Coordinates northWest, Coordinates southEast)
        {
            NorthWest = northWest; SouthEast = southEast;
        }
    }

    internal static class AtlasGeography
    {
        internal const int Finest = 18;
        internal const double MaxLatitude = 85.0511287798;
        private const double RadiusKm = 6371.0088;
        private static readonly double SinLimit = Math.Sin(MaxLatitude * Math.PI / 180);

        // Equal-area cells on a sphere, clipped to the usable Web Mercator latitude band.
        internal static double SquareKm(int level)
        {
            double width = 1 << level;
            return 4 * Math.PI * RadiusKm * RadiusKm * SinLimit / (width * width);
        }

        internal static bool TryCell(Coordinates point, out AtlasCell cell)
        {
            cell = default(AtlasCell);
            if (!(Math.Abs(point.Latitude) <= MaxLatitude && Math.Abs(point.Longitude) <= 180)) return false;
            int count = 1 << Finest;
            double x = (point.Longitude + 180) / 360;
            cell = new AtlasCell(Index(x - Math.Floor(x), count), Index(EqualY(point.Latitude), count));
            return true;
        }

        internal static Coordinates Corner(int x, int y, int level)
        {
            double count = 1 << level;
            return new Coordinates(Math.Asin((1 - 2 * y / count) * SinLimit) * 180 / Math.PI,
                                   x * 360 / count - 180);
        }

        internal static AtlasCell CellAt(double x, double y, int level)
        {
            int size = 1 << level;
            return new AtlasCell(Index(x - Math.Floor(x), size), Index(EqualY(MercatorLatitude(y)), size));
        }

        internal static int ViewLevel(AtlasViewport view)
        {
            // Account for the larger screen height of equal-area cells towards the poles.
            double latitude = MercatorLatitude(view.Y) * Math.PI / 180;
            double polar = Math.Max(1, SinLimit / (Math.PI * Math.Pow(Math.Cos(latitude), 2)));
            return Math.Min(Finest, Math.Max(0, (int)Math.Ceiling(Math.Log(view.Scale * polar / 24, 2))));
        }

        internal static int[] ViewBounds(AtlasViewport view, int level)
        {
            int count = 1 << level;
            double top = view.Y - view.Height / (2 * view.Scale);
            double bottom = view.Y + view.Height / (2 * view.Scale);
            double x = view.X - Math.Floor(view.X);
            double half = view.Width / (2 * view.Scale);
            int y0 = Index(EqualY(MercatorLatitude(top)), count);
            int y1 = Index(EqualY(MercatorLatitude(bottom)), count);
            // At polar zoom levels the fine level could contain many narrow longitude strips.
            // Keep viewport reads bounded by choosing a coarser level in the caller.
            if (half >= 0.5) return new[] { y0, y1, 0, count - 1 };
            double left = x - half, right = x + half;
            if (left < 0) return new[] { y0, y1, 0, Index(right, count), Index(left + 1, count), count - 1 };
            if (right >= 1) return new[] { y0, y1, Index(left, count), count - 1, 0, Index(right - 1, count) };
            return new[] { y0, y1, Index(left, count), Index(right, count) };
        }

        internal static long BoundSize(int[] limits)
        {
            long columns = limits[3] - limits[2] + 1;
            if (limits.Length == 6) columns += limits[5] - limits[4] + 1;
            return columns * (limits[1] - limits[0] + 1);
        }

        private static double EqualY(double latitude)
        {
            return (1 - Math.Sin(latitude * Math.PI / 180) / SinLimit) / 2;
        }

        private static int Index(double value, int count) { return Math.Max(0, Math.Min(count - 1, (int)(value * count))); }

        private static double MercatorLatitude(double y)
        {
            y = Math.Max(0, Math.Min(1, y));
            return Math.Atan(Math.Sinh(Math.PI * (1 - 2 * y))) * 180 / Math.PI;
        }
    }
}

