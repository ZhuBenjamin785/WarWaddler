using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Globalization;
using System.Linq;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Data;
using System.Windows.Input;
using System.Windows.Media;

namespace SignalRoute
{
    internal static class IntelligenceWidgets
    {
        public static TextBlock Text(string text, double size = 13, bool strong = false)
        {
            return new TextBlock { Text = text, FontSize = size, Foreground = strong ? CustardTheme.Ink : CustardTheme.Muted,
                FontWeight = strong ? FontWeights.SemiBold : FontWeights.Normal, TextWrapping = TextWrapping.Wrap };
        }

        public static Button Button(string text, Action action, bool primary = false)
        {
            var button = new Button { Content = text, Background = primary ? CustardTheme.Gold : CustardTheme.Paper,
                BorderBrush = CustardTheme.Border, Template = CustardTheme.Button, Foreground = CustardTheme.Ink,
                Padding = new Thickness(11, 6, 11, 6), Margin = new Thickness(0, 0, 7, 5), MinHeight = 31 };
            button.Click += (sender, args) => action();
            return button;
        }

        public static Border Card(UIElement child)
        {
            return new Border { Child = child, Background = CustardTheme.Paper, BorderBrush = CustardTheme.Border,
                BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(7), Padding = new Thickness(12),
                Margin = new Thickness(0, 0, 8, 8) };
        }

        public static ComboBox Choice(string name, IEnumerable<string> items, int selected = 0)
        {
            var choice = new ComboBox { ItemsSource = items.ToArray(), SelectedIndex = selected, MinWidth = 90,
                MaxDropDownHeight = 280, Margin = new Thickness(0, 0, 10, 5) };
            AutomationProperties.SetName(choice, name);
            return choice;
        }

        public static void Heading(Panel parent, string title, string note = null)
        {
            var label = Text(title, 18, true);
            label.Margin = new Thickness(0, 12, 0, 6);
            parent.Children.Add(label);
            if (note != null)
            {
                var description = Text(note, 12);
                description.Margin = new Thickness(0, 0, 0, 8);
                parent.Children.Add(description);
            }
        }

        public static void Metric(Panel panel, string title, string value, string tooltip = null)
        {
            var stack = new StackPanel { MinWidth = 135 };
            stack.Children.Add(Text(title, 12));
            stack.Children.Add(Text(value, 19, true));
            var card = Card(stack);
            card.ToolTip = tooltip;
            panel.Children.Add(card);
        }

        public static void Labeled(Panel panel, string label, FrameworkElement control)
        {
            var stack = new StackPanel { Margin = new Thickness(0, 2, 5, 0) };
            stack.Children.Add(Text(label, 11));
            stack.Children.Add(control);
            panel.Children.Add(stack);
        }

        public static void Bars(Panel parent, string title, IEnumerable<KeyValuePair<string, double>> values, string unit = "")
        {
            var panel = new StackPanel { Width = 260 };
            panel.Children.Add(Text(title, 14, true));
            var results = values.Take(7).ToArray();
            if (results.Length == 0) panel.Children.Add(Text("Unavailable", 12));
            double scale = results.Select(entry => entry.Value).DefaultIfEmpty(1).Max();
            foreach (var item in results)
            {
                var label = Text(item.Key + "  ·  " + item.Value.ToString("0.##") + unit, 12);
                var progress = new ProgressBar { Height = 6, Maximum = Math.Max(scale, 1), Value = item.Value,
                    Foreground = SurveyMap.Paint(Palette.Profile(item.Key.Split(' ')[0])), Background = CustardTheme.Background };
                label.Margin = new Thickness(0, 7, 0, 1);
                panel.Children.Add(label);
                panel.Children.Add(progress);
                AutomationProperties.SetName(progress, label.Text);
            }
            parent.Children.Add(Card(panel));
        }

