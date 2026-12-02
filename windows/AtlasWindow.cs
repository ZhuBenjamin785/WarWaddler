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

    internal sealed class AtlasPanel : UserControl
    {
        private static readonly string[] Labels = { "Coverage", "Normalized radio activity", "Survey frequency",
            "Recency", "Evidence quality", "Newly surveyed territory" };
        private static readonly string[] Legends = {
            "Green follows recorded survey routes and isolated GPS fixes.",
            "Amber → red shows more detections per complete scan. Grey means fewer than 3 comparable scans.",
            "Blue gets darker as more distinct outings contribute.",
            "Pale → dark teal shows older → newer coverage. Grey indicates an unknown recording date.",
            "Purple → green shows estimated → verified GPS evidence.",
            "Gold highlights route sections first added by this outing. All outings shows the latest outing’s new sections."
        };
        private readonly SurveyMap map = new SurveyMap();
        private readonly AtlasLayer layer;
        private readonly ComboBox scopes, modes, radios, outings, heatPicker;
        private readonly CheckBox showScanDots;
        private readonly StackPanel heatLegend;
        private readonly TextBlock heatRange;
        private RadioType observationRadio;
        private readonly ViewerSettings settings;
        private readonly Action<string, string> inspect;
        private readonly Action<AtlasLifetime> updateLifetime;
        private readonly MenuItem cells;
        private readonly Border attribution;
        private readonly SemaphoreSlim writers = new SemaphoreSlim(1);
        private Task ready;
        private AtlasPosition? pendingView;
        private bool interaction, positionReady;
        private readonly TextBlock summary, legend, details, status;
        private readonly Button open, import;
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
        internal AtlasPanel(ViewerSettings settings, Action<string, string> inspect,
            Action<AtlasLifetime> updateLifetime)
        {
            this.settings = settings;
            this.inspect = inspect;
            this.updateLifetime = updateLifetime;
            pendingView = settings.AtlasViewport;
            Background = CustardTheme.Background;
            FontFamily = new FontFamily("Segoe UI");
            FontSize = 12;
            var root = new DockPanel();
            Content = root;

            var filters = new WrapPanel { Margin = new Thickness(10, 5, 2, 0) };
            DockPanel.SetDock(filters, Dock.Top);
            root.Children.Add(filters);
            scopes = Picker(filters, "Outing scope", 114, "All outings", "Selected outing", "Latest outing");
            modes = Picker(filters, "Atlas layer", 176, Labels);
            radios = Picker(filters, "Comparable radio", 95, "Wi-Fi", "BLE");
            outings = Picker(filters, "Recording", 174);
            open = Button(filters, "Inspect outing", OpenOuting);
            import = Button(filters, "Import CSVs", ImportFiles);

            var options = Button(filters, "Options", null);
            var menu = new ContextMenu { PlacementTarget = options };
            options.ContextMenu = menu;
            options.Click += (sender, args) => menu.IsOpen = true;
            cells = new MenuItem { Header = "Show cells", IsCheckable = true, IsChecked = settings.AtlasCells };
            var startup = new MenuItem { Header = "Open Atlas at launch", IsCheckable = true, IsChecked = settings.StartInAtlas };
            startup.Click += (sender, args) => { settings.StartInAtlas = startup.IsChecked; settings.Save(); };
            menu.Items.Add(cells);
            menu.Items.Add(startup);

            var observationControls = new WrapPanel { Margin = new Thickness(10, 0, 2, 0) };
            DockPanel.SetDock(observationControls, Dock.Top);
            root.Children.Add(observationControls);
            heatPicker = Picker(observationControls, "Atlas observation heatmap", 155, "Heatmap off", "Signal strength", "Detection count");
            heatPicker.SelectedIndex = (int)settings.AtlasHeatmap;
            showScanDots = new CheckBox { Content = "Scan dots", IsChecked = settings.AtlasDots,
                Foreground = CustardTheme.Ink, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(3, 0, 9, 5) };
            observationControls.Children.Add(showScanDots);
            heatLegend = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
            heatLegend.Children.Add(new Border { Width = 54, Height = 5, Margin = new Thickness(4, 0, 6, 0),
                CornerRadius = new CornerRadius(2), Background = SignalHeatmap.LegendBrush() });
            heatRange = new TextBlock { Foreground = CustardTheme.Muted };
            heatLegend.Children.Add(heatRange);
            observationControls.Children.Add(heatLegend);

            var footer = new StackPanel { Margin = new Thickness(10, 4, 10, 3) };
            DockPanel.SetDock(footer, Dock.Bottom);
            root.Children.Add(footer);
            summary = Footer(footer, true); legend = Footer(footer, false);
            details = Footer(footer, false); status = Footer(footer, false);
            status.Foreground = CustardTheme.Olive;

            var surface = new Grid { ClipToBounds = true };
            root.Children.Add(surface);
            surface.Children.Add(map);
            layer = new AtlasLayer(map);
            surface.Children.Add(layer);

            var credit = new TextBlock { FontSize = 11 };
            var osm = new Hyperlink(new Run("© OpenStreetMap contributors")) {
                NavigateUri = new Uri("https://www.openstreetmap.org/copyright"), Foreground = CustardTheme.Olive };
            osm.RequestNavigate += (sender, args) =>
            {
                try { System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(args.Uri.AbsoluteUri)
                    { UseShellExecute = true }); }
                catch (System.ComponentModel.Win32Exception) { status.Text = "OpenStreetMap attribution could not be opened."; }
                args.Handled = true;
            };
            credit.Inlines.Add(osm);
            attribution = new Border { Child = credit, Background = CustardTheme.Paper, CornerRadius = new CornerRadius(4),
                Padding = new Thickness(7, 3, 7, 3), Margin = new Thickness(0, 0, 10, 9),
                HorizontalAlignment = HorizontalAlignment.Right, VerticalAlignment = VerticalAlignment.Bottom };
            surface.Children.Add(attribution);
            SetBasemap(settings.AtlasBasemap);

            modes.SelectedIndex = (int)settings.AtlasLayer;
            radios.SelectedIndex = settings.AtlasBluetooth ? 1 : 0;
            cells.Checked += (sender, args) => ChangeScope(null, null);
            cells.Unchecked += (sender, args) => ChangeScope(null, null);
            scopes.SelectionChanged += ChangeScope; outings.SelectionChanged += ChangeScope;
            modes.SelectionChanged += ChangeScope; radios.SelectionChanged += ChangeScope;
            heatPicker.SelectionChanged += ObservationControlsChanged;
            showScanDots.Checked += ObservationControlsChanged;
            showScanDots.Unchecked += ObservationControlsChanged;
            UpdateHeatLegend();
            map.AtlasViewportChanged += ScheduleRefresh;
            map.SizeChanged += (sender, args) =>
            {
                if (args.NewSize.Width < 130 || args.NewSize.Height < 130) return;
                if (pendingView.HasValue)
                {
                    var previous = pendingView.Value;
                    pendingView = null;
                    positionReady = true;
                    map.RestoreAtlasView(previous);
                }
                else if (!positionReady && library.Count != 0 && store != null) FitAtlas();
            };
            map.PreviewMouseMove += (sender, args) =>
            {
                if (args.LeftButton == MouseButtonState.Pressed) interaction = positionReady = true;
            };
            map.PreviewMouseWheel += (sender, args) => { interaction = positionReady = true; };
            IsVisibleChanged += (sender, args) =>
            {
                if (IsVisible) ScheduleRefresh();
            };
            map.MouseMove += (sender, args) => DescribePoint(args.GetPosition(map));
            map.MouseLeave += (sender, args) => DescribePoint(null);
            refresh.Tick += (sender, args) => { refresh.Stop(); RefreshMap(); };
            Loaded += (sender, args) => Start();
            UpdateControls();
        }

        internal IReadOnlyList<AtlasOuting> Recordings { get { return library; } }
        internal event Action LibraryChanged;
        internal string OriginalPath(AtlasOuting outing) { return store.Original(outing); }

        internal Task<string> SourceOuting(string path)
        {
            return store == null ? Task.FromResult<string>(null) : Task.Run(() => store.SourceOuting(path), lifetime.Token);
        }

        internal void SelectRecording(AtlasOuting outing)
        {
            if (outing != null) outings.SelectedItem = library.FirstOrDefault(item => item.Id == outing.Id);
            scopes.SelectedIndex = outing == null ? 0 : 1;
        }

        internal Task Start() { return ready ?? (ready = Initialize()); }

        internal async Task AddRecording(string path)
        {
            await Start();
            if (store != null) await QueueImport(new[] { path });
        }

        internal async Task ScanSavedRecordings()
        {
            await Start();
            if (store != null) await ScanRecordingFolder();
        }

        internal void Shutdown()
        {
            RememberViewport();
            refresh.Stop();
            lifetime.Cancel();
            if (request != null) request.Cancel();
        }

        internal event Action<string> TileStatus
        {
            add { map.TileStatus += value; }
            remove { map.TileStatus -= value; }
        }

        internal void SetBasemap(bool on)
        {
            settings.AtlasBasemap = on;
            map.SetStreets(on);
            attribution.Visibility = on ? Visibility.Visible : Visibility.Collapsed;
        }

        internal void ZoomBy(double amount) { Navigate(() => map.ZoomBy(amount)); }
        internal void ShowWorld() { Navigate(map.ShowWorld); }
        internal void FitView()
        {
            if (store != null && library.Count != 0) Navigate(FitAtlas);
        }

        internal void SetObservationRadio(RadioType radio)
        {
            if (radio == observationRadio) return;
            observationRadio = radio;
            ScheduleRefresh();
        }

        private void ObservationControlsChanged(object sender, RoutedEventArgs args)
        {
            settings.AtlasHeatmap = (HeatmapMode)heatPicker.SelectedIndex;
            settings.AtlasDots = showScanDots.IsChecked == true;
            UpdateHeatLegend();
            ScheduleRefresh();
        }

        private void UpdateHeatLegend()
        {
            heatLegend.Visibility = settings.AtlasHeatmap == HeatmapMode.Off ? Visibility.Collapsed : Visibility.Visible;
            heatRange.Text = settings.AtlasHeatmap == HeatmapMode.Strength ? "−100 to −40 dBm" : "1 to 256+ observations";
            heatLegend.ToolTip = settings.AtlasHeatmap == HeatmapMode.Strength ?
                "Strongest recorded RSSI near each spot." : "Recorded observations in each map bin. Zoom in to see smaller groups.";
        }

        private void Navigate(Action action)
        {
            interaction = positionReady = true;
            action();
        }

        private async Task Initialize()
        {
            status.Text = "Opening the local Atlas library…";
            try
            {
                var token = lifetime.Token;
                store = await Task.Run(() => new AtlasStore(Path.Combine(UserStorage.Root, "Atlas")), token);
                if (token.IsCancellationRequested) return;
                await ReloadLibrary();
                var progress = new Progress<int>(count =>
                {
                    if (!token.IsCancellationRequested) status.Text = String.Format("Preparing {0:N0} saved routes…", count);
                });
                int unavailable = await Task.Run(() =>
                {
                    UserStorage.MigrateRecordings();
                    return store.BackfillRoutes(token, progress);
                }, token);
                if (token.IsCancellationRequested) return;
                await ReloadLibrary();
                await ScanRecordingFolder();
                if (unavailable != 0 && !token.IsCancellationRequested)
                    status.Text = String.Format("{0:N0} older outings have no readable route archive. Their statistics remain available in Show cells.", unavailable);
                if (library.Count != 0 && IsVisible && !positionReady && !interaction) FitAtlas();
            }
            catch (OperationCanceledException) { }
            catch (Exception error) { Report(error); }
        }

        private async Task ScanRecordingFolder()
        {
            try
            {
                var paths = await Task.Run(() => Directory.Exists(UserStorage.Recordings) ?
                    Directory.EnumerateFiles(UserStorage.Recordings, "*.csv").OrderBy(File.GetLastWriteTimeUtc).ToArray() :
                    new string[0], lifetime.Token);
                if (paths.Length != 0) await QueueImport(paths);
                else if (library.Count == 0) status.Text = "Import a recording to begin.";
                else status.Text = "";
            }
            catch (OperationCanceledException) { }
            catch (Exception error) { Report(error); }
        }

        private async Task QueueImport(string[] paths)
        {
            try
            {
                await writers.WaitAsync(lifetime.Token);
                try { await ImportBatch(paths); }
                finally { writers.Release(); }
            }
            catch (OperationCanceledException) { }
        }

        private async Task ReloadLibrary()
        {
            var selected = Outing;
            var loaded = await Task.Run(() => Tuple.Create(store.Outings(), store.Lifetime()), lifetime.Token);
            if (lifetime.IsCancellationRequested) return;
            library = loaded.Item1;
            updateLifetime(loaded.Item2);
            rebuilding = true;
            outings.ItemsSource = library;
            outings.SelectedItem = selected == null ? library.FirstOrDefault() :
                (library.FirstOrDefault(item => item.Id == selected.Id) ?? library.FirstOrDefault());
            rebuilding = false;
            ChangeScope(null, null);
            if (LibraryChanged != null) LibraryChanged();
        }

        private async void ImportFiles()
        {
            var dialog = new OpenFileDialog { Filter = "WarWaddler recordings (*.csv)|*.csv",
                Multiselect = true, CheckFileExists = true };
            if (Directory.Exists(UserStorage.Recordings)) dialog.InitialDirectory = UserStorage.Recordings;
            if (dialog.ShowDialog(Window.GetWindow(this)) == true) await QueueImport(dialog.FileNames);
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
                if (added != 0 && IsVisible && !positionReady && !interaction) FitAtlas();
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
            string path = store.Original(outing);
            if (!File.Exists(path)) { status.Text = "The archived CSV is unavailable."; return; }
            inspect(path, outing.Name);
        }

        private async void FitAtlas()
        {
            if (store == null || map.ActualWidth < 130 || map.ActualHeight < 130) return;
            try
            {
                var bounds = await Task.Run(() => store.Extent(""), lifetime.Token);
                if (lifetime.IsCancellationRequested) return;
                if (bounds.HasValue) { positionReady = true; map.FitAtlas(bounds.Value); }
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
            settings.AtlasLayer = Mode;
            settings.AtlasBluetooth = radios.SelectedIndex == 1;
            settings.AtlasCells = cells.IsChecked == true;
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
            radios.Visibility = Mode == AtlasMode.Activity ? Visibility.Visible : Visibility.Collapsed;
            legend.Text = Legends[(int)Mode];
        }

        private void RememberViewport()
        {
            if (!positionReady || pendingView.HasValue || !IsVisible) return;
            var view = map.CaptureAtlasView();
            if (view.Width < 130 || view.Height < 130) return;
            var position = new AtlasPosition(view.X, view.Y, Math.Log(view.Scale / 256, 2));
            if (position.Valid) settings.AtlasViewport = position;
        }

        private void ScheduleRefresh()
        {
            RememberViewport();
            if (store == null || lifetime.IsCancellationRequested || !IsVisible) return;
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
            bool fresh = Mode == AtlasMode.NewTerritory, useCells = cells.IsChecked == true;
            string viewScope = Scope(fresh);
            bool readSummary = summaryScope != scope;
            HeatmapMode heatMode = settings.AtlasHeatmap;
            bool dots = settings.AtlasDots;
            RadioType radio = observationRadio;
            try
            {
                var data = await Task.Run(() => Tuple.Create(store.Query(viewScope, viewport, pending.Token),
                    readSummary ? store.Summary(scope) : default(AtlasEvidence),
                    useCells ? null : store.Routes(viewScope, fresh, viewport, pending.Token),
                    dots || heatMode != HeatmapMode.Off ?
                        new AtlasScanOverlay(store.ScanSpots(scope, viewport, pending.Token), viewport, heatMode, radio, dots, pending.Token) : null),
                    pending.Token);
                if (pending.IsCancellationRequested) return;
                if (readSummary) { aggregate = data.Item2; summaryScope = scope; }
                layer.SetView(data.Item1, Mode, radios.SelectedIndex != 1, data.Item3, useCells, data.Item4);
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
            AtlasScanSpot spot;
            if (point.HasValue && layer.TryAtScan(point.Value, out spot))
            {
                long count = spot.Count(observationRadio);
                details.Text = String.Format("{0:N0} scan positions · {1:N0} recorded observations · {2}",
                    spot.Verified + spot.Estimated, count, spot.Verified != 0 ? "GPS verified" : "GPS estimated");
                if (count > 0) details.Text += String.Format(" · strongest {0} dBm", spot.Strongest(observationRadio));
                return;
            }
            AtlasEvidence value;
            if (!point.HasValue || !layer.TryAt(point.Value, out value))
            {
                details.Text = cells.IsChecked == true ? "Hover over a cell for its evidence. Locations represent the receiver." :
                    "Hover over a scan dot or route for local evidence. Locations represent the receiver.";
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
            if (action != null) control.Click += (sender, args) => action();
            parent.Children.Add(control);
            return control;
        }

        private static TextBlock Footer(Panel parent, bool bold)
        {
            var text = new TextBlock { Foreground = CustardTheme.Muted, TextTrimming = TextTrimming.CharacterEllipsis, MinHeight = 15,
                FontWeight = bold ? FontWeights.SemiBold : FontWeights.Normal };
            text.SetBinding(ToolTipProperty, new System.Windows.Data.Binding("Text") { Source = text });
            parent.Children.Add(text);
            return text;
        }
    }
}

