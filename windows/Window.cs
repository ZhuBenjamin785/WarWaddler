using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.Versioning;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Data;
using System.Windows.Documents;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Microsoft.Win32;

[assembly: TargetFramework(".NETFramework,Version=v4.8")]

namespace SignalRoute
{
    internal static class Program
    {
        [STAThread]
        public static void Main() { new Application().Run(new SurveyWindow()); }
    }

    internal sealed class SurveyWindow : Window
    {
        private static readonly Brush Base = CustardTheme.Background, Panel = CustardTheme.Paper;
        private static readonly Brush Edge = CustardTheme.Border, MainText = CustardTheme.Ink;
        private static readonly Brush Subtle = CustardTheme.Muted, Teal = CustardTheme.Olive;
        private static readonly Brush Blue = SurveyMap.Paint("#345E74"), Amber = SurveyMap.Paint("#86551A");
        private readonly SurveyMap map = new SurveyMap();
        private readonly ViewerSettings settings = ViewerSettings.Load();
        private readonly AtlasPanel atlas;
        private readonly Action<bool> switchMap;
        private readonly TextBlock lifetimeValue = Label("Loading…", 12, MainText);
        private bool atlasVisible;
        private readonly ListBox networks = new ListBox();
        private readonly ComboBox recordingPicker = new ComboBox();
        private const string AllRecordings = "All recordings";
        private bool scopeReady, changingPicker, recordingBusy, pendingLibraryRefresh, showingLibrary;
        private readonly TextBox search = new TextBox();
        private readonly ComboBox radioPicker = new ComboBox();
        private readonly ComboBox heatPicker = new ComboBox();
        private readonly CheckBox gpsOnly = new CheckBox { Content = "GPS-only discoveries", Foreground = MainText,
            VerticalAlignment = VerticalAlignment.Center, ToolTip = "Show discoveries with verified or estimated coordinates." };
        private readonly TextBox gpsGap = new TextBox { Width = 42, Padding = new Thickness(4, 2, 4, 2),
            Text = Survey.DefaultInterpolationSeconds.ToString(CultureInfo.InvariantCulture) };
        private readonly TextBlock[,] summary = new TextBlock[4, 5];
        private readonly TextBlock coverage = Label("", 12, Subtle);
        private const string ReceiverLocation = "Coordinates show the receiver’s position.";
        private readonly WaddleDuck duck = new WaddleDuck();
        private readonly TextBlock fileStatus, mapStatus, details, listStatus, sampleValue, networkValue;
        private readonly TextBlock heatTitle, heatRange;
        private readonly Border heatLegend;
        private readonly Button openButton, demoButton, importButton, mapMissing, saveMapped, applyGap, removeUnlocated;
        private Survey sourceSurvey, survey;
        private Network[] allNetworks = new Network[0], locatedNetworks = new Network[0];
        private uint gpsGapMs = Survey.DefaultInterpolationSeconds * 1000;
        private string recordingName;