        public static void Table(Panel parent, IEnumerable<CenterRow> data, string[] columns,
                                 Action<CenterRow> picked = null, double height = 275)
        {
            var rows = data.ToArray();
            if (rows.Length == 0) { parent.Children.Add(Text("No records match this view.")); return; }
            const int pageSize = 250;
            var actions = new WrapPanel();
            var search = new TextBox { Width = 200, Margin = new Thickness(0, 0, 8, 5), Padding = new Thickness(5),
                ToolTip = "Search all rows in this table before pagination." };
            AutomationProperties.SetName(search, "Search table");
            actions.Children.Add(search);
            int page = 0;
            var countLabel = Text("", 12);
            var grid = new DataGrid { Height = height, AutoGenerateColumns = false, CanUserSortColumns = true,
                SelectionMode = DataGridSelectionMode.Single, IsReadOnly = true, CanUserAddRows = false,
                EnableRowVirtualization = true, EnableColumnVirtualization = true, GridLinesVisibility = DataGridGridLinesVisibility.Horizontal,
                RowBackground = CustardTheme.Paper, AlternatingRowBackground = CustardTheme.Background,
                Background = CustardTheme.Paper, BorderBrush = CustardTheme.Border, Margin = new Thickness(0, 0, 0, 8) };
            for (int i = 0; i < columns.Length; ++i)
                grid.Columns.Add(new DataGridTextColumn { Header = columns[i], Binding = new Binding("Cells[" + i + "]"),
                    MinWidth = 90, MaxWidth = 360, SortMemberPath = i.ToString(CultureInfo.InvariantCulture) });
            CenterRow[] matching = rows;
            int sortColumn = -1;
            ListSortDirection direction = ListSortDirection.Ascending;
            Action refresh = () =>
            {
                page = Math.Max(0, Math.Min(page, (matching.Length - 1) / pageSize));
                grid.ItemsSource = matching.Skip(page * pageSize).Take(pageSize).ToArray();
                countLabel.Text = matching.Length.ToString("N0") + " rows · Page " + (page + 1) + " of " +
                    Math.Max(1, (matching.Length + pageSize - 1) / pageSize);
            };
            Action filter = () =>
            {
                string query = search.Text.Trim();
                IEnumerable<CenterRow> found = query.Length == 0 ? rows : rows.Where(row =>
                    row.Cells.Any(value => value != null && value.IndexOf(query, StringComparison.OrdinalIgnoreCase) >= 0));
                if (sortColumn >= 0)
                {
                    Func<CenterRow, string> value = row => row.Cells[sortColumn];
                    var comparer = CenterValueComparer.Instance;
                    found = direction == ListSortDirection.Ascending ? found.OrderBy(value, comparer) : found.OrderByDescending(value, comparer);
                }
                matching = found.ToArray();
                page = 0;
                refresh();
            };
            var debounce = new System.Windows.Threading.DispatcherTimer { Interval = TimeSpan.FromMilliseconds(240) };
            debounce.Tick += (sender, args) => { debounce.Stop(); filter(); };
            search.TextChanged += (sender, args) => { debounce.Stop(); debounce.Start(); };
            search.Unloaded += (sender, args) => debounce.Stop();
            grid.Sorting += (sender, args) =>
            {
                args.Handled = true;
                var column = args.Column;
                sortColumn = Int32.Parse(column.SortMemberPath, CultureInfo.InvariantCulture);
                direction = column.SortDirection == ListSortDirection.Ascending ? ListSortDirection.Descending : ListSortDirection.Ascending;
                foreach (var other in grid.Columns) other.SortDirection = null;
                column.SortDirection = direction;
                filter();
            };
            if (picked != null) grid.SelectionChanged += (sender, args) =>
            {
                var row = grid.SelectedItem as CenterRow;
                if (row != null) picked(row);
            };
            actions.Children.Add(Button("Previous", () => { --page; refresh(); }));
            actions.Children.Add(Button("Next", () => { ++page; refresh(); }));
            actions.Children.Add(countLabel);
            parent.Children.Add(actions);
            parent.Children.Add(grid);
            refresh();
        }

