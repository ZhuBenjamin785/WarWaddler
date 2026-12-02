using Microsoft.Win32;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;

namespace SignalRoute
{
    internal enum AtlasMode { Coverage, Activity, Frequency, Recency, Quality, NewTerritory }

    internal sealed class AtlasWindow : Window
    {
        private static readonly string[] Labels = { "Coverage", "Normalized radio activity", "Survey frequency",
            "Recency", "Evidence quality", "Newly surveyed territory" };
        private static readonly string[] Legends = {
            "Green shows sampled ground cells. Repeated visits do not add area.",
            "Amber → red shows more detections per complete scan. Grey means fewer than 3 comparable scans.",
            "Blue gets darker as more distinct outings contribute.",
            "Pale → dark teal shows older → newer coverage. Grey indicates an unknown recording date.",
            "Purple → green shows estimated → verified GPS evidence.",
            "Gold shows cells first added by this outing. In All outings, gold refers to the latest outing."
        };
        private readonly SurveyMap map = new SurveyMap();
        private readonly AtlasLayer layer;
        private readonly ComboBox scopes, modes, radios, outings;
        private readonly TextBlock summary, legend, details, status;
        private readonly Button open, fit, import;
        private readonly DispatcherTimer refresh = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(85) };
        private readonly CancellationTokenSource lifetime = new CancellationTokenSource();
        private CancellationTokenSource request;
        private AtlasStore store;
        private List<AtlasOuting> library = new List<AtlasOuting>();
        private bool rebuilding, importing;
        private string summaryScope;
        private AtlasEvidence aggregate;
        private AtlasMode Mode { get { return (AtlasMode)modes.SelectedIndex; } }
        private AtlasOuting Outing { get { return outings.SelectedItem as AtlasOuting; } }
        internal AtlasOuting SelectedOriginal { get; private set; }
        internal string SelectedPath { get; private set; }

        internal AtlasWindow(string currentRecording)
        {
            Title = "WarWaddler Atlas";
            Width = 1130; Height = 780; MinWidth = 740; MinHeight = 510;
            WindowStartupLocation = WindowStartupLocation.CenterOwner;
            Background = CustardTheme.Background;
            FontFamily = new FontFamily("Segoe UI");
            FontSize = 14;
            var root = new DockPanel { Margin = new Thickness(16) };
            Content = root;

            var header = new StackPanel { Margin = new Thickness(0, 0, 0, 8) };
            DockPanel.SetDock(header, Dock.Top);
            root.Children.Add(header);
            header.Children.Add(new TextBlock { Text = Title, FontSize = 28, FontWeight = FontWeights.SemiBold,
                Foreground = CustardTheme.Ink, Margin = new Thickness(0, 0, 0, 8) });
            var filters = new WrapPanel();
            header.Children.Add(filters);
            scopes = Picker(filters, "Outing scope", 138, "All outings", "Selected outing", "Latest outing");
            outings = Picker(filters, "Recording", 280);
            modes = Picker(filters, "Atlas layer", 194, Labels);
            radios = Picker(filters, "Comparable radio", 124, "Wi-Fi", "Bluetooth LE");
            import = Button(filters, "Import CSVs", ImportFiles);
            open = Button(filters, "Open outing", OpenOuting);

            var footer = new StackPanel { Margin = new Thickness(0, 8, 0, 0) };
            DockPanel.SetDock(footer, Dock.Bottom);
            root.Children.Add(footer);
            summary = Footer(footer, true); legend = Footer(footer, false);
            details = Footer(footer, false); status = Footer(footer, false);

            var controls = new WrapPanel { Margin = new Thickness(0, 0, 0, 6) };
            DockPanel.SetDock(controls, Dock.Top);
            root.Children.Add(controls);
            var basemap = new CheckBox { Content = "Basemap", IsChecked = true, Foreground = CustardTheme.Ink,
                VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(3, 0, 10, 4) };
            controls.Children.Add(basemap);
            Button(controls, "−", () => map.ZoomBy(-0.5)).ToolTip = "Zoom out";
            Button(controls, "+", () => map.ZoomBy(0.5)).ToolTip = "Zoom in";
            Button(controls, "World", map.ShowWorld);
            fit = Button(controls, "Fit Atlas", FitAtlas);
            var attribution = new TextBlock { Margin = new Thickness(10, 3, 0, 0) };
            var osm = new Hyperlink(new Run("© OpenStreetMap contributors")) {
                NavigateUri = new Uri("https://www.openstreetmap.org/copyright"), Foreground = CustardTheme.Olive };
            osm.RequestNavigate += (sender, args) =>
            {
                try { System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(args.Uri.AbsoluteUri)
                    { UseShellExecute = true }); }
                catch (System.ComponentModel.Win32Exception) { status.Text = "OpenStreetMap attribution could not be opened."; }
                args.Handled = true;
            };
            attribution.Inlines.Add(osm);
            controls.Children.Add(attribution);
            basemap.Checked += (sender, args) => { map.SetStreets(true); attribution.Visibility = Visibility.Visible; };
            basemap.Unchecked += (sender, args) => { map.SetStreets(false); attribution.Visibility = Visibility.Hidden; };
            map.SetStreets(true);

