using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using Microsoft.Win32;
using FolderBrowserDialog = System.Windows.Forms.FolderBrowserDialog;

namespace SignalRoute
{
    internal sealed partial class IntelligenceWindow : Window
    {
        private readonly IntelligenceLibrary library;
        private IntelligenceCatalog catalog = new IntelligenceCatalog();
        private IntelligenceView view;
        private CancellationTokenSource loading;
        private int renderRequest;
        private readonly TextBlock status = IntelligenceWidgets.Text("", 12);
        private readonly TextBlock scopeLabel = IntelligenceWidgets.Text("", 12);
        private readonly ListBox sessions = new ListBox { SelectionMode = SelectionMode.Extended, Height = 83, MinWidth = 180 };
        private readonly ComboBox brain = IntelligenceWidgets.Choice("Brain snapshot", new[] { "No snapshot selected" });
        private readonly ComboBox scope = IntelligenceWidgets.Choice("Overview scope", new[] { "Historical sessions", "Selected brain lifetime", "Date range (UTC)" });
        private readonly ComboBox profile = Topic("Profile", BrainContext.Profiles);
        private readonly ComboBox movement = Topic("Movement", BrainContext.Movements);
        private readonly ComboBox radio = Topic("Radio activity", BrainContext.RadioLevels);
        private readonly ComboBox battery = Topic("Battery band", BrainContext.BatteryLevels);
        private readonly ComboBox gps = Topic("GPS quality", BrainContext.GpsLevels);
        private readonly ComboBox reward = Topic("Reward version", new string[0]);
        private readonly DatePicker from = new DatePicker { Margin = new Thickness(0, 0, 6, 5) };
        private readonly DatePicker through = new DatePicker { Margin = new Thickness(0, 0, 6, 5) };
        private readonly WrapPanel navigation = new WrapPanel();
        private readonly ContentControl contentHost = new ContentControl();
        private readonly Button importFiles, importFolder, cancel;
        private readonly Expander filters;
        private bool updating, closed;
        private int page;
        private const int OverviewPage = 0, LearningPage = 1, EnvironmentPage = 2, PerformancePage = 3,
                          DecisionPage = 4, SessionPage = 5, BrainPage = 6;
        private static readonly string[] Pages = { "Overview", "Learning Analytics", "Environmental Intelligence",
            "Profile Performance", "Decision History", "Session Analysis", "Brain Management" };
        private BrainLibraryEntry SelectedBrain { get { return brain.SelectedItem as BrainLibraryEntry; } }

        public IntelligenceWindow() : this(IntelligenceLibrary.Local()) { }

