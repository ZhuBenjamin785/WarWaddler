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
        private readonly Dictionary<Brush, Pen> pens = new Dictionary<Brush, Pen>();
        private AtlasView view;
        private IList<AtlasStroke> routes;
        private AtlasScanOverlay scans;
        private AtlasLineDisplay display;
        private bool showCells;
        private AtlasMode mode;
        private bool wifi;

        internal AtlasLayer(SurveyMap map) { this.map = map; IsHitTestVisible = false; ClipToBounds = true; }

        internal void SetView(AtlasView view, AtlasMode mode, bool wifi,
            IList<AtlasStroke> routes = null, bool cells = false, AtlasScanOverlay scans = null)
        {
            this.view = view; this.mode = mode; this.wifi = wifi;
            this.routes = routes; showCells = cells; this.scans = scans;
            display = null;
            InvalidateVisual();
        }

        internal bool TryAt(Point point, out AtlasEvidence evidence)
        {
            evidence = default(AtlasEvidence);
            if (view == null) return false;
            if (showCells) return view.Cells.TryGetValue(map.AtlasCellAt(point, view.Level), out evidence) &&
                (mode != AtlasMode.NewTerritory || evidence.New != 0);
            Point world;
            return display != null && display.TryAt(point, out world) &&
                view.Cells.TryGetValue(AtlasGeography.CellAt(world.X, world.Y, view.Level), out evidence);
        }

        protected override void OnRender(DrawingContext dc)
        {
            if (view == null) return;
            AtlasViewport viewport = map.CaptureAtlasView();
            if (scans != null) scans.DrawHeat(dc, viewport);
            long now = DateTimeOffset.UtcNow.ToUnixTimeSeconds();
            if (!showCells) RenderRoutes(dc, now);
            else RenderCells(dc, now);
            if (scans != null) scans.DrawDots(dc, viewport);
        }

        internal bool TryAtScan(Point point, out AtlasScanSpot spot)
        {
            spot = default(AtlasScanSpot);
            return scans != null && scans.TryAt(point, map.CaptureAtlasView(), out spot);
        }

        private void RenderCells(DrawingContext dc, long now)
        {
            foreach (var cell in view.Cells)
            {
                if (mode == AtlasMode.NewTerritory && cell.Value.New == 0) continue;
                Brush fill = Fill(cell.Value, view.Level, now);
                foreach (var bounds in map.AtlasRectangles(cell.Key, view.Level))
                    dc.DrawRectangle(fill, null, bounds);
            }
        }

        private void RenderRoutes(DrawingContext dc, long now)
        {
            if (routes == null || routes.Count == 0) return;
            AtlasViewport viewport = map.CaptureAtlasView();
            display = new AtlasLineDisplay(routes, viewport);
            double width = viewport.Scale < 16384 ? 2 : viewport.Scale < 1048576 ? 3 : 4;
            var figures = new Dictionary<Brush, StreamGeometryContext>();
            var paths = new Dictionary<Brush, StreamGeometry>();
            var dots = new List<Tuple<Point, Brush>>();
            try
            {
                foreach (var line in display.Lines)
                {
                    AtlasEvidence evidence;
                    view.Cells.TryGetValue(AtlasGeography.CellAt(line.WorldMid.X, line.WorldMid.Y, view.Level), out evidence);
                    Brush brush = Fill(evidence, view.Level, now);
                    if ((line.B - line.A).LengthSquared < .36)
                    {
                        dots.Add(Tuple.Create(line.A, brush));
                        continue;
                    }
                    StreamGeometryContext figure;
                    if (!figures.TryGetValue(brush, out figure))
                    {
                        var geometry = new StreamGeometry();
                        paths.Add(brush, geometry);
                        figures.Add(brush, figure = geometry.Open());
                    }
                    figure.BeginFigure(line.A, false, false);
                    figure.LineTo(line.B, true, true);
                }
            }
            finally { foreach (var figure in figures.Values) figure.Close(); }
            foreach (var path in paths)
            {
                Pen pen;
                if (!pens.TryGetValue(path.Key, out pen) || pen.Thickness != width)
                {
                    pen = new Pen(path.Key, width) { StartLineCap = PenLineCap.Round, EndLineCap = PenLineCap.Round,
                        LineJoin = PenLineJoin.Round };
                    pen.Freeze();
                    pens[path.Key] = pen;
                }
                dc.DrawGeometry(null, pen, path.Value);
            }
            foreach (var dot in dots) dc.DrawEllipse(dot.Item2, null, dot.Item1, width * .52, width * .52);
        }

        private Brush Fill(AtlasEvidence value, int level, long now)
        {
            const int grey = 0x777985, green = 0x28734C, purple = 0x684A92;
            int from = green, to = green;
            double amount = 0;
            byte opacity = showCells ? (byte)160 : (byte)245;
            switch (mode)
            {
                case AtlasMode.Coverage:
                case AtlasMode.NewTerritory:
                    int shift = 2 * (AtlasGeography.Finest - level);
                    double fraction = (mode == AtlasMode.Coverage ? value.Covered : value.New) / (double)(1L << shift);
                    if (showCells) opacity = (byte)(67 + 115 * Math.Pow(fraction, 0.28));
                    if (mode == AtlasMode.NewTerritory) from = to = 0xBE6718;
                    break;
                case AtlasMode.Activity:
                    if (value.Scans(wifi) < AtlasStore.MinimumScans) { from = to = grey; opacity = showCells ? (byte)83 : (byte)172; break; }
                    from = 0xE0A33C; to = 0xA32137;
                    amount = Math.Log(1 + value.Mean(wifi)) / Math.Log(wifi ? 257 : 129);
                    break;
                case AtlasMode.Frequency:
                    from = 0x699CB1; to = 0x203C81;
                    if (value.Visits == 0) { from = to = grey; break; }
                    amount = Math.Min(1, Math.Log(value.Visits, 64));
                    break;
                case AtlasMode.Recency:
                    if (value.Recent == 0) { from = to = grey; opacity = showCells ? (byte)90 : (byte)172; break; }
                    from = 0x8FBCB2; to = 0x006C67;
                    amount = 1 - Math.Max(0, Math.Min(1, (now - value.Recent) / (365.0 * 86400)));
                    break;
                case AtlasMode.Quality:
                    if (value.Verified + value.Estimated == 0) { from = to = grey; break; }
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