        private sealed class CenterValueComparer : IComparer<string>
        {
            public static readonly CenterValueComparer Instance = new CenterValueComparer();
            public int Compare(string a, string b)
            {
                if (a == b) return 0;
                double first, second;
                var culture = CultureInfo.CurrentCulture;
                if (Double.TryParse(a, NumberStyles.Float | NumberStyles.AllowThousands, culture, out first) &&
                    Double.TryParse(b, NumberStyles.Float | NumberStyles.AllowThousands, culture, out second))
                    return first.CompareTo(second);
                return StringComparer.CurrentCultureIgnoreCase.Compare(a, b);
            }
        }
    }

    internal sealed class CenterRow
    {
        public string[] Cells { get; private set; }
        public DiagnosticRow Record { get; private set; }
        public CenterRow(params string[] cells) { Cells = cells; }
        public CenterRow(DiagnosticRow row, params string[] cells) : this(cells) { Record = row; }
    }

    internal sealed class IntelligenceTimeline : FrameworkElement
    {
        private readonly uint extent;
        private readonly Track[] tracks;
        private readonly Action<DiagnosticRow> picked;
        private uint? cursor;
        private const double Left = 115, Right = 27, Top = 15, Lane = 39;
        private static readonly Typeface Font = new Typeface("Segoe UI");
        private readonly Pen grid = new Pen(CustardTheme.Border, 1);
        private readonly Pen cursorPen = new Pen(CustardTheme.Ink, 1);

        public IntelligenceTimeline(uint extent, Track[] tracks, Action<DiagnosticRow> picked)
        {
            this.extent = Math.Max(1u, extent); this.tracks = tracks; this.picked = picked;
            Height = Top * 2 + Lane * tracks.Length + 15;
            Cursor = Cursors.Cross;
            Focusable = true;
            AutomationProperties.SetName(this, "Elapsed-time timeline. Use arrow keys to inspect events, or select an event in the table.");
            ToolTip = "Click a timeline lane to inspect the nearest event in time. Left and right arrows step through events.";
        }

        public void Select(uint elapsed)
        {
            cursor = elapsed;
            InvalidateVisual();
        }

        protected override void OnRender(DrawingContext dc)
        {
            base.OnRender(dc);
            double width = Math.Max(1, ActualWidth - Left - Right);
            dc.DrawRectangle(CustardTheme.Paper, null, new Rect(0, 0, ActualWidth, ActualHeight));
            for (int tick = 0; tick <= 4; ++tick)
            {
                double x = Left + width * tick / 4.0;
                dc.DrawLine(grid, new Point(x, Top), new Point(x, Top + tracks.Length * Lane));
                Caption(dc, IntelligenceView.Elapsed((uint)((ulong)extent * (uint)tick / 4)).Split('.')[0],
                    Math.Max(Left, x - 18), Height - 23);
            }
            for (int i = 0; i < tracks.Length; ++i)
            {
                Track track = tracks[i];
                double baseY = Top + i * Lane;
                Caption(dc, track.Title, 4, baseY + 10);
                dc.DrawLine(grid, new Point(Left, baseY + Lane), new Point(ActualWidth - Right, baseY + Lane));
                if (track.Points.Length == 0) Caption(dc, "Unavailable", Left + 6, baseY + 10);
                Point? previous = null;
                uint previousElapsed = 0;
                foreach (var item in track.Visible)
                {
                    double x = Left + width * item.Row.Elapsed / extent;
                    double y = baseY + Lane - 5 - (Lane - 10) * Math.Max(0, Math.Min(1, item.Fraction));
                    var point = new Point(x, y);
                    if (track.Color == null)
                    {
                        if (previous.HasValue && item.Row.Elapsed - previousElapsed <= track.MaxGap)
                            dc.DrawLine(track.Pen, previous.Value, point);
                        dc.DrawEllipse(track.Pen.Brush, null, point, 2.6, 2.6);
                    }
                    else dc.DrawEllipse(track.Brushes[item.Color], null, point, 3.1, 3.1);
                    previous = point;
                    previousElapsed = item.Row.Elapsed;
                }
            }
            if (cursor.HasValue)
            {
                double x = Left + width * cursor.Value / extent;
                dc.DrawLine(cursorPen, new Point(x, Top), new Point(x, Top + tracks.Length * Lane));
            }
        }