            var surface = new Grid();
            root.Children.Add(new Border { BorderBrush = CustardTheme.Border, BorderThickness = new Thickness(1),
                ClipToBounds = true, Child = surface });
            surface.Children.Add(map);
            layer = new AtlasLayer(map);
            surface.Children.Add(layer);

            scopes.SelectionChanged += ChangeScope; outings.SelectionChanged += ChangeScope;
            modes.SelectionChanged += ChangeScope; radios.SelectionChanged += ChangeScope;
            map.AtlasViewportChanged += ScheduleRefresh;
            map.MouseMove += (sender, args) => DescribePoint(args.GetPosition(map));
            map.MouseLeave += (sender, args) => DescribePoint(null);
            refresh.Tick += (sender, args) => { refresh.Stop(); RefreshMap(); };
            Loaded += (sender, args) => Initialize(currentRecording);
            Closed += (sender, args) =>
            {
                refresh.Stop(); lifetime.Cancel();
                if (request != null) request.Cancel();
            };
            UpdateControls();
        }

        private async void Initialize(string currentRecording)
        {
            status.Text = "Opening the local Atlas library…";
            try
            {
                store = await Task.Run(() => new AtlasStore(Path.Combine(UserStorage.Root, "Atlas")), lifetime.Token);
                if (lifetime.IsCancellationRequested) return;
                await ReloadLibrary();
                var files = await Task.Run(() => Directory.Exists(UserStorage.Recordings) ?
                    Directory.EnumerateFiles(UserStorage.Recordings, "*.csv").OrderBy(File.GetLastWriteTimeUtc).ToList() :
                    new List<string>(), lifetime.Token);
                if (currentRecording != null && File.Exists(currentRecording)) files.Add(currentRecording);
                if (files.Count != 0) await ImportBatch(files.ToArray());
                else status.Text = library.Count == 0 ? "Import a recording to begin." : "";
                if (library.Count != 0 && !lifetime.IsCancellationRequested) FitAtlas();
            }
            catch (OperationCanceledException) { }
            catch (Exception error) { Report(error); }
        }

        private async Task ReloadLibrary()
        {
            var selected = Outing;
            var loaded = await Task.Run(() => store.Outings(), lifetime.Token);
            if (lifetime.IsCancellationRequested) return;
            library = loaded;
            rebuilding = true;
            outings.ItemsSource = library;
            outings.SelectedItem = selected == null ? library.FirstOrDefault() :
                (library.FirstOrDefault(item => item.Id == selected.Id) ?? library.FirstOrDefault());
            rebuilding = false;
            ChangeScope(null, null);
        }

        private async void ImportFiles()
        {
            var dialog = new OpenFileDialog { Filter = "WarWaddler recordings (*.csv)|*.csv",
                Multiselect = true, CheckFileExists = true };
            if (Directory.Exists(UserStorage.Recordings)) dialog.InitialDirectory = UserStorage.Recordings;
            if (dialog.ShowDialog(this) == true) await ImportBatch(dialog.FileNames);
        }

        private async Task ImportBatch(string[] files)
        {
            if (importing || lifetime.IsCancellationRequested) return;
            importing = true;
            UpdateControls();
            status.Text = "Checking " + files.Length.ToString("N0") + " recordings…";
            int added = 0, skipped = 0, unreadable = 0;
            try
            {
                var token = lifetime.Token;
                var progress = new Progress<int>(count =>
                {
                    if (importing && !token.IsCancellationRequested)
                        status.Text = String.Format("Checking recordings {0:N0}/{1:N0}…", count, files.Length);
                });
                await Task.Run(() =>
                {
                    for (int i = 0; i < files.Length; ++i)
                    {
                        token.ThrowIfCancellationRequested();
                        try { if (store.Import(files[i], token)) ++added; else ++skipped; }
                        catch (InvalidDataException) { ++skipped; }
                        catch (UnauthorizedAccessException) { ++unreadable; }
                        catch (IOException error)
                        {
                            if (error.Message.StartsWith("Atlas database", StringComparison.Ordinal)) throw;
                            ++unreadable;
                        }
                        if (i % 20 == 0 || i + 1 == files.Length) ((IProgress<int>)progress).Report(i + 1);
                    }
                }, token);
                if (token.IsCancellationRequested) return;
                await ReloadLibrary();
                status.Text = String.Format("{0:N0} added · {1:N0} already indexed or not recording CSVs · {2:N0} unreadable",
                    added, skipped, unreadable);
            }
            catch (OperationCanceledException) { }
            catch (Exception error) { Report(error); }
            finally { importing = false; if (!lifetime.IsCancellationRequested) UpdateControls(); }
        }

        private void OpenOuting()
        {
            var outing = scopes.SelectedIndex == 2 ? library.FirstOrDefault() : Outing;
            if (outing == null) return;
            SelectedPath = store.Original(outing);
            if (!File.Exists(SelectedPath)) { status.Text = "The archived CSV is unavailable."; return; }
            SelectedOriginal = outing;
            DialogResult = true;
        }

        private async void FitAtlas()
        {
            if (store == null) return;
            try
            {
                var bounds = await Task.Run(() => store.Extent(""), lifetime.Token);
                if (lifetime.IsCancellationRequested) return;
                if (bounds.HasValue) map.FitAtlas(bounds.Value);
                else { map.ShowWorld(); status.Text = "Atlas has no located coverage yet."; }
            }
            catch (OperationCanceledException) { }
            catch (Exception error) { Report(error); }
        }

        private string Scope(bool newTerritory)
        {
            var outing = scopes.SelectedIndex == 1 ? Outing : library.FirstOrDefault();
            if (scopes.SelectedIndex == 0 && !newTerritory) return "";
            return outing == null ? "" : outing.Id;
        }

        private void ChangeScope(object sender, SelectionChangedEventArgs args)
        {
            if (rebuilding) return;
            summaryScope = null;
            layer.SetView(null, Mode, radios.SelectedIndex != 1);
            UpdateControls();
            ScheduleRefresh();
        }

        private void UpdateControls()
        {
            bool ready = store != null;
            import.IsEnabled = ready && !importing;
            outings.IsEnabled = ready && library.Count != 0 && scopes.SelectedIndex != 2;
            open.IsEnabled = ready && (scopes.SelectedIndex == 2 ? library.Count != 0 : Outing != null);
            fit.IsEnabled = ready && library.Count != 0;
            radios.IsEnabled = Mode == AtlasMode.Activity;
            legend.Text = Legends[(int)Mode];
        }

        private void ScheduleRefresh()
        {
            if (store == null || lifetime.IsCancellationRequested) return;
            if (request != null) request.Cancel();
            layer.InvalidateVisual();
            refresh.Stop(); refresh.Start();
        }

        private async void RefreshMap()
        {
            var viewport = map.CaptureAtlasView();
            if (viewport.Width < 1 || viewport.Height < 1) return;
            var pending = CancellationTokenSource.CreateLinkedTokenSource(lifetime.Token);
            request = pending;
            string scope = Scope(false);
            string viewScope = Scope(Mode == AtlasMode.NewTerritory);
            bool readSummary = summaryScope != scope;
            try
            {
                var data = await Task.Run(() => Tuple.Create(store.Query(viewScope, viewport, pending.Token),
                    readSummary ? store.Summary(scope) : default(AtlasEvidence)), pending.Token);
                if (pending.IsCancellationRequested) return;
                if (readSummary) { aggregate = data.Item2; summaryScope = scope; }
                layer.SetView(data.Item1, Mode, radios.SelectedIndex != 1);
                int missing = scope.Length == 0 ? library.Count(item => item.Exposure == 0) :
                    library.Count(item => item.Id == scope && item.Exposure == 0);
                summary.Text = String.Format("{0:N0} outings · {1:N2} km² sampled · {2:N0} mapped CSV observations · " +
                    "{3:N0} outings without comparable scans", scope.Length == 0 ? library.Count : 1,
                    aggregate.Covered * AtlasGeography.SquareKm(AtlasGeography.Finest), aggregate.Observations, missing);
                DescribePoint(map.IsMouseOver ? Mouse.GetPosition(map) : (Point?)null);
            }
            catch (OperationCanceledException) { }
            catch (Exception error) { if (!pending.IsCancellationRequested) Report(error); }
            finally
            {
                if (ReferenceEquals(request, pending)) request = null;
                pending.Dispose();
            }
        }

        private void DescribePoint(Point? point)
        {
            AtlasEvidence value;
            if (!point.HasValue || !layer.TryAt(point.Value, out value))
            {
                details.Text = "Hover over a cell for its evidence. Locations represent the receiver.";
                return;
            }
            string date = value.Recent > 0 ? DateTimeOffset.FromUnixTimeSeconds(value.Recent).ToLocalTime().ToString("yyyy-MM-dd") : "unknown";
            details.Text = String.Format("{0:N0} contributing outings · {1:N0} mapped CSV observations · " +
                "{2:N0} verified / {3:N0} estimated positions · Last seen {4}",
                value.Visits, value.Observations, value.Verified, value.Estimated, date);
            if (Mode != AtlasMode.Activity) return;
            bool wifi = radios.SelectedIndex != 1;
            details.Text += String.Format(" · {0:N0} comparable scans", value.Scans(wifi));
            if (value.Scans(wifi) >= AtlasStore.MinimumScans)
                details.Text += String.Format(" · {0:N1} detections per scan · SD {1:N1}", value.Mean(wifi), value.Deviation(wifi));
        }

        private void Report(Exception error)
        {
            status.Text = "Atlas could not finish. " + error.Message;
            UserStorage.Log("Atlas", error.GetType().Name);
        }

        private static ComboBox Picker(Panel parent, string name, double width, params string[] choices)
        {
            var control = new ComboBox { Width = width, MinHeight = 30, Margin = new Thickness(0, 0, 6, 5),
                Background = CustardTheme.Paper, BorderBrush = CustardTheme.Border, ToolTip = name };
            System.Windows.Automation.AutomationProperties.SetName(control, name);
            foreach (string choice in choices) control.Items.Add(choice);
            if (choices.Length > 0) control.SelectedIndex = 0;
            parent.Children.Add(control);
            return control;
        }

        private static Button Button(Panel parent, string text, Action action)
        {
            var control = new Button { Content = text, Template = CustardTheme.Button, Padding = new Thickness(9, 4, 9, 4),
                Margin = new Thickness(0, 0, 6, 5), Foreground = CustardTheme.Ink, Background = CustardTheme.Paper,
                BorderBrush = CustardTheme.Border };
            control.Click += (sender, args) => action();
            parent.Children.Add(control);
            return control;
        }

        private static TextBlock Footer(Panel parent, bool bold)
        {
            var text = new TextBlock { Foreground = CustardTheme.Muted, TextWrapping = TextWrapping.Wrap, MinHeight = 19,
                FontWeight = bold ? FontWeights.SemiBold : FontWeights.Normal };
            parent.Children.Add(text);
            return text;
        }
    }
}