        public SurveyWindow()
        {
            Title = AppIdentity.Name;
            using (var icon = Assembly.GetExecutingAssembly().GetManifestResourceStream("SignalRoute.AppIcon"))
                Icon = BitmapFrame.Create(icon, BitmapCreateOptions.None, BitmapCacheOption.OnLoad);
            Width = 1180; Height = 770; MinWidth = 900; MinHeight = 600;
            WindowStartupLocation = WindowStartupLocation.CenterScreen;
            Background = Base;
            Foreground = MainText;
            FontFamily = new FontFamily("Segoe UI");
            UseLayoutRounding = true;
            gpsGapMs = settings.InterpolationSeconds * 1000;
            gpsGap.Text = settings.InterpolationSeconds.ToString(CultureInfo.InvariantCulture);
            gpsOnly.IsChecked = settings.GpsOnly;

            var root = new Grid { Margin = new Thickness(25, 18, 25, 15), Background = Base };
            root.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            root.RowDefinitions.Add(new RowDefinition());
            root.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            Content = root;

            var header = new DockPanel { Margin = new Thickness(0, 0, 0, 17), LastChildFill = true };
            root.Children.Add(header);
            var actions = new StackPanel { Orientation = Orientation.Horizontal, VerticalAlignment = VerticalAlignment.Center };
            DockPanel.SetDock(actions, Dock.Right);
            header.Children.Add(actions);
            demoButton = ActionButton("Load demo", () => { LoadDemo(); });
            openButton = ActionButton("Open recording", OpenRecording, true);
            importButton = ActionButton("Import from Cardputer", ImportRecordings);
            actions.Children.Add(ActionButton("WaddleBrain", ShowBrain));
            actions.Children.Add(ActionButton("Duck Profile", ShowDuck));
            actions.Children.Add(ActionButton("Flash firmware", ShowFlash));
            actions.Children.Add(importButton);
            actions.Children.Add(demoButton);
            actions.Children.Add(openButton);
            var duckPlate = new Border
            {
                Background = Panel, BorderBrush = Edge, BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(10),
                Width = 68, Height = 65, Margin = new Thickness(0, 0, 13, 0), Child = duck
            };
            DockPanel.SetDock(duckPlate, Dock.Left);
            header.Children.Add(duckPlate);
            var heading = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
            header.Children.Add(heading);
            heading.Children.Add(Label("WarWaddler", 34, MainText, true));
            heading.Children.Add(Label("Cardputer ADV signal survey viewer", 13, Subtle));

            var main = new Grid();
            main.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(305) });
            main.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(14) });
            main.ColumnDefinitions.Add(new ColumnDefinition());
            Grid.SetRow(main, 1);
            root.Children.Add(main);

            var sidebar = new DockPanel { LastChildFill = true };
            var sidebarFrame = Frame(sidebar, Panel);
            main.Children.Add(sidebarFrame);
            var top = new StackPanel { Margin = new Thickness(15, 10, 15, 0) };
            DockPanel.SetDock(top, Dock.Top);
            sidebar.Children.Add(top);
            var stats = new UniformGrid { Columns = 2, Margin = new Thickness(0, 0, 0, 9) };
            top.Children.Add(recordingPicker);
            recordingPicker.Margin = new Thickness(0, 0, 0, 8);
            recordingPicker.MinHeight = 26;
            recordingPicker.Background = Panel;
            recordingPicker.BorderBrush = Edge;
            recordingPicker.ToolTip = "Show all saved scans or inspect a single recording.";
            System.Windows.Automation.AutomationProperties.SetName(recordingPicker, "Recording scope");
            recordingPicker.SelectionChanged += (sender, args) => ChangeRecordingScope();
            top.Children.Add(stats);
            sampleValue = AddStat(stats, "Saved scans");
            networkValue = AddStat(stats, "Unique discoveries");
            top.Children.Add(Label("Signals", 17, MainText, true));
            radioPicker.ItemsSource = new[] { "All radios", "Wi-Fi", "Bluetooth LE", "Cell towers" };
            radioPicker.SelectedIndex = 0;
            radioPicker.Margin = new Thickness(0, 0, 8, 0);
            radioPicker.MinHeight = 25;
            radioPicker.Background = Panel;
            radioPicker.BorderBrush = Edge;
            System.Windows.Automation.AutomationProperties.SetName(radioPicker, "Radio type");
            var filters = new DockPanel { Margin = new Thickness(0, 6, 0, 0) };
            DockPanel.SetDock(gpsOnly, Dock.Right);
            filters.Children.Add(gpsOnly);
            filters.Children.Add(radioPicker);
            top.Children.Add(filters);
            gpsOnly.Checked += (sender, args) => FilterNetworks();
            gpsOnly.Unchecked += (sender, args) => FilterNetworks();
            var searchRow = new DockPanel { Margin = new Thickness(0, 6, 0, 5) };
            var searchLabel = Label("Signal ID", 12, Subtle);
            searchLabel.Margin = new Thickness(0, 0, 8, 0);
            searchRow.Children.Add(searchLabel);
            search.Background = Base;
            search.Foreground = MainText;
            search.CaretBrush = MainText;
            search.BorderBrush = Edge;
            search.Padding = new Thickness(7, 5, 7, 5);
            search.IsEnabled = false;
            System.Windows.Automation.AutomationProperties.SetName(search, "Filter by signal ID");
            searchRow.Children.Add(search);
            top.Children.Add(searchRow);
            listStatus = Label("Open a recording to see signals.", 11, Subtle);
            listStatus.Margin = new Thickness(0, 1, 0, 5);
            top.Children.Add(listStatus);

            var detailBox = new StackPanel { Margin = new Thickness(15, 6, 15, 10) };
            DockPanel.SetDock(detailBox, Dock.Bottom);
            sidebar.Children.Add(detailBox);
            detailBox.Children.Add(new Border { Height = 1, Background = Edge, Margin = new Thickness(0, 0, 0, 10) });
            detailBox.Children.Add(Label("Selection", 13, MainText, true));
            details = Label("Click a map marker or select a signal.", 12, Subtle);
            details.Margin = new Thickness(0, 4, 0, 0);
            details.MinHeight = 32;
            details.TextWrapping = TextWrapping.Wrap;
            detailBox.Children.Add(details);

            networks.Background = Panel;
            networks.Foreground = MainText;
            networks.BorderThickness = new Thickness(0);
            networks.Margin = new Thickness(10, 0, 10, 0);
            var itemStyle = new Style(typeof(ListBoxItem));
            itemStyle.Setters.Add(new Setter(HorizontalContentAlignmentProperty, HorizontalAlignment.Stretch));
            itemStyle.Setters.Add(new Setter(PaddingProperty, new Thickness(6, 5, 6, 5)));
            networks.ItemContainerStyle = itemStyle;
            networks.ItemTemplate = DiscoveryTemplate();
            VirtualizingPanel.SetVirtualizationMode(networks, VirtualizationMode.Recycling);
            ScrollViewer.SetHorizontalScrollBarVisibility(networks, ScrollBarVisibility.Disabled);
            sidebar.Children.Add(networks);
            search.TextChanged += (sender, args) => FilterNetworks();
            networks.SelectionChanged += (sender, args) => ShowNetwork();

            var mapPanel = new DockPanel { LastChildFill = true };
            var mapFrame = Frame(mapPanel, Panel);
            Grid.SetColumn(mapFrame, 2);
            main.Children.Add(mapFrame);
            var toolbar = new DockPanel { Margin = new Thickness(13, 8, 9, 8) };
            DockPanel.SetDock(toolbar, Dock.Top);
            mapPanel.Children.Add(toolbar);
            var nav = new StackPanel { Orientation = Orientation.Horizontal };
            DockPanel.SetDock(nav, Dock.Right);
            toolbar.Children.Add(nav);
            var streets = new CheckBox { Content = "Basemap", Foreground = MainText, VerticalAlignment = VerticalAlignment.Center,
                                         Margin = new Thickness(1, 0, 5, 0), ToolTip = "Show streets and buildings from OpenStreetMap" };
            heatPicker.ItemsSource = new[] { "Heatmap off", "Signal strength", "Detection count" };
            heatPicker.SelectedIndex = 0;
            heatPicker.Width = 122;
            heatPicker.Margin = new Thickness(4, 0, 4, 0);
            heatPicker.Background = Panel;
            heatPicker.BorderBrush = Edge;
            heatPicker.ToolTip = "Choose signal strength or the number of unique signals per marker.";
            System.Windows.Automation.AutomationProperties.SetName(heatPicker, "Heatmap mode");
            nav.Children.Add(streets);
            nav.Children.Add(heatPicker);
            nav.Children.Add(ActionButton("−", () => ZoomMap(-0.5), false, "Zoom out"));
            nav.Children.Add(ActionButton("+", () => ZoomMap(0.5), false, "Zoom in"));
            nav.Children.Add(ActionButton("World", () => { if (atlasVisible) atlas.ShowWorld(); else map.ShowWorld(); }));
            var fitMap = ActionButton("Fit route", () => { if (atlasVisible) atlas.FitView(); else map.Fit(); });
            var toggleMap = ActionButton("Atlas map", ToggleMap);
            nav.Children.Add(fitMap);
            nav.Children.Add(toggleMap);
            var mapTitle = Label("Survey map", 17, MainText, true);
            toolbar.Children.Add(mapTitle);

            var summaryBox = new Expander { Header = "Waddle summary", IsExpanded = true, Foreground = MainText,
                Margin = new Thickness(13, 0, 13, 5) };
            DockPanel.SetDock(summaryBox, Dock.Top);
            mapPanel.Children.Add(summaryBox);
            var summaryPanel = new StackPanel { Margin = new Thickness(5, 5, 5, 5) };
            summaryBox.Content = summaryPanel;
            var summaryTop = new DockPanel { Margin = new Thickness(0, 0, 0, 4) };
            var gapControls = new StackPanel { Orientation = Orientation.Horizontal };
            DockPanel.SetDock(gapControls, Dock.Right);
            summaryTop.Children.Add(gapControls);
            gapControls.Children.Add(Label("Max GPS gap (s)  ", 11, Subtle));
            gapControls.Children.Add(gpsGap);
            gpsGap.ToolTip = "Maximum time between two verified GPS fixes for interpolation. Enter 0 to turn interpolation off.";
            System.Windows.Automation.AutomationProperties.SetName(gpsGap, "Maximum GPS interpolation gap in seconds");
            applyGap = ActionButton("Apply", ApplyGpsGap);
            gapControls.Children.Add(applyGap);
            gpsGap.KeyDown += (sender, args) => { if (args.Key == Key.Enter && applyGap.IsEnabled) ApplyGpsGap(); };
            summaryTop.Children.Add(coverage);
            summaryPanel.Children.Add(summaryTop);
            summaryPanel.Children.Add(SummaryGrid());
            var lifetime = new WrapPanel { Margin = new Thickness(0, 6, 0, 0) };
            lifetime.Children.Add(Label("Lifetime signals  ", 12, MainText, true));
            lifetime.Children.Add(lifetimeValue);
            summaryPanel.Children.Add(lifetime);
            var cleanupRow = new DockPanel { Margin = new Thickness(0, 4, 0, 0) };
            removeUnlocated = ActionButton("Remove unlocated observations", RemoveUnlocated,
                                           false, "Save and open a cleaned CSV copy while keeping the original.");
            removeUnlocated.IsEnabled = false;
            DockPanel.SetDock(removeUnlocated, Dock.Right);
            cleanupRow.Children.Add(removeUnlocated);
            cleanupRow.Children.Add(Label(ReceiverLocation, 11, Subtle));
            summaryPanel.Children.Add(cleanupRow);

            var legend = new DockPanel { Margin = new Thickness(13, 8, 13, 8) };
            DockPanel.SetDock(legend, Dock.Bottom);
            mapPanel.Children.Add(legend);
            mapStatus = Label("Offline grid", 11, Subtle);
            DockPanel.SetDock(mapStatus, Dock.Right);
            legend.Children.Add(mapStatus);
            var colors = new WrapPanel();
            legend.Children.Add(colors);
            AddLegend(colors, "● Verified", "#38604A", "Verified GPS fixes use round markers colored by signal strength.");
            AddLegend(colors, "◇ Estimated", "#5C5590", "Estimated receiver positions use hollow diamonds.");
            AddLegend(colors, "— Unlocated", "#615B46", "Unlocated readings are available in the discoveries list.");
            var mapLayers = new Grid();
            mapLayers.Children.Add(map);
            var heatScale = new StackPanel();
            heatTitle = Label("Signal strength", 11, MainText, true);
            heatScale.Children.Add(heatTitle);
            heatScale.Children.Add(new Border { Background = SignalHeatmap.LegendBrush(), CornerRadius = new CornerRadius(2),
                                                Height = 5, Margin = new Thickness(0, 4, 0, 3) });
            heatRange = Label("−100 to −40 dBm", 11, Subtle);
            heatScale.Children.Add(heatRange);
            heatLegend = new Border
            {
                Child = heatScale, Background = Base, CornerRadius = new CornerRadius(4), IsHitTestVisible = false,
                Padding = new Thickness(7, 4, 7, 4), Margin = new Thickness(10, 9, 0, 0),
                HorizontalAlignment = HorizontalAlignment.Left, VerticalAlignment = VerticalAlignment.Top,
                Visibility = Visibility.Collapsed
            };
            mapLayers.Children.Add(heatLegend);
            heatPicker.SelectionChanged += (sender, args) =>
            {
                map.SetHeatmap((HeatmapMode)heatPicker.SelectedIndex);
                UpdateHeatLegend();
            };
            radioPicker.SelectionChanged += (sender, args) =>
            {
                map.SetRadio(SelectedRadio);
                if (atlas != null) atlas.SetObservationRadio(SelectedRadio);
                FilterNetworks();
                UpdateHeatLegend();
            };
            var credit = new TextBlock { FontSize = 11 };
            var copyright = new Hyperlink(new Run("© OpenStreetMap contributors"))
            {
                Foreground = MainText,
                NavigateUri = new Uri("https://www.openstreetmap.org/copyright")
            };
            copyright.RequestNavigate += (sender, args) =>
            {
                Process.Start(new ProcessStartInfo(args.Uri.AbsoluteUri) { UseShellExecute = true });
                args.Handled = true;
            };
            credit.Inlines.Add(copyright);
            var attribution = new Border
            {
                Child = credit, Background = Base, CornerRadius = new CornerRadius(4),
                Padding = new Thickness(7, 3, 7, 3), Margin = new Thickness(0, 0, 10, 9),
                HorizontalAlignment = HorizontalAlignment.Right, VerticalAlignment = VerticalAlignment.Bottom
            };
            mapLayers.Children.Add(attribution);
            var mapViews = new Grid();
            mapViews.Children.Add(mapLayers);
            atlas = new AtlasPanel(settings, InspectArchived, UpdateLifetime);
            atlas.LibraryChanged += UpdateRecordingLibrary;
            mapViews.Children.Add(atlas);
            var viewer = new Border { Background = Base, BorderBrush = Edge, BorderThickness = new Thickness(0, 1, 0, 1), Child = mapViews };
            mapPanel.Children.Add(viewer);
            map.SamplePicked += ShowSample;
            map.TileStatus += value => { if (!atlasVisible) mapStatus.Text = value; };
            atlas.TileStatus += value => { if (atlasVisible) mapStatus.Text = value; };
            Action showBasemap = () =>
            {
                bool enabled = streets.IsChecked == true;
                mapStatus.Text = enabled ? "OpenStreetMap" : "Offline grid";
                if (atlasVisible) atlas.SetBasemap(enabled);
                else
                {
                    settings.Basemap = enabled;
                    attribution.Visibility = enabled ? Visibility.Visible : Visibility.Collapsed;
                    map.SetStreets(enabled);
                }
            };
            streets.Checked += (sender, args) => showBasemap();
            streets.Unchecked += (sender, args) => showBasemap();
            switchMap = showAtlas =>
            {
                atlasVisible = showAtlas;
                atlas.Visibility = showAtlas ? Visibility.Visible : Visibility.Collapsed;
                mapLayers.Visibility = showAtlas ? Visibility.Collapsed : Visibility.Visible;
                heatPicker.Visibility = colors.Visibility = showAtlas ? Visibility.Collapsed : Visibility.Visible;
                mapTitle.Text = showAtlas ? "Atlas map" : "Survey map";
                toggleMap.Content = showAtlas ? "Outing map" : "Atlas map";
                fitMap.Content = showAtlas ? "Fit Atlas" : "Fit route";
                streets.IsChecked = showAtlas ? settings.AtlasBasemap : settings.Basemap;
                showBasemap();
            };

            fileStatus = Label("Ready to open a WarWaddler recording", 12, Subtle);
            fileStatus.TextTrimming = TextTrimming.CharacterEllipsis;
            var footer = new DockPanel { Margin = new Thickness(1, 9, 0, 0) };
            var footerActions = new StackPanel { Orientation = Orientation.Horizontal };
            mapMissing = ActionButton("Map missing scans", MapMissing);
            saveMapped = ActionButton("Save mapped copy", SaveMapped);
            mapMissing.Visibility = saveMapped.Visibility = Visibility.Collapsed;
            footerActions.Children.Add(mapMissing);
            footerActions.Children.Add(saveMapped);
            footerActions.Children.Add(ActionButton("About", () => AppIdentity.ShowAbout(this)));
            DockPanel.SetDock(footerActions, Dock.Right);
            footer.Children.Add(footerActions);
            footer.Children.Add(fileStatus);
            Grid.SetRow(footer, 2);
            root.Children.Add(footer);
            InputBindings.Add(new KeyBinding(new RoutedUICommand(), Key.O, ModifierKeys.Control));
            var shortcut = (RoutedUICommand)((KeyBinding)InputBindings[0]).Command;
            CommandBindings.Add(new CommandBinding(shortcut, (sender, args) => OpenRecording(),
                                                   (sender, args) => args.CanExecute = openButton.IsEnabled));
            switchMap(settings.StartInAtlas);
            Loaded += (sender, args) => OpenSavedRecordings();
            Closing += (sender, args) =>
            {
                atlas.Shutdown();
                settings.GpsOnly = gpsOnly.IsChecked == true;
                settings.InterpolationSeconds = gpsGapMs / 1000;
                settings.Save();
            };
        }

        private async void OpenSavedRecordings()
        {
            SetRecordingBusy(true);
            fileStatus.Text = "Looking for saved recordings…";
            try
            {
                await atlas.Start();
                scopeReady = true;
                SetRecordingChoices(null);
                recordingPicker.SelectedIndex = !settings.StartInAtlas && atlas.Recordings.Count != 0 ? 1 : 0;
            }
            finally { SetRecordingBusy(false); }
            if (scopeReady) await LoadRecordingScope();
        }

        private void SetRecordingChoices(string selected)
        {
            var choices = new List<object> { AllRecordings };
            choices.AddRange(atlas.Recordings);
            changingPicker = true;
            recordingPicker.ItemsSource = choices;
            recordingPicker.SelectedItem = selected == null ? AllRecordings :
                (object)atlas.Recordings.FirstOrDefault(item => item.Id == selected);
            changingPicker = false;
        }

        private void UpdateRecordingLibrary()
        {
            if (!scopeReady) return;
            var selected = recordingPicker.SelectedItem as AtlasOuting;
            if (selected != null || showingLibrary) SetRecordingChoices(selected == null ? null : selected.Id);
            else SetRecordingChoices("");
            if (!showingLibrary) return;
            pendingLibraryRefresh = true;
            RefreshLibraryWhenReady();
        }

        private async void RefreshLibraryWhenReady()
        {
            if (recordingBusy || !pendingLibraryRefresh) return;
            pendingLibraryRefresh = false;
            await OpenAllRecordings();
        }

        private async void ChangeRecordingScope()
        {
            if (!scopeReady || changingPicker || recordingBusy) return;
            await LoadRecordingScope();
        }

        private async Task LoadRecordingScope()
        {
            var outing = recordingPicker.SelectedItem as AtlasOuting;
            if (outing == null) { await OpenAllRecordings(); return; }
            atlas.SelectRecording(outing);
            switchMap(false);
            await OpenRecordingFile(atlas.OriginalPath(outing), outing.Name);
        }

        private void ToggleMap()
        {
            if (atlasVisible && showingLibrary && atlas.Recordings.Count != 0)
            {
                recordingPicker.SelectedIndex = 1;
                return;
            }
            switchMap(!atlasVisible);
        }

        private async Task OpenAllRecordings()
        {
            showingLibrary = true;
            atlas.SelectRecording(null);
            switchMap(true);
            var originals = atlas.Recordings.Select(atlas.OriginalPath).ToArray();
            uint gap = gpsGapMs;
            int unavailable = 0;
            SetRecordingBusy(true);
            try
            {
                var combined = await Task.Run(() => Survey.LibrarySummary(LoadRecordings(originals, gap, () => ++unavailable)));
                await DisplayRecording(combined, String.Format("{0}  ·  {1:N0} recordings{2}", AllRecordings,
                    originals.Length - unavailable, unavailable == 0 ? "" : "  ·  " + unavailable + " unavailable"), true, true);
            }
            finally { SetRecordingBusy(false); }
        }

        private static IEnumerable<Survey> LoadRecordings(IEnumerable<string> paths, uint gap, Action skipped)
        {
            foreach (string path in paths)
            {
                Survey data;
                try { data = Survey.LoadFile(path).WithGpsInterpolation(gap); }
                catch (Exception error)
                {
                    if (!(error is IOException || error is UnauthorizedAccessException || error is InvalidDataException)) throw;
                    skipped();
                    continue;
                }
                yield return data;
            }
        }

        private async void OpenRecording()
        {
            var dialog = new OpenFileDialog { Filter = "WarWaddler recording (*.csv)|*.csv|All files (*.*)|*.*" };
            if (Directory.Exists(CardputerImport.RecordingsFolder)) dialog.InitialDirectory = CardputerImport.RecordingsFolder;
            if (dialog.ShowDialog(this) != true) return;
            await OpenRecordingFile(dialog.FileName);
        }

        private async void ImportRecordings()
        {
            var dialog = new ImportWindow { Owner = this };
            if (dialog.ShowDialog() == true) await OpenRecordingFile(dialog.SelectedPath);
            await atlas.ScanSavedRecordings();
        }

        private void ZoomMap(double amount)
        {
            if (atlasVisible) atlas.ZoomBy(amount);
            else map.ZoomBy(amount);
        }

        private void UpdateLifetime(AtlasLifetime totals)
        {
            lifetimeValue.Text = String.Format("{0:N0} total  ·  {1:N0} Wi-Fi  ·  {2:N0} BLE{3}",
                totals.Total, totals.Wifi, totals.Bluetooth, totals.MissingOutings == 0 ? "" : "  ·  Partial");
            lifetimeValue.ToolTip = String.Format("Distinct discoveries summed per imported outing, including unlocated signals. " +
                "Recorded observations: {0:N0} Wi-Fi and {1:N0} BLE.{2}",
                totals.WifiObservations, totals.BluetoothObservations, totals.MissingOutings == 0 ? "" :
                String.Format(" Totals are still missing data for {0:N0} outings.", totals.MissingOutings));
        }

        private async void InspectArchived(string path, string name)
        {
            var outing = atlas.Recordings.FirstOrDefault(item => String.Equals(atlas.OriginalPath(item), path,
                StringComparison.OrdinalIgnoreCase));
            if (outing != null) SetRecordingChoices(outing.Id);
            switchMap(false);
            await OpenRecordingFile(path, name);
        }

        private void ShowBrain() { new IntelligenceWindow { Owner = this, Icon = Icon }.ShowDialog(); }
        private void ShowDuck() { new DuckProfileWindow { Owner = this, Icon = Icon }.ShowDialog(); }
        private void ShowFlash() { new FlashWindow { Owner = this }.ShowDialog(); }

        private async Task OpenRecordingFile(string path, string archivedName = null)
        {
            SetRecordingBusy(true);
            fileStatus.Text = "Opening " + Path.GetFileName(path) + "…";
            try
            {
                var data = await Task.Run(() => Survey.LoadFile(path));
                showingLibrary = false;
                if (archivedName == null)
                {
                    await atlas.AddRecording(path);
                    string outingId = await atlas.SourceOuting(path);
                    SetRecordingChoices(outingId ?? "");
                }
                var outing = recordingPicker.SelectedItem as AtlasOuting;
                if (outing != null) atlas.SelectRecording(outing);
                switchMap(false);
                await DisplayRecording(data, archivedName ?? Path.GetFileName(path), true);
            }
            catch (Exception ex)
            {
                if (!(ex is IOException || ex is UnauthorizedAccessException || ex is InvalidDataException)) throw;
                fileStatus.Text = "Could not open " + Path.GetFileName(path);
                MessageBox.Show(this, ex.Message, "WarWaddler", MessageBoxButton.OK, MessageBoxImage.Warning);
            }
            finally { SetRecordingBusy(false); }
        }

        internal async void LoadDemo()
        {
            showingLibrary = false;
            SetRecordingChoices("");
            switchMap(false);
            SetRecordingBusy(true);
            try
            {
                using (var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("SignalRoute.Demo.csv"))
                using (var reader = new StreamReader(stream))
                    await DisplayRecording(Survey.Load(reader), "Demo recording", true);
            }
            finally { SetRecordingBusy(false); }
        }

        private async Task DisplayRecording(Survey source, string name, bool fit, bool library = false)
        {
            uint gap = gpsGapMs;
            var prepared = await Task.Run(() =>
            {
                var data = library ? source : source.WithGpsInterpolation(gap);
                var all = data.Networks.Values.OrderByDescending(net => net.Best.Rssi).ThenBy(net => net.Id).ToArray();
                var located = all.Where(net => net.BestMappedSample != null)
                                 .OrderByDescending(net => net.BestMappedSample.Readings[net.Key].Rssi)
                                 .ThenBy(net => net.Id).ToArray();
                return Tuple.Create(data, all, located);
            });
            sourceSurvey = library ? null : source;
            survey = prepared.Item1;
            allNetworks = prepared.Item2;
            locatedNetworks = prepared.Item3;
            recordingName = name;
            map.SetSurvey(library ? null : survey, fit);
            search.IsEnabled = survey.Networks.Count > 0;
            if (fit)
            {
                networks.SelectedItem = null;
                search.Clear();
            }
            FilterNetworks();
            UpdateHeatLegend();
            if (library)
            {
                mapMissing.Visibility = saveMapped.Visibility = Visibility.Collapsed;
                fileStatus.Text = name;
                fileStatus.ToolTip = name;
                return;
            }
            long food = survey.Networks.Values.Count(network => network.Radio == RadioType.Wifi ||
                                                               network.Radio == RadioType.Bluetooth) / WaddleDuck.DetectionsPerFood;
            if (fit) duck.SetFood(food);
            duck.ToolTip = food.ToString("N0") + " food from this recording";
            int withoutFix = survey.ReadingScans - survey.MappedReadingScans;
            mapMissing.Visibility = sourceSurvey.UnlocatedObservations > 0 ? Visibility.Visible : Visibility.Collapsed;
            bool estimated = survey.MappedSamples.Any(sample => sample.Quality == GpsQuality.Estimated);
            saveMapped.Visibility = estimated ? Visibility.Visible : Visibility.Collapsed;
            fileStatus.Text = name + (survey.Samples.Count == 0 ? "  ·  No scans" : "") +
                              (survey.Samples.Count == 0 ? "" : "  ·  " + ElapsedLabel(survey.Samples.Last().Elapsed)) +
                              (survey.HasRecordedDistance || survey.MappedRouteMeters > 0 ?
                                  "  ·  " + (survey.MappedRouteMeters / 1609.344).ToString("0.00") +
                                  (survey.HasRecordedDistance ? " mi measured" : " mi mapped") : "") +
                              (withoutFix == 0 ? "" : "  ·  " + withoutFix.ToString("N0") + (withoutFix == 1 ? " scan without GPS" : " scans without GPS")) +
                              (estimated ? "  ·  Includes estimates" : "") +
                              (survey.IgnoredRows == 0 ? "" : "  ·  Skipped rows " + survey.IgnoredRows.ToString("N0"));
            var first = survey.MappedSamples.FirstOrDefault(sample => sample.Quality == GpsQuality.Verified);
            fileStatus.ToolTip = fileStatus.Text +
                (first == null ? "" : "\nFirst verified GPS point " + ElapsedLabel(first.Elapsed) + " into the recording.") +
                (survey.InvalidGpsRows == 0 ? "" : "\nIgnored invalid or stale coordinates on " +
                    survey.InvalidGpsRows.ToString("N0") + " rows. The observations are still available.");
        }

        private void SetRecordingBusy(bool busy)
        {
            recordingBusy = busy;
            recordingPicker.IsEnabled = !busy && scopeReady;
            openButton.IsEnabled = demoButton.IsEnabled = importButton.IsEnabled = !busy;
            mapMissing.IsEnabled = saveMapped.IsEnabled = applyGap.IsEnabled = gpsGap.IsEnabled = !busy;
            removeUnlocated.IsEnabled = !busy && !showingLibrary && survey != null && survey.UnlocatedObservations > 0;
            if (!busy) RefreshLibraryWhenReady();
        }

        private async void ApplyGpsGap()
        {
            uint seconds;
            if (!UInt32.TryParse(gpsGap.Text.Trim(), NumberStyles.None, CultureInfo.InvariantCulture, out seconds) ||
                seconds > UInt32.MaxValue / 1000)
            {
                MessageBox.Show(this, "Enter a whole number of seconds. Use 0 to turn interpolation off.",
                                "GPS interpolation", MessageBoxButton.OK, MessageBoxImage.Information);
                return;
            }
            if (gpsGapMs == seconds * 1000) return;
            gpsGapMs = seconds * 1000;
            if (showingLibrary) { await OpenAllRecordings(); return; }
            if (sourceSurvey == null) return;
            SetRecordingBusy(true);
            try { await DisplayRecording(sourceSurvey, recordingName, false); }
            finally { SetRecordingBusy(false); }
        }

        private static string ElapsedLabel(uint elapsed)
        {
            string format = elapsed >= 3600000 ? @"h\:mm\:ss" : @"mm\:ss";
            return TimeSpan.FromMilliseconds(elapsed).ToString(format, CultureInfo.InvariantCulture);
        }

        private async void MapMissing()
        {
            var choose = new LocationWindow { Owner = this };
            if (choose.ShowDialog() != true) return;
            var original = sourceSurvey;
            string name = recordingName;
            uint gap = gpsGapMs;
            SetRecordingBusy(true);
            try
            {
                var mapped = await Task.Run(() =>
                {
                    if (choose.FixedLocation.HasValue) return original.WithLocations(ms => choose.FixedLocation);
                    var track = GpxTrack.Open(choose.TrackFile);
                    return original.WithLocations(ms => track.Locate(ms, choose.Offset, gap));
                });
                if (mapped.MappedSamples.Count > original.MappedSamples.Count) await DisplayRecording(mapped, name, true);
                else fileStatus.Text = "No missing scans matched the GPX track. Check the offset and GPS gap.";
            }
            catch (Exception error)
            {
                if (!(error is IOException || error is UnauthorizedAccessException || error is InvalidDataException ||
                      error is System.Xml.XmlException || error is ArgumentOutOfRangeException)) throw;
                fileStatus.Text = error.Message;
            }
            finally { SetRecordingBusy(false); }
        }

        private async void SaveMapped() { await SaveRecordingCopy(false); }

        private async void RemoveUnlocated()
        {
            if (survey == null || survey.UnlocatedObservations == 0) return;
            string count = survey.UnlocatedObservations.ToString("N0");
            if (MessageBox.Show(this, "Remove " + count + " unlocated observations in a cleaned copy of the full recording? " +
                "The original recording will be kept.", "Remove unlocated observations", MessageBoxButton.YesNo,
                MessageBoxImage.Question, MessageBoxResult.No) == MessageBoxResult.Yes)
                await SaveRecordingCopy(true);
        }

        private async Task SaveRecordingCopy(bool clean)
        {
            var choose = new SaveFileDialog
            {
                Title = clean ? "Save cleaned recording" : "Save mapped copy", Filter = "WarWaddler recording (*.csv)|*.csv",
                DefaultExt = ".csv", InitialDirectory = CardputerImport.RecordingsFolder, OverwritePrompt = false,
                FileName = Path.GetFileNameWithoutExtension(recordingName) + (clean ? "-cleaned.csv" : "-mapped.csv")
            };
            if (choose.ShowDialog(this) != true) return;
            var data = survey;
            string destination = choose.FileName;
            SetRecordingBusy(true);
            try
            {
                var copy = await Task.Run(() =>
                {
                    data.SaveCopy(destination, clean);
                    return clean ? Survey.LoadFile(destination) : null;
                });
                if (clean) await DisplayRecording(copy, Path.GetFileName(destination), false);
                else fileStatus.Text = "Saved mapped copy  ·  " + Path.GetFileName(destination);
            }
            catch (Exception error)
            {
                if (!(error is IOException || error is UnauthorizedAccessException)) throw;
                fileStatus.Text = error.Message;
            }
            finally { SetRecordingBusy(false); }
        }

        private RadioType SelectedRadio { get { return (RadioType)Math.Max(0, radioPicker.SelectedIndex); } }

        private void UpdateHeatLegend()
        {
            var mode = (HeatmapMode)heatPicker.SelectedIndex;
            heatLegend.Visibility = mode == HeatmapMode.Off ? Visibility.Collapsed : Visibility.Visible;
            int peak = survey == null ? 0 : survey.PeakDetections(SelectedRadio);
            heatTitle.Text = mode == HeatmapMode.DetectionCount ? "Unique signals per marker" : "Signal strength";
            heatRange.Text = peak == 0 ? "No mapped detections" : mode != HeatmapMode.DetectionCount ? "−100 to −40 dBm" :
                             peak == 1 ? "1 detection" : "1 to " + peak.ToString("N0");
        }

        private void FilterNetworks()
        {
            if (survey == null) return;
            string query = search.Text.Trim();
            var radio = SelectedRadio;
            bool onlyLocated = gpsOnly.IsChecked == true;
            var candidates = MatchNetworks(allNetworks, radio, query).ToList();
            var entries = onlyLocated ? MatchNetworks(locatedNetworks, radio, query).ToList() : candidates;
            var last = networks.SelectedItem as DiscoveryRow;
            var rows = entries.Select(network => new DiscoveryRow(network, onlyLocated)).ToList();
            networks.ItemsSource = rows;
            networks.SelectedItem = last == null ? null : rows.FirstOrDefault(row => ReferenceEquals(row.Network, last.Network));
            if (networks.SelectedItem == null) ShowNetwork();
            listStatus.Text = entries.Count == 0 ? "No matching discoveries" : "Sorted by signal strength";
            UpdateSummary(candidates, entries, onlyLocated, radio);
        }

        private static IEnumerable<Network> MatchNetworks(IEnumerable<Network> signals, RadioType radio, string query)
        {
            return signals.Where(net => (radio == RadioType.All || net.Radio == radio) &&
                (query.Length == 0 || net.Id.IndexOf(query, StringComparison.OrdinalIgnoreCase) >= 0));
        }

        private void UpdateSummary(List<Network> candidates, List<Network> shown, bool onlyLocated, RadioType radio)
        {
            var counts = new long[4, 5];
            foreach (var network in shown)
            {
                int row = (int)network.Radio;
                int column = network.Quality == GpsQuality.Verified ? 1 : network.Quality == GpsQuality.Estimated ? 2 : 3;
                long observations = onlyLocated ? network.LocatedObservationCount : network.ObservationCount;
                ++counts[row, 0];
                ++counts[row, column];
                counts[row, 4] += observations;
                ++counts[0, 0];
                ++counts[0, column];
                counts[0, 4] += observations;
            }
            for (int r = 0; r < summary.GetLength(0); ++r)
                for (int c = 0; c < summary.GetLength(1); ++c)
                    summary[r, c].Text = counts[r, c].ToString("N0");
            networkValue.Text = counts[0, 0].ToString("N0");
            int savedScans = survey.SavedScans(radio), mappedScans = survey.SavedScans(radio, true);
            sampleValue.Text = savedScans.ToString("N0");
            sampleValue.ToolTip = String.Format("{0:N0} mapped · {1:N0} without coordinates", mappedScans, savedScans - mappedScans);
            int located = candidates.Count(network => network.Quality != GpsQuality.Unlocated);
            coverage.Text = candidates.Count == 0 ? "GPS coverage —" :
                (located / (double)candidates.Count).ToString("P0") + " GPS coverage";
            coverage.ToolTip = String.Format("{0:N0} of {1:N0} matching unique discoveries and {2:N0} of {3:N0} observations " +
                                             "have verified or estimated GPS, before the GPS-only filter.",
                                             located, candidates.Count, candidates.Sum(net => net.LocatedObservationCount),
                                             candidates.Sum(net => net.ObservationCount));
            coverage.TextTrimming = TextTrimming.CharacterEllipsis;
        }

        private Grid SummaryGrid()
        {
            var grid = new Grid();
            string[] headings = { "Radio", "Unique", "Verified", "Estimated", "Unlocated", "Observations" };
            string[] radios = { "Total", "Wi-Fi", "BLE", "Cellular" };
            Brush[] shades = { Subtle, MainText, Teal, Blue, Subtle, MainText };
            for (int col = 0; col < headings.Length; ++col)
                grid.ColumnDefinitions.Add(new ColumnDefinition());
            for (int row = 0; row <= radios.Length; ++row)
            {
                grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
                for (int col = 0; col < headings.Length; ++col)
                {
                    var label = Label(row == 0 ? headings[col] : col == 0 ? radios[row - 1] : "0",
                                      11, shades[col], row <= 1);
                    label.HorizontalAlignment = col == 0 ? HorizontalAlignment.Left : HorizontalAlignment.Center;
                    label.Margin = new Thickness(1, 1, 1, 1);
                    if (row > 0 && col > 0) summary[row - 1, col - 1] = label;
                    Grid.SetRow(label, row);
                    Grid.SetColumn(label, col);
                    grid.Children.Add(label);
                }
            }
            return grid;
        }

        private void ShowNetwork()
        {
            var item = networks.SelectedItem as DiscoveryRow;
            var network = item == null ? null : item.Network;
            map.SelectNetwork(showingLibrary ? null : network);
            if (network == null) { ShowSample(null); return; }
            var sample = network.BestMappedSample ?? network.BestSample;
            Reading reading = sample.Readings[network.Key];
            string qualityCounts = "● " + network.VerifiedObservationCount.ToString("N0") + " verified  ◇ " +
                (network.LocatedObservationCount - network.VerifiedObservationCount).ToString("N0") + " estimated";
            if (gpsOnly.IsChecked != true)
                qualityCounts += "  — " + (network.ObservationCount - network.LocatedObservationCount).ToString("N0") + " unlocated";
            details.Text = Survey.RadioName(network.Radio) + "  ·  " + network.Id + "\n" + reading.Rssi + " dBm" +
                           (reading.Channel > 0 ? " on channel " + reading.Channel : "") +
                           "  ·  " + item.ObservationLabel + "\n" + qualityCounts + "\n" + CoordinateLabel(sample);
        }

        private void ShowSample(Sample sample)
        {
            if (sample == null)
            {
                details.Text = "Click a map marker or select a signal.";
                return;
            }
            var duration = TimeSpan.FromMilliseconds(sample.Elapsed);
            string elapsed = String.Format(CultureInfo.InvariantCulture, "{0}:{1:00}:{2:00}",
                                           (int)duration.TotalHours, duration.Minutes, duration.Seconds);
            details.Text = CoordinateLabel(sample) + "\n" + elapsed + " into recording  ·  " + sample.Readings.Count +
                           (sample.Readings.Count == 1 ? " detection" : " detections") +
                           "\nWi-Fi " + sample.CountOf(RadioType.Wifi) + "  ·  BLE " + sample.CountOf(RadioType.Bluetooth) +
                           "  ·  Cell " + sample.CountOf(RadioType.Cellular);
            var item = networks.SelectedItem as DiscoveryRow;
            if (item == null) return;
            var network = item.Network;
            Reading reading;
            if (sample.Readings.TryGetValue(network.Key, out reading))
                details.Text += "\n" + Survey.RadioName(reading.Radio) + "  ·  " + reading.Rssi + " dBm";
        }

        private static string CoordinateLabel(Sample sample)
        {
            return sample.HasLocation
                ? String.Format(CultureInfo.InvariantCulture, "{0} receiver position\n{1:0.00000}, {2:0.00000}",
                                Survey.QualityName(sample.Quality), sample.Latitude, sample.Longitude)
                : "Unlocated · No reliable receiver coordinates";
        }

        private sealed class DiscoveryRow
        {
            public Network Network { get; private set; }
            public string Id { get { return Network.Id; } }
            public string Strength { get; private set; }
            public string Description { get; private set; }
            public string Quality { get; private set; }
            public Brush QualityColor { get; private set; }
            public string ObservationLabel { get; private set; }

            public DiscoveryRow(Network network, bool onlyLocated)
            {
                Network = network;
                Reading reading = onlyLocated ? network.BestMappedSample.Readings[network.Key] : network.Best;
                long count = onlyLocated ? network.LocatedObservationCount : network.ObservationCount;
                ObservationLabel = count.ToString("N0") + (count == 1 ? " observation" : " observations");
                Strength = reading.Rssi + " dBm";
                Description = Survey.RadioName(network.Radio) + "  ·  " + ObservationLabel;
                Quality = (network.Quality == GpsQuality.Verified ? "● " :
                           network.Quality == GpsQuality.Estimated ? "◇ " : "— ") + Survey.QualityName(network.Quality);
                QualityColor = network.Quality == GpsQuality.Verified ? Teal :
                               network.Quality == GpsQuality.Estimated ? Blue : Subtle;
            }
        }

        private static DataTemplate DiscoveryTemplate()
        {
            var row = new FrameworkElementFactory(typeof(DockPanel));
            var strength = BoundLabel("Strength", 12, Teal);
            strength.SetValue(DockPanel.DockProperty, Dock.Right);
            strength.SetValue(VerticalAlignmentProperty, VerticalAlignment.Center);
            row.AppendChild(strength);
            var text = new FrameworkElementFactory(typeof(StackPanel));
            var id = BoundLabel("Id", 12, MainText);
            id.SetValue(TextBlock.FontFamilyProperty, new FontFamily("Consolas"));
            text.AppendChild(id);
            text.AppendChild(BoundLabel("Description", 11, Subtle));
            var quality = BoundLabel("Quality", 11, Subtle);
            quality.SetBinding(TextBlock.ForegroundProperty, new Binding("QualityColor"));
            text.AppendChild(quality);
            row.AppendChild(text);
            return new DataTemplate { VisualTree = row };
        }

        private static FrameworkElementFactory BoundLabel(string property, double fontSize, Brush brush)
        {
            var label = new FrameworkElementFactory(typeof(TextBlock));
            label.SetBinding(TextBlock.TextProperty, new Binding(property));
            label.SetValue(TextBlock.FontSizeProperty, fontSize);
            label.SetValue(TextBlock.ForegroundProperty, brush);
            return label;
        }

        private static TextBlock AddStat(Panel parent, string caption)
        {
            var stat = new StackPanel { Margin = new Thickness(8, 4, 8, 7) };
            var value = Label("0", 24, Teal, true);
            stat.Children.Add(value);
            stat.Children.Add(Label(caption, 11, Subtle));
            var frame = Frame(stat, Base);
            frame.Margin = new Thickness(0, 0, 5, 0);
            parent.Children.Add(frame);
            return value;
        }

        private static void AddLegend(Panel parent, string caption, string color, string tooltip)
        {
            var text = Label(caption, 11, SurveyMap.Paint(color));
            text.ToolTip = tooltip;
            text.Margin = new Thickness(0, 0, 10, 0);
            parent.Children.Add(text);
        }

        private static Border Frame(UIElement child, Brush brush)
        {
            return new Border { BorderBrush = Edge, BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(8),
                                Background = brush, Child = child, ClipToBounds = true };
        }

        private static TextBlock Label(string text, double size, Brush brush, bool bold = false)
        {
            return new TextBlock { Text = text, FontSize = size, Foreground = brush,
                                   FontWeight = bold ? FontWeights.SemiBold : FontWeights.Normal,
                                   VerticalAlignment = VerticalAlignment.Center };
        }

        private static Button ActionButton(string text, Action action, bool primary = false, string tooltip = null)
        {
            var button = new Button { Content = text, Background = primary ? CustardTheme.Gold : Panel,
                                      Foreground = MainText, BorderBrush = Edge, Template = CustardTheme.Button,
                                      FontWeight = FontWeights.SemiBold, Margin = new Thickness(5, 0, 0, 0),
                                      Padding = new Thickness(9, 5, 9, 5), MinWidth = 30, ToolTip = tooltip };
            button.Click += (sender, args) => action();
            return button;
        }
    }
}