        private void Caption(DrawingContext dc, string text, double x, double y)
        {
            dc.DrawText(new FormattedText(text, CultureInfo.CurrentCulture, FlowDirection.LeftToRight,
                Font, 11, CustardTheme.Muted, VisualTreeHelper.GetDpi(this).PixelsPerDip), new Point(x, y));
        }

        protected override void OnMouseLeftButtonDown(MouseButtonEventArgs e)
        {
            Focus();
            var point = e.GetPosition(this);
            int index = (int)Math.Floor((point.Y - Top) / Lane);
            if (index < 0 || index >= tracks.Length) return;
            uint elapsed = (uint)(Math.Max(0, Math.Min(1, (point.X - Left) / Math.Max(1, ActualWidth - Left - Right))) * extent);
            var points = tracks[index].Points;
            if (points.Length == 0) return;
            int low = 0, high = points.Length;
            while (low < high)
            {
                int mid = low + (high - low) / 2;
                if (points[mid].Row.Elapsed < elapsed) low = mid + 1;
                else high = mid;
            }
            if (low == points.Length || (low > 0 && elapsed - points[low - 1].Row.Elapsed < points[low].Row.Elapsed - elapsed)) --low;
            Pick(points[low].Row);
        }

        protected override void OnKeyDown(KeyEventArgs e)
        {
            if (e.Key != Key.Left && e.Key != Key.Right) { base.OnKeyDown(e); return; }
            var rows = tracks.SelectMany(track => track.Points).Select(point => point.Row);
            var row = e.Key == Key.Right ? rows.Where(item => !cursor.HasValue || item.Elapsed > cursor.Value).OrderBy(item => item.Elapsed).FirstOrDefault() :
                rows.Where(item => !cursor.HasValue || item.Elapsed < cursor.Value).OrderByDescending(item => item.Elapsed).FirstOrDefault();
            if (row != null) Pick(row);
            e.Handled = true;
        }

        private void Pick(DiagnosticRow selected)
        {
            Select(selected.Elapsed);
            picked(selected);
        }

        internal sealed class Track
        {
            public readonly string Title;
            public readonly PointRecord[] Points, Visible;
            public readonly Func<DiagnosticRow, string> Color;
            public readonly Pen Pen = new Pen(CustardTheme.Olive, 1.5);
            public readonly Dictionary<string, Brush> Brushes = new Dictionary<string, Brush>();
            public readonly uint MaxGap;

            public Track(string title, IEnumerable<DiagnosticRow> rows, Func<DiagnosticRow, double?> measure,
                         Func<DiagnosticRow, string> color = null, uint maxGap = 25000, double? scale = null)
            {
                Title = title; Color = color; MaxGap = maxGap;
                Points = rows.Select(row => new { Row = row, Measure = measure(row) }).Where(point => point.Measure.HasValue)
                    .OrderBy(point => point.Row.Elapsed).Select(point => new PointRecord { Row = point.Row,
                        Fraction = point.Measure.Value, Color = color == null ? null : color(point.Row) }).ToArray();
                double divisor = scale ?? Math.Max(1, Points.Select(point => point.Fraction).DefaultIfEmpty(1).Max());
                int step = Math.Max(1, (Points.Length + 799) / 800);
                Visible = Points.Where((point, i) => i % step == 0 || i == Points.Length - 1)
                    .Select(point => new PointRecord { Row = point.Row, Fraction = point.Fraction / divisor, Color = point.Color }).ToArray();
                if (color != null)
                    foreach (string hue in Visible.Select(point => point.Color).Distinct()) Brushes.Add(hue, SurveyMap.Paint(hue));
            }

            internal struct PointRecord { public DiagnosticRow Row; public double Fraction; public string Color; }
        }
    }
}
