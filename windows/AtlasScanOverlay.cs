using System;
using System.Collections.Generic;
using System.Threading;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SignalRoute
{
    internal sealed class AtlasScanOverlay
    {
        private static readonly Brush Verified = SurveyMap.Paint("#D029433A");
        private static readonly Brush Estimated = SurveyMap.Paint("#E05C5590");
        private static readonly Pen EstimatedEdge = MakeEdge(Estimated);
        private readonly List<AtlasScanSpot> spots;
        private readonly AtlasViewport sourceView;
        private readonly BitmapSource heat;
        private readonly RadioType radio;
        private readonly bool showDots;

        internal AtlasScanOverlay(List<AtlasScanSpot> spots, AtlasViewport view, HeatmapMode mode,
            RadioType radio, bool showDots, CancellationToken token)
        {
            this.spots = spots;
            sourceView = view;
            this.radio = radio;
            this.showDots = showDots;
            if (mode != HeatmapMode.Off && spots.Count != 0)
                heat = SignalHeatmap.Render(HeatPoints(spots, view, mode, radio, token), new Size(view.Width, view.Height), token);
        }

        private static IEnumerable<HeatPoint> HeatPoints(List<AtlasScanSpot> spots, AtlasViewport view,
            HeatmapMode mode, RadioType radio, CancellationToken token)
        {
            foreach (var spot in spots)
            {
                token.ThrowIfCancellationRequested();
                long count = spot.Count(radio);
                if (count == 0) continue;
                int score = mode == HeatmapMode.Strength ? SignalHeatmap.RssiStrength(spot.Strongest(radio)) :
                    SignalHeatmap.CountStrength(count, AtlasStore.ScanPeakReference);
                foreach (var position in ScreenCopies(spot.Position, view, 34))
                    yield return new HeatPoint(position, score);
            }
        }

        internal void DrawHeat(DrawingContext dc, AtlasViewport view)
        {
            if (heat == null) return;
            // Reposition the previous raster during a pan until the new viewport query finishes.
            double zoom = view.Scale / sourceView.Scale;
            double width = sourceView.Width * zoom, height = sourceView.Height * zoom;
            double x = view.Width / 2 + Wrapped(sourceView.X - view.X) * view.Scale;
            double y = view.Height / 2 + (sourceView.Y - view.Y) * view.Scale;
            dc.DrawImage(heat, new Rect(x - width / 2, y - height / 2, width, height));
        }

        internal void DrawDots(DrawingContext dc, AtlasViewport view)
        {
            if (!showDots) return;
            double radius = view.Scale < 16000 ? 1.2 : view.Scale < 1000000 ? 1.75 : 2.6;
            if (heat != null) radius *= .76;
            foreach (var spot in spots)
            {
                if (!spot.HasRadio(radio)) continue;
                Brush fill = spot.Verified > 0 ? Verified : null;
                Pen outline = spot.Verified > 0 ? null : EstimatedEdge;
                foreach (var center in ScreenCopies(spot.Position, view, radius))
                    dc.DrawEllipse(fill, outline, center, radius, radius);
            }
        }

        internal bool TryAt(Point point, AtlasViewport view, out AtlasScanSpot found)
        {
            found = default(AtlasScanSpot);
            double x = view.X + (point.X - view.Width / 2) / view.Scale;
            double y = view.Y + (point.Y - view.Height / 2) / view.Scale;
            double nearest = 36 / (view.Scale * view.Scale);
            bool hit = false;
            foreach (var spot in spots)
            {
                if (!spot.HasRadio(radio)) continue;
                double dx = Wrapped(spot.Position.X - x), dy = spot.Position.Y - y;
                double distance = dx * dx + dy * dy;
                if (distance >= nearest) continue;
                nearest = distance;
                found = spot;
                hit = true;
            }
            return hit;
        }

        private static double Wrapped(double difference) { return difference - Math.Floor(difference + .5); }

        private static IEnumerable<Point> ScreenCopies(Point position, AtlasViewport view, double padding)
        {
            double x = view.Width / 2 + Wrapped(position.X - view.X) * view.Scale;
            double y = view.Height / 2 + (position.Y - view.Y) * view.Scale;
            if (y < -padding || y > view.Height + padding) yield break;
            double first = x + Math.Ceiling((-padding - x) / view.Scale) * view.Scale;
            for (; first <= view.Width + padding; first += view.Scale) yield return new Point(first, y);
        }

        private static Pen MakeEdge(Brush brush)
        {
            var pen = new Pen(brush, 1);
            pen.Freeze();
            return pen;
        }
    }
}