        internal IntelligenceWindow(IntelligenceLibrary library)
        {
            this.library = library;
            Title = "WaddleBrain Intelligence Center";
            Width = 1330; Height = 910; MinWidth = 890; MinHeight = 620;
            WindowStartupLocation = WindowStartupLocation.CenterOwner;
            Background = CustardTheme.Background; Foreground = CustardTheme.Ink;
            FontFamily = new FontFamily("Segoe UI");
            UseLayoutRounding = true;
            var root = new DockPanel { Margin = new Thickness(22, 16, 21, 12) };
            Content = root;
            var masthead = new StackPanel();
            AddDock(root, masthead, Dock.Top);
            var header = new DockPanel { Margin = new Thickness(0, 0, 0, 9) };
            masthead.Children.Add(header);
            var buttons = new WrapPanel { VerticalAlignment = VerticalAlignment.Center };
            AddDock(header, buttons, Dock.Right);
            importFiles = IntelligenceWidgets.Button("Import files", PickFiles, true);
            importFolder = IntelligenceWidgets.Button("Import folder / microSD", PickFolder);
            cancel = IntelligenceWidgets.Button("Cancel import", () => { if (loading != null) loading.Cancel(); });
            cancel.IsEnabled = false;
            buttons.Children.Add(importFiles); buttons.Children.Add(importFolder); buttons.Children.Add(cancel);
            AddDock(header, IntelligenceWidgets.Card(new WaddleDuck { Width = 43, Height = 43 }), Dock.Left);
            var heading = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
            heading.Children.Add(IntelligenceWidgets.Text("WaddleBrain Intelligence Center", 25, true));
            heading.Children.Add(IntelligenceWidgets.Text("Session analytics and brain library · Stored locally", 12));
            header.Children.Add(heading);
            navigation.Margin = new Thickness(0, 0, 0, 4);
            masthead.Children.Add(navigation);
            RefreshNavigation();
            var filterControls = new WrapPanel();
            filters = new Expander { Header = "Filters and data scope", IsExpanded = false, Content = filterControls,
                Margin = new Thickness(0, 2, 0, 8), Padding = new Thickness(6), Background = CustardTheme.Paper };
            masthead.Children.Add(filters);
            AutomationProperties.SetName(sessions, "Waddles. Use Control or Shift to select multiple; no selection shows all.");
            IntelligenceWidgets.Labeled(filterControls, "Waddles · Select none for all", sessions);
            IntelligenceWidgets.Labeled(filterControls, "Overview scope", scope);
            IntelligenceWidgets.Labeled(filterControls, "Persistent brain", brain);
            IntelligenceWidgets.Labeled(filterControls, "From (UTC)", from);
            IntelligenceWidgets.Labeled(filterControls, "Through (UTC)", through);
            foreach (var pair in new[] { Tuple.Create("Profile", profile), Tuple.Create("Movement", movement),
                Tuple.Create("Radio", radio), Tuple.Create("Battery", battery), Tuple.Create("GPS", gps), Tuple.Create("Reward version", reward) })
                IntelligenceWidgets.Labeled(filterControls, pair.Item1, pair.Item2);
            filterControls.Children.Add(IntelligenceWidgets.Button("Clear filters", ClearFilters));
            filterControls.Children.Add(IntelligenceWidgets.Button("Import saved USB recordings", () =>
            {
                if (Directory.Exists(CardputerImport.RecordingsFolder)) LoadCatalog(new[] { CardputerImport.RecordingsFolder });
                else status.Text = "There are no saved USB recordings to import.";
            }));
            scopeLabel.Margin = new Thickness(0, 0, 0, 7);
            masthead.Children.Add(scopeLabel);
            status.Margin = new Thickness(0, 7, 0, 0);
            DockPanel.SetDock(status, Dock.Bottom); root.Children.Add(status);
            var scroll = new ScrollViewer { VerticalScrollBarVisibility = ScrollBarVisibility.Auto, Content = contentHost };
            root.Children.Add(scroll);

            sessions.SelectionChanged += (sender, args) => RefreshView();
            foreach (var control in new[] { scope, brain, profile, movement, radio, battery, gps, reward })
                control.SelectionChanged += (sender, args) => RefreshView();
            from.SelectedDateChanged += (sender, args) => RefreshView();
            through.SelectedDateChanged += (sender, args) => RefreshView();
            Loaded += (sender, args) => LoadCatalog(null);
            Closed += (sender, args) =>
            {
                closed = true; ++renderRequest;
                if (loading != null) loading.Cancel();
            };
        }

        private static void AddDock(DockPanel parent, UIElement child, Dock position)
        { DockPanel.SetDock(child, position); parent.Children.Add(child); }

        private static ComboBox Topic(string title, IEnumerable<string> values)
        { return IntelligenceWidgets.Choice(title, new[] { "All" }.Concat(values)); }

        private static string SelectedValue(ComboBox combo)
        { return combo.SelectedIndex <= 0 ? null : combo.SelectedItem as string; }

        private void RefreshNavigation()
        {
            navigation.Children.Clear();
            for (int i = 0; i < Pages.Length; ++i)
            {
                int selected = i;
                navigation.Children.Add(IntelligenceWidgets.Button(Pages[i], () =>
                {
                    page = selected;
                    RefreshNavigation();
                    Render();
                }, selected == page));
            }
        }

        private void ClearFilters()
        {
            updating = true;
            sessions.UnselectAll();
            foreach (var control in new[] { profile, movement, radio, battery, gps, reward, scope }) control.SelectedIndex = 0;
            from.SelectedDate = through.SelectedDate = null;
            updating = false;
            RefreshView();
        }

        private void PickFiles()
        {
            var dialog = new OpenFileDialog { Multiselect = true,
                Filter = "WarWaddler CSV and brain files|*.csv;*.bin;*.bak;*.tmp|All files|*.*" };
            if (dialog.ShowDialog(this) == true) LoadCatalog(dialog.FileNames);
        }

