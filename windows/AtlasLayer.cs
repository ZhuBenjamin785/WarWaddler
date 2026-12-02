using System;
using System.Collections.Generic;
using System.Windows;
using System.Windows.Media;

namespace SignalRoute
{
    internal sealed class AtlasLayer : FrameworkElement
    {
        private readonly SurveyMap map;
        private readonly Dictionary<int, Brush> brushes = new Dictionary<int, Brush>();
        private AtlasView view;
        private AtlasMode mode;
        private bool wifi;

        internal AtlasLayer(SurveyMap map) { this.map = map; IsHitTestVisible = false; ClipToBounds = true; }

        internal void SetView(AtlasView view, AtlasMode mode, bool wifi)
        {
            this.view = view; this.mode = mode; this.wifi = wifi;
            InvalidateVisual();
        }

        internal bool TryAt(Point point, out AtlasEvidence evidence)
        {
            evidence = default(AtlasEvidence);
            return view != null && view.Cells.TryGetValue(map.AtlasCellAt(point, view.Level), out evidence) &&
                (mode != AtlasMode.NewTerritory || evidence.New != 0);
        }

        protected override void OnRender(DrawingContext dc)
        {
            if (view == null) return;
            long now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            foreach (var cell in view.Cells)
            {
                if (mode == AtlasMode.NewTerritory && cell.Value.New == 0) continue;
                Brush fill = Fill(cell.Value, view.Level, now);
                foreach (var bounds in map.AtlasRectangles(cell.Key, view.Level))
                    dc.DrawRectangle(fill, null, bounds);
            }
        }

        private Brush Fill(AtlasEvidence value, int level, long now)
        {
            const int grey = 0x777985, green = 0x28734C, purple = 0x684A92;
            int from = green, to = green;
            double amount = 0;
            byte opacity = 160;
            switch (mode)
            {
                case AtlasMode.Coverage:
                case AtlasMode.NewTerritory:
                    int shift = 2 * (AtlasGeography.Finest - level);
                    double fraction = (mode == AtlasMode.Coverage ? value.Covered : value.New) / (double)(1L << shift);
                    opacity = (byte)(67 + 115 * Math.Pow(fraction, 0.28));
                    if (mode == AtlasMode.NewTerritory) from = to = 0xBE6718;
                    break;
                case AtlasMode.Activity:
                    if (value.Scans(wifi) < AtlasStore.MinimumScans) { from = to = grey; opacity = 83; break; }
                    from = 0xE0A33C; to = 0xA32137;
                    amount = Math.Log(1 + value.Mean(wifi)) / Math.Log(wifi ? 257 : 129);
                    break;
                case AtlasMode.Frequency:
                    from = 0x699CB1; to = 0x203C81;
                    amount = Math.Min(1, Math.Log(value.Visits, 64));
                    break;
                case AtlasMode.Recency:
                    if (value.Recent == 0) { from = to = grey; opacity = 90; break; }
                    from = 0x8FBCB2; to = 0x006C67;
                    amount = 1 - Math.Max(0, Math.Min(1, (now - value.Recent) / (365.0 * 86400)));
                    break;
                case AtlasMode.Quality:
                    from = purple; to = green;
                    amount = value.Verified / (double)Math.Max(1, value.Verified + value.Estimated);
                    break;
            }
            amount = Math.Round(amount * 32) / 32;
            int rgb = 0;
            for (int shift = 0; shift <= 16; shift += 8)
                rgb |= (int)Math.Round((1 - amount) * ((from >> shift) & 255) + amount * ((to >> shift) & 255)) << shift;
            int key = (opacity << 24) | rgb;
            Brush brush;
            if (!brushes.TryGetValue(key, out brush))
            {
                brush = new SolidColorBrush(Color.FromArgb(opacity, (byte)(rgb >> 16), (byte)(rgb >> 8), (byte)rgb));
                brush.Freeze();
                brushes[key] = brush;
            }
            return brush;
        }
    }
}

