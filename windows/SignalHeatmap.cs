using System;
using System.Collections.Generic;
using System.Threading;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SignalRoute
{
    internal enum HeatmapMode { Off, Strength, DetectionCount }

    internal struct HeatPoint
    {
        internal readonly Point Position;
        internal readonly int Strength;
        internal HeatPoint(Point position, int strength) { Position = position; Strength = strength; }
    }

    internal static class SignalHeatmap
    {
        private const int PixelSize = 4;
        private const int Radius = 8;
        private const int Weakest = -100;
        private const int Strongest = -40;
        private static readonly Color[] Palette =
        {
            Color.FromRgb(83, 108, 246), Color.FromRgb(40, 190, 220),
            Color.FromRgb(97, 218, 140), Color.FromRgb(248, 211, 82),
            Color.FromRgb(249, 104, 79)
        };
        private static readonly byte[,] Falloff = CreateFalloff();

        public static Brush LegendBrush()
        {
            var gradient = new LinearGradientBrush { StartPoint = new Point(0, 0), EndPoint = new Point(1, 0) };
            for (int i = 0; i < Palette.Length; ++i)
                gradient.GradientStops.Add(new GradientStop(Palette[i], i / (Palette.Length - 1.0)));
            gradient.Freeze();
            return gradient;
        }

        public static BitmapSource Render(Survey survey, Network network, RadioType radio, HeatmapMode mode,
                                          Func<Sample, Point> project, Size viewport)
        {
            int peak = survey.PeakDetections(radio);
            if (mode == HeatmapMode.Off || peak == 0) return null;
            return Render(OutingPoints(survey, network, radio, mode, project, peak), viewport);
        }

        internal static int RssiStrength(int rssi)
        {
            return 1 + Math.Min(Strongest - Weakest, Math.Max(0, rssi - Weakest));
        }

        internal static int CountStrength(long count, long reference)
        {
            return count == 0 ? 0 : 1 + (int)((Strongest - Weakest) *
                Math.Log(Math.Min(count, reference)) / Math.Log(reference));
        }

        private static IEnumerable<HeatPoint> OutingPoints(Survey survey, Network network, RadioType radio,
            HeatmapMode mode, Func<Sample, Point> project, int peak)
        {
            foreach (Sample sample in survey.SignalLocations)
            {
                int strength;
                if (mode == HeatmapMode.DetectionCount)
                {
                    int detected = sample.CountOf(radio);
                    if (detected == 0) continue;
                    strength = peak == 1 ? 31 : 1 + (int)((detected - 1.0) / (peak - 1) * (Strongest - Weakest));
                }
                else
                {
                    Reading match;
                    int rssi = network == null ? sample.Strongest(radio) :
                               sample.Readings.TryGetValue(network.Key, out match) ? match.Rssi : Int32.MinValue;
                    if (rssi == Int32.MinValue) continue;
                    strength = RssiStrength(rssi);
                }
                yield return new HeatPoint(project(sample), strength);
            }
        }

        internal static BitmapSource Render(IEnumerable<HeatPoint> points, Size viewport,
            CancellationToken token = default(CancellationToken))
        {
            int width = (int)Math.Ceiling(viewport.Width / PixelSize);
            int height = (int)Math.Ceiling(viewport.Height / PixelSize);
            if (width <= 0 || height <= 0) return null;
            int stride = width + 2 * Radius;
            var cells = new byte[stride * (height + 2 * Radius)];
            foreach (var sample in points)
            {
                Point point = sample.Position;
                int strength = sample.Strength;
                if (strength == 0 || point.X < -Radius * PixelSize || point.Y < -Radius * PixelSize ||
                    point.X >= (width + Radius) * PixelSize || point.Y >= (height + Radius) * PixelSize)
                    continue;

                int x = (int)Math.Floor(point.X / PixelSize) + Radius;
                int y = (int)Math.Floor(point.Y / PixelSize) + Radius;
                int index = y * stride + x;
                cells[index] = Math.Max(cells[index], (byte)strength);
            }

            var scores = new int[width * height];
            var pixels = new byte[4 * scores.Length];
            for (int cellY = 0; cellY < height + 2 * Radius; ++cellY)
            {
                token.ThrowIfCancellationRequested();
                for (int cellX = 0; cellX < stride; ++cellX)
                {
                    int strength = cells[cellY * stride + cellX];
                    if (strength == 0) continue;
                    int left = cellX - 2 * Radius, top = cellY - 2 * Radius;
                    Color color = ColorAt(strength);
                    for (int y = Math.Max(0, top); y < Math.Min(height, cellY + 1); ++y)
                    {
                        for (int x = Math.Max(0, left); x < Math.Min(width, cellX + 1); ++x)
                        {
                            int opacity = Falloff[y - top, x - left];
                            int score = opacity * (strength + 30);
                            int index = y * width + x;
                            if (score <= scores[index]) continue;
                            scores[index] = score;
                            pixels[4 * index] = color.B;
                            pixels[4 * index + 1] = color.G;
                            pixels[4 * index + 2] = color.R;
                            pixels[4 * index + 3] = (byte)opacity;
                        }
                    }
                }
            }
            var bitmap = BitmapSource.Create(width, height, 96, 96, PixelFormats.Bgra32, null, pixels, 4 * width);
            bitmap.Freeze();
            return bitmap;
        }

        private static byte[,] CreateFalloff()
        {
            var values = new byte[2 * Radius + 1, 2 * Radius + 1];
            for (int dy = -Radius; dy <= Radius; ++dy)
            {
                for (int dx = -Radius; dx <= Radius; ++dx)
                {
                    double distance = Math.Sqrt(dx * dx + dy * dy) / Radius;
                    values[dy + Radius, dx + Radius] = (byte)(170 * Math.Pow(Math.Max(0, 1 - distance), 1.4));
                }
            }
            return values;
        }

        private static Color ColorAt(int strength)
        {
            double position = (strength - 1.0) / (Strongest - Weakest) * (Palette.Length - 1);
            int index = Math.Min(Palette.Length - 2, (int)position);
            return Color.Multiply(Palette[index], (float)(1 - position + index)) +
                   Color.Multiply(Palette[index + 1], (float)(position - index));
        }
    }
}