        private void PickFolder()
        {
            string folder = ChooseFolder("Select a microSD card or a folder containing WarWaddler files.");
            if (folder != null) LoadCatalog(new[] { folder });
        }

        private static string ChooseFolder(string description)
        {
            using (var chooser = new FolderBrowserDialog { Description = description, ShowNewFolderButton = true })
                return chooser.ShowDialog() == System.Windows.Forms.DialogResult.OK ? chooser.SelectedPath : null;
        }

        private async void LoadCatalog(string[] paths)
        {
            if (loading != null) return;
            var job = loading = new CancellationTokenSource();
            var token = job.Token;
            var progress = new Progress<string>(message => { if (!closed && loading == job) status.Text = message; });
            importFiles.IsEnabled = importFolder.IsEnabled = false;
            cancel.IsEnabled = true;
            status.Text = paths == null ? "Reading local intelligence archive…" : "Discovering WarWaddler files…";
            try
            {
                var loaded = await Task.Run(() => paths == null ? library.Load(token) :
                    library.Import(paths, token, ((IProgress<string>)progress).Report));
                if (closed) return;
                SetCatalog(loaded);
                status.Text = paths == null ? "Local archive loaded." : loaded.Added.ToString("N0") + " new files · " +
                    loaded.Duplicates.ToString("N0") + " duplicate files skipped";
                if (paths != null) ShowImportResult(loaded);
            }
            catch (OperationCanceledException)
            {
                if (!closed)
                {
                    status.Text = "Import cancelled. Fully archived files are available the next time the archive opens.";
                }
            }
            catch (Exception error)
            {
                if (!IntelligenceLibrary.FileError(error)) throw;
                if (!closed) status.Text = error.Message;
            }
            finally
            {
                job.Dispose(); loading = null;
                if (!closed) { importFiles.IsEnabled = importFolder.IsEnabled = true; cancel.IsEnabled = false; }
            }
        }

        private void SetCatalog(IntelligenceCatalog loaded)
        {
            var selected = new HashSet<string>(sessions.SelectedItems.Cast<WaddleSession>().Select(item => item.Id));
            string brainPath = SelectedBrain == null ? null : SelectedBrain.File;
            updating = true;
            catalog = loaded;
            sessions.ItemsSource = loaded.Sessions;
            sessions.DisplayMemberPath = "Id";
            foreach (var session in loaded.Sessions.Where(item => selected.Contains(item.Id))) sessions.SelectedItems.Add(session);
            brain.ItemsSource = loaded.Brains;
            brain.DisplayMemberPath = "DisplayName";
            brain.SelectedItem = loaded.Brains.FirstOrDefault(item => item.File == brainPath);
            if (SelectedBrain == null && loaded.Brains.Count > 0) brain.SelectedItem = loaded.Brains.FirstOrDefault(item => item.Snapshot.Valid) ?? loaded.Brains[0];
            var versions = loaded.Sessions.SelectMany(session => session.Rows(IntelligenceKind.E).Concat(session.Rows(IntelligenceKind.L)))
                .Select(row => row.UInt("reward_version")).Where(value => value.HasValue).Distinct().OrderBy(value => value)
                .Select(value => value.Value.ToString());
            string previous = SelectedValue(reward);
            reward.ItemsSource = new[] { "All" }.Concat(versions).ToArray();
            reward.SelectedItem = previous;
            if (reward.SelectedIndex < 0) reward.SelectedIndex = 0;
            updating = false;
            RefreshView();
        }

