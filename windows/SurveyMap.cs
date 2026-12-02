using System;
using System.Collections.Generic;
using System.Globalization;
using System.Windows;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SignalRoute
{
    internal sealed class SurveyMap : FrameworkElement
    {
        private const int MaxTileZoom = 19;
        private static readonly Brush Background = Paint("#FFF6DA"), GridLine = Paint("#ECDFBC");
        private static readonly Brush Text = Paint("#29312B");
        private static readonly Brush Route = Paint("#537760"), Selection = Paint("#B56025");
        private static readonly Brush Strong = Paint("#83BF96"), Fair = Paint("#75AFC6"), Weak = Paint("#A99CC6");
        private static readonly Brush Estimated = Paint("#5C5590");
        private static readonly Brush Overlay = Paint("#F4FFF8DF"), MarkerEdge = Paint("#3C473B");
        private static readonly Typeface Font = new Typeface("Segoe UI");
        private readonly StreetTiles tiles;
        private Survey survey;
        private IntelligenceRoute intelligence;
        private readonly Dictionary<string, Pen> intelligencePens = new Dictionary<string, Pen>();
        private Network network;
        private Sample selected;
        private BitmapSource heatmap;
        private double centerX = 0.5, centerY = 0.5, zoom = 2;
        private bool streets, dragging, moved, fitPending;
        private HeatmapMode heatMode;
        private RadioType radio;
        private Point dragStart, lastMouse;
        public event Action<Sample> SamplePicked;
        public event Action<IntelligencePin> IntelligencePicked;
        public event Action<string> TileStatus;
        internal event Action AtlasViewportChanged;

        public SurveyMap() : this(new StreetTiles()) { }

        internal SurveyMap(StreetTiles tiles)
        {
            this.tiles = tiles;
            ClipToBounds = true;
            Cursor = Cursors.Hand;
            tiles.Changed += InvalidateVisual;
            tiles.Status += value => { if (streets && TileStatus != null) TileStatus(value); };
            SizeChanged += (sender, args) =>
            {
                if (fitPending) Fit();
                else if (survey == null && args.PreviousSize.Width == 0) ShowWorld();
                RefreshView();
            };
        }

        public void SetSurvey(Survey data, bool fit = true)
        {
            survey = data;
            network = null;
            selected = null;
            if (fit) Fit();
            else RefreshView();
        }

        public void SetIntelligence(IntelligenceRoute overlay)
        {
            intelligence = overlay;
            InvalidateVisual();
        }

        public void SelectNetwork(Network value)
        {
            network = value;
            selected = network == null ? null : survey.SignalLocation(network);
            if (selected != null)
            {
                Point point = Project(selected);
                bool outside = point.X < 30 || point.Y < 30 || point.X > ActualWidth - 30 || point.Y > ActualHeight - 30;
                if (outside)
                {
                    Point world = World(selected.Latitude, selected.Longitude);
                    centerX = world.X;
                    centerY = world.Y;
                }
            }
            RefreshView();
        }

        public void SetStreets(bool value) { streets = value; InvalidateVisual(); }
        public void SetHeatmap(HeatmapMode value) { heatMode = value; RefreshView(); }
        public void SetRadio(RadioType value)
        {
            radio = value;
            SelectNetwork(null);
        }

        private void RefreshView()
        {
            heatmap = null;
            if (AtlasViewportChanged != null) AtlasViewportChanged();
            InvalidateVisual();
        }

        public void ShowWorld()
        {
            fitPending = false;
            centerX = centerY = 0.5;
            double size = Math.Max(256, Math.Min(ActualWidth, ActualHeight) - 24);
            zoom = Math.Log(size / 256, 2);
            RefreshView();
        }

        public void Fit()
        {
            if (survey == null || survey.MappedSamples.Count == 0) { ShowWorld(); return; }
            if (ActualWidth < 130 || ActualHeight < 130) { fitPending = true; return; }
            fitPending = false;
            var first = survey.MappedSamples[0];
            Point anchor = World(first.Latitude, first.Longitude);
            double minX = anchor.X, maxX = anchor.X, minY = anchor.Y, maxY = anchor.Y;
            foreach (var sample in survey.MappedSamples)
            {
                Point world = World(sample.Latitude, sample.Longitude);
                double x = anchor.X + WrappedDelta(world.X - anchor.X);
                minX = Math.Min(minX, x);
                maxX = Math.Max(maxX, x);
                minY = Math.Min(minY, world.Y);
                maxY = Math.Max(maxY, world.Y);
            }
            centerX = (minX + maxX) / 2;
            centerY = (minY + maxY) / 2;
            double worldScale = Math.Min((ActualWidth - 110) / Math.Max(1e-9, maxX - minX),
                                         (ActualHeight - 120) / Math.Max(1e-9, maxY - minY));
            zoom = Clamp(Math.Log(worldScale / 256, 2), 0, MaxTileZoom - 0.25);
            RefreshView();
        }

        internal void RestoreAtlasView(AtlasPosition position)
        {
            fitPending = false;
            centerX = position.X;
            centerY = position.Y;
            zoom = position.Zoom;
            RefreshView();
        }

        internal AtlasViewport CaptureAtlasView()
        {
            return new AtlasViewport(centerX, centerY, Scale, ActualWidth, ActualHeight);
        }

        internal AtlasCell AtlasCellAt(Point point, int level)
        {
            return AtlasGeography.CellAt(centerX + (point.X - ActualWidth / 2) / Scale,
                centerY + (point.Y - ActualHeight / 2) / Scale, level);
        }

        internal IEnumerable<Rect> AtlasRectangles(AtlasCell cell, int level)
        {
            var northWest = AtlasGeography.Corner(cell.X, cell.Y, level);
            var southEast = AtlasGeography.Corner(cell.X + 1, cell.Y + 1, level);
            Point a = World(northWest.Latitude, northWest.Longitude);
            Point b = World(southEast.Latitude, southEast.Longitude);
            double scale = Scale, width = (b.X - a.X) * scale;
            double x = ActualWidth / 2 + WrappedDelta(a.X - centerX) * scale;
            double y = ActualHeight / 2 + (a.Y - centerY) * scale;
            double height = (b.Y - a.Y) * scale;
            if (y >= ActualHeight || y + height <= 0) yield break;
            double first = x - Math.Ceiling((x + width) / scale) * scale;
            for (double left = first; left < ActualWidth; left += scale)
                if (left + width > 0) yield return new Rect(left, y, width, height);
        }

        internal void FitAtlas(AtlasExtent bounds)
        {
            if (ActualWidth < 130 || ActualHeight < 130) return;
            Point a = World(bounds.NorthWest.Latitude, bounds.NorthWest.Longitude);
            Point b = World(bounds.SouthEast.Latitude, bounds.SouthEast.Longitude);
            centerX = (a.X + b.X) / 2;
            centerX -= Math.Floor(centerX);
            centerY = (a.Y + b.Y) / 2;
            double worldScale = Math.Min((ActualWidth - 90) / Math.Max(1e-9, b.X - a.X),
                (ActualHeight - 90) / Math.Max(1e-9, b.Y - a.Y));
            zoom = Clamp(Math.Log(worldScale / 256, 2), 0, MaxTileZoom - 0.25);
            RefreshView();
        }

        public void ZoomBy(double amount) { ZoomAt(amount, new Point(ActualWidth / 2, ActualHeight / 2)); }

        protected override void OnRender(DrawingContext dc)
        {
            dc.DrawRectangle(Background, null, new Rect(RenderSize));
            DrawGrid(dc);
            if (streets) DrawTiles(dc);
            if (survey != null && survey.MappedSamples.Count > 0)
            {
                if (heatMode != HeatmapMode.Off && survey.PeakDetections(radio) > 0)
                {
                    if (heatmap == null) heatmap = SignalHeatmap.Render(survey, network, radio, heatMode, Project, RenderSize);
                    if (heatmap != null) dc.DrawImage(heatmap, new Rect(RenderSize));
                }
                DrawSurvey(dc);
                if (selected != null) DrawSelection(dc, selected);
            }
            DrawScale(dc);
        }

        private void DrawGrid(DrawingContext dc)
        {
            const double spacing = 60;
            var pen = new Pen(GridLine, 1);
            double originX = (ActualWidth / 2 - centerX * Scale) % spacing;
            double originY = (ActualHeight / 2 - centerY * Scale) % spacing;
            for (double x = originX; x < ActualWidth; x += spacing)
                dc.DrawLine(pen, new Point(x, 0), new Point(x, ActualHeight));
            for (double y = originY; y < ActualHeight; y += spacing)
                dc.DrawLine(pen, new Point(0, y), new Point(ActualWidth, y));
        }

        private void DrawTiles(DrawingContext dc)
        {
            int level = Math.Min(MaxTileZoom, (int)Math.Floor(zoom)), count = 1 << level;
            double size = Scale / count;
            double left = ActualWidth / 2 - centerX * Scale, top = ActualHeight / 2 - centerY * Scale;
            int xStart = (int)Math.Floor(-left / size), xEnd = (int)Math.Ceiling((ActualWidth - left) / size);
            int yStart = Math.Max(0, (int)Math.Floor(-top / size));
            int yEnd = Math.Min(count, (int)Math.Ceiling((ActualHeight - top) / size));
            for (int y = yStart; y < yEnd; ++y)
            {
                for (int x = xStart; x < xEnd; ++x)
                {
                    int wrappedX = (x % count + count) % count;
                    var bounds = new Rect(left + x * size, top + y * size, size + 0.5, size + 0.5);
                    var image = tiles.Get(level, wrappedX, y);
                    if (image == null) image = tiles.FindParent(level, wrappedX, y);
                    if (image != null) dc.DrawImage(image, bounds);
                }
            }
        }

        private void DrawSurvey(DrawingContext dc)
        {
            var verified = new StreamGeometry();
            var estimated = new StreamGeometry();
            using (var verifiedPath = verified.Open())
            using (var estimatedPath = estimated.Open())
            {
                Sample previous = null;
                Point last = new Point();
                foreach (var sample in survey.RouteSamples)
                {
                    Point at = Project(sample);
                    if (previous != null && survey.ContinuesRoute(previous, sample) && Math.Abs(at.X - last.X) <= Scale / 2)
                    {
                        var path = sample.Quality == GpsQuality.Verified && previous.Quality == GpsQuality.Verified
                            ? verifiedPath : estimatedPath;
                        path.BeginFigure(last, false, false);
                        path.LineTo(at, true, false);
                    }
                    previous = sample;
                    last = at;
                }
            }
            bool showHeat = heatMode != HeatmapMode.Off && survey.PeakDetections(radio) > 0;
            dc.DrawGeometry(null, new Pen(Background, showHeat ? 3 : 6), verified);
            dc.DrawGeometry(null, new Pen(Route, showHeat ? 1.75 : 3.5), verified);
            dc.DrawGeometry(null, new Pen(Estimated, showHeat ? 1.65 : 2.25) { DashStyle = DashStyles.Dash }, estimated);
            if (intelligence != null) DrawIntelligenceSegments(dc);
            double radius = MarkerRadius(showHeat);
            double stroke = Clamp(radius * 0.27, 0.65, 1.25);
            var outline = new Pen(MarkerEdge, stroke);
            var estimateOutline = new Pen(network == null ? Estimated : Selection, stroke);
            var visible = new Rect(-8, -8, ActualWidth + 16, ActualHeight + 16);
            if (showHeat && network == null) dc.PushOpacity(0.85);
            foreach (var sample in survey.SignalLocations)
            {
                Point point = Project(sample);
                if (!visible.Contains(point)) continue;
                if (network != null)
                {
                    if (sample.Readings.ContainsKey(network.Key))
                        DrawMarker(dc, sample, point, Selection, outline, estimateOutline, radius + 0.4);
                    continue;
                }
                int best = sample.Strongest(radio);
                if (best == Int32.MinValue) continue;
                var color = best >= -55 ? Strong : best >= -72 ? Fair : Weak;
                DrawMarker(dc, sample, point, color, outline, estimateOutline, radius);
            }
            if (showHeat && network == null) dc.Pop();
            if (intelligence != null)
                foreach (var pin in intelligence.Pins)
                    dc.DrawEllipse(CustardTheme.Gold, new Pen(MarkerEdge, 1), Project(pin.Point), 4, 4);
        }

        private void DrawIntelligenceSegments(DrawingContext dc)
        {
            Sample previous = null;
            Point last = default(Point);
            foreach (var sample in survey.RouteSamples)
            {
                Point current = Project(sample);
                string color;
                if (previous != null && Math.Abs(current.X - last.X) <= Scale / 2 &&
                    intelligence.Colors.TryGetValue(sample, out color))
                {
                    Pen pen;
                    if (!intelligencePens.TryGetValue(color, out pen))
                    {
                        pen = new Pen(Paint(color), 4) { StartLineCap = PenLineCap.Round, EndLineCap = PenLineCap.Round };
                        pen.Freeze();
                        intelligencePens.Add(color, pen);
                    }
                    dc.DrawLine(pen, last, current);
                }
                previous = sample;
                last = current;
            }
        }

        private double MarkerRadius(bool showHeat)
        {
            double radius = Clamp(1.25 + (zoom - 9) * 0.34, 1.25, 4.65);
            return showHeat ? Math.Max(1.1, radius * 0.72) : radius;
        }

        private static void DrawMarker(DrawingContext dc, Sample sample, Point point, Brush fill,
                                       Pen outline, Pen estimateOutline, double radius)
        {
            if (sample.Quality == GpsQuality.Verified)
            {
                dc.DrawEllipse(fill, outline, point, radius, radius);
                return;
            }
            var top = new Point(point.X, point.Y - radius);
            var right = new Point(point.X + radius, point.Y);
            var bottom = new Point(point.X, point.Y + radius);
            var left = new Point(point.X - radius, point.Y);
            dc.DrawLine(estimateOutline, top, right);
            dc.DrawLine(estimateOutline, right, bottom);
            dc.DrawLine(estimateOutline, bottom, left);
            dc.DrawLine(estimateOutline, left, top);
        }

        private void DrawSelection(DrawingContext dc, Sample sample)
        {
            Point point = Project(sample);
            if (!(new Rect(RenderSize)).Contains(point)) return;
            double radius = MarkerRadius(heatMode != HeatmapMode.Off && survey.PeakDetections(radio) > 0) + 3;
            dc.DrawEllipse(null, new Pen(Background, 3), point, radius, radius);
            dc.DrawEllipse(null, new Pen(Selection, 1.5), point, radius, radius);
            Reading match;
            int count = sample.CountOf(radio);
            string label = network != null && heatMode != HeatmapMode.DetectionCount && sample.Readings.TryGetValue(network.Key, out match)
                ? Survey.RadioName(match.Radio) + "  ·  " + match.Rssi + " dBm"
                : count + (count == 1 ? " detection" : " detections");
            label += "  ·  " + Survey.QualityName(sample.Quality);
            double width = TextSize(label, 12, Text).Width + 18;
            double x = Clamp(point.X - width / 2, 4, Math.Max(4, ActualWidth - width - 4));
            double y = point.Y >= 43 ? point.Y - 38 : point.Y + 13;
            dc.DrawRoundedRectangle(Overlay, new Pen(Selection, 1), new Rect(x, y, width, 25), 4, 4);
            TextAt(dc, label, new Point(x + 9, y + 4), 12, Text);
        }

        private void DrawScale(DrawingContext dc)
        {
            double cosLatitude = 1 / Math.Cosh(Math.PI * (1 - 2 * centerY));
            double metersPerPixel = 40075017 * cosLatitude / Scale;
            double target = metersPerPixel * 90;
            double magnitude = Math.Pow(10, Math.Floor(Math.Log10(target)));
            double rounded = (target >= 5 * magnitude ? 5 : target >= 2 * magnitude ? 2 : 1) * magnitude;
            double y = ActualHeight - 13, end = 19 + rounded / metersPerPixel;
            dc.DrawRoundedRectangle(Overlay, null, new Rect(13, y - 21, Math.Max(69, end - 5), 25), 4, 4);
            var pen = new Pen(Text, 1);
            dc.DrawLine(pen, new Point(19, y), new Point(end, y));
            dc.DrawLine(pen, new Point(19, y - 4), new Point(19, y));
            dc.DrawLine(pen, new Point(end, y - 4), new Point(end, y));
            string label = rounded >= 1000 ? (rounded / 1000).ToString("0.#") + " km" : rounded.ToString("0.#") + " m";
            TextAt(dc, label, new Point(19, y - 20), 11, Text);
        }

        protected override void OnMouseWheel(MouseWheelEventArgs e)
        {
            ZoomAt(e.Delta / 120.0 * 0.5, e.GetPosition(this));
            e.Handled = true;
        }

        protected override void OnMouseLeftButtonDown(MouseButtonEventArgs e)
        {
            dragStart = lastMouse = e.GetPosition(this);
            dragging = CaptureMouse();
            moved = false;
            e.Handled = true;
        }

        protected override void OnMouseMove(MouseEventArgs e)
        {
            if (!dragging) return;
            Point point = e.GetPosition(this);
            moved |= (point - dragStart).Length > 3;
            if (!moved) return;
            Vector delta = point - lastMouse;
            double x = centerX - delta.X / Scale;
            centerX = x - Math.Floor(x);
            centerY = Clamp(centerY - delta.Y / Scale, 0, 1);
            lastMouse = point;
            RefreshView();
        }

        protected override void OnMouseLeftButtonUp(MouseButtonEventArgs e)
        {
            if (!dragging) return;
            dragging = false;
            ReleaseMouseCapture();
            if (!moved) Pick(e.GetPosition(this));
            e.Handled = true;
        }

        protected override void OnLostMouseCapture(MouseEventArgs e) { dragging = false; }

        private void Pick(Point point)
        {
            if (survey == null) return;
            if (intelligence != null && IntelligencePicked != null)
            {
                IntelligencePin closest = null;
                double pinDistance = 9 * 9;
                foreach (var pin in intelligence.Pins)
                {
                    double distance = (Project(pin.Point) - point).LengthSquared;
                    if (distance > pinDistance) continue;
                    closest = pin;
                    pinDistance = distance;
                }
                if (closest != null) { IntelligencePicked(closest); return; }
            }
            selected = null;
            double best = 12 * 12;
            foreach (var sample in survey.SignalLocations)
            {
                if (network != null ? !sample.Readings.ContainsKey(network.Key) : sample.CountOf(radio) == 0) continue;
                double distance = (Project(sample) - point).LengthSquared;
                if (distance <= best)
                {
                    selected = sample;
                    best = distance;
                }
            }
            if (SamplePicked != null) SamplePicked(selected);
            InvalidateVisual();
        }

        private void ZoomAt(double amount, Point at)
        {
            double previous = Scale;
            zoom = Clamp(zoom + amount, 0, MaxTileZoom);
            double shift = 1 / previous - 1 / Scale;
            double x = centerX + (at.X - ActualWidth / 2) * shift;
            centerX = x - Math.Floor(x);
            centerY = Clamp(centerY + (at.Y - ActualHeight / 2) * shift, 0, 1);
            RefreshView();
        }

        private double Scale { get { return 256 * Math.Pow(2, zoom); } }
        private Point Project(Sample sample)
        {
            return Project(sample.Position);
        }

        private Point Project(Coordinates position)
        {
            Point world = World(position.Latitude, position.Longitude);
            return new Point(ActualWidth / 2 + WrappedDelta(world.X - centerX) * Scale,
                             ActualHeight / 2 + (world.Y - centerY) * Scale);
        }

        internal static Point World(double lat, double lon)
        {
            double sine = Math.Sin(Clamp(lat, -85.05113, 85.05113) * Math.PI / 180);
            return new Point((lon + 180) / 360, 0.5 - Math.Log((1 + sine) / (1 - sine)) / (4 * Math.PI));
        }

        private static double WrappedDelta(double delta) { return delta - Math.Floor(delta + 0.5); }
        private static double Clamp(double value, double min, double max) { return Math.Min(max, Math.Max(min, value)); }

        private void TextAt(DrawingContext dc, string text, Point point, double size, Brush brush)
        {
            dc.DrawText(TextSize(text, size, brush), point);
        }

        private FormattedText TextSize(string text, double size, Brush brush)
        {
            return new FormattedText(text, CultureInfo.CurrentUICulture, FlowDirection.LeftToRight,
                                     Font, size, brush, VisualTreeHelper.GetDpi(this).PixelsPerDip);
        }

        internal static Brush Paint(string hex)
        {
            var brush = (Brush)new BrushConverter().ConvertFromInvariantString(hex);
            brush.Freeze();
            return brush;
        }
    }
}