        private async void RefreshView()
        {
            if (updating || closed) return;
            int generation = ++renderRequest;
            var selected = sessions.SelectedItems.Cast<WaddleSession>().ToArray();
            if (selected.Length == 0) selected = catalog.Sessions.ToArray();
            uint version;
            bool dateMode = scope.SelectedIndex == 2 || from.SelectedDate.HasValue || through.SelectedDate.HasValue;
            var filter = new IntelligenceFilter { From = from.SelectedDate, Through = through.SelectedDate,
                Profile = SelectedValue(profile), Movement = SelectedValue(movement), Radio = SelectedValue(radio),
                Battery = SelectedValue(battery), Gps = SelectedValue(gps),
                RewardVersion = UInt32.TryParse(SelectedValue(reward), out version) ? version : (uint?)null };
            bool reversed = filter.From.HasValue && filter.Through.HasValue && filter.From > filter.Through;
            var updated = await Task.Run(() => new IntelligenceView(
                (reversed ? Enumerable.Empty<WaddleSession>() : selected.Where(session => !dateMode || session.StartUtc.HasValue))
                .ToArray(), filter));
            if (closed || generation != renderRequest) return;
            view = updated;
            scopeLabel.Text = reversed ? "Choose a start date on or before the end date." :
                (dateMode ? "Dated history · UTC · " : "Historical logs · ") + updated.Sessions.Length.ToString("N0") +
                " selected waddles" + (dateMode && selected.Any(item => !item.StartUtc.HasValue) ?
                    " · " + selected.Count(item => !item.StartUtc.HasValue) + " undated excluded" : "") +
                (SelectedBrain == null ? "" : "  |  Snapshot: " + SelectedBrain.Name);
            Render();
        }

        private void Render()
        {
            if (view == null) return;
            var result = new StackPanel { Margin = new Thickness(0, 0, 8, 3) };
            contentHost.Content = result;
            switch (page)
            {
                case OverviewPage: Overview(result); break;
                case LearningPage: Learning(result); break;
                case EnvironmentPage: EnvironmentView(result); break;
                case PerformancePage: Performance(result); break;
                case DecisionPage: Decisions(result); break;
                case SessionPage: Session(result); break;
                case BrainPage: BrainManagement(result); break;
            }
        }

        private void ShowImportResult(IntelligenceCatalog data)
        {
            var panel = new StackPanel { Margin = new Thickness(18) };
            IntelligenceWidgets.Heading(panel, data.Added + " files archived · " + data.Duplicates + " duplicates skipped",
                "Counts below are the full local archive after import.");
            var counts = new WrapPanel();
            panel.Children.Add(counts);
            IntelligenceWidgets.Metric(counts, "Imported waddles", data.Sessions.Count.ToString("N0"));
            IntelligenceWidgets.Metric(counts, "Observations", data.Sessions.Sum(item => (long)item.Observations).ToString("N0"));
            foreach (var kind in new[] { IntelligenceKind.T, IntelligenceKind.E, IntelligenceKind.L, IntelligenceKind.S, IntelligenceKind.A })
                IntelligenceWidgets.Metric(counts, KindName(kind), data.Sessions.Sum(session => (long)session.Rows(kind).Count()).ToString("N0"));
            IntelligenceWidgets.Metric(counts, "Brain snapshots", data.Brains.Count.ToString("N0"));
            IntelligenceWidgets.Metric(counts, "Compatible snapshots", data.Brains.Count(item => item.Snapshot.CanRestore).ToString("N0"));
            if (data.Warnings.Count != 0 || data.ImportWarnings.Count != 0)
            {
                IntelligenceWidgets.Heading(panel, "Import warnings");
                panel.Children.Add(new ListBox { ItemsSource = data.ImportWarnings.Concat(data.Warnings).ToArray(),
                    Height = 190, BorderBrush = CustardTheme.Border });
            }
            var report = new Window { Title = "Intelligence import summary", Owner = this, Width = 700, SizeToContent = SizeToContent.Height,
                MaxHeight = 690, WindowStartupLocation = WindowStartupLocation.CenterOwner, Background = CustardTheme.Background,
                Content = new ScrollViewer { Content = panel, VerticalScrollBarVisibility = ScrollBarVisibility.Auto } };
            panel.Children.Add(IntelligenceWidgets.Button("Done", report.Close, true));
            report.ShowDialog();
        }

        private static string KindName(IntelligenceKind kind)
        {
            switch (kind)
            {
                case IntelligenceKind.T: return "Telemetry records";
                case IntelligenceKind.E: return "Evaluations";
                case IntelligenceKind.L: return "Learning events";
                case IntelligenceKind.S: return "Shadow events";
                case IntelligenceKind.A: return "Autonomous events";
                default: return kind.ToString();
            }
        }
    }
}
