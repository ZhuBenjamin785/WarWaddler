using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

namespace SignalRoute
{
    internal sealed partial class IntelligenceWindow
    {
        private void BrainManagement(Panel parent)
        {
            IntelligenceWidgets.Heading(parent, "Brain Management",
                "Snapshot bytes are archived as received. Names and notes are kept in the local library.");
            var general = new WrapPanel();
            parent.Children.Add(general);
            general.Children.Add(IntelligenceWidgets.Button("Export fresh brain", ExportFresh));
            general.Children.Add(IntelligenceWidgets.Button("Reset instructions", () => MessageBox.Show(this,
                "On the idle Cardputer, press I and go to page 13 (Brain Management). Press X to preview a reset, then Enter to confirm. The firmware keeps the previous brain as a backup. Export or save a local backup first if you want another copy.",
                "Reset on the Cardputer", MessageBoxButton.OK, MessageBoxImage.Information)));
            if (catalog.Brains.Count == 0)
            {
                parent.Children.Add(IntelligenceWidgets.Text("Import brain.bin, brain.bak, or an export from the card’s WaddleBrain folder."));
                return;
            }
            var libraryPicker = new ComboBox { ItemsSource = catalog.Brains.OrderBy(item => item.Group).ThenBy(item => item.Name),
                DisplayMemberPath = "DisplayName", SelectedItem = SelectedBrain,
                MinWidth = 160, MaxDropDownHeight = 250, Margin = new Thickness(0, 0, 0, 9) };
            IntelligenceWidgets.Labeled(parent, "Library snapshot", libraryPicker);
            libraryPicker.SelectionChanged += (sender, args) =>
            {
                if (libraryPicker.SelectedItem != null && libraryPicker.SelectedItem != SelectedBrain)
                    brain.SelectedItem = libraryPicker.SelectedItem;
            };
            var entry = SelectedBrain;
            if (entry == null) return;
            BrainSnapshot snapshot = entry.Snapshot;
            parent.Children.Add(IntelligenceWidgets.Card(IntelligenceWidgets.Text(entry.Name + " · " + snapshot.Status +
                "\nSource " + entry.OriginalPath + "\nImported " + entry.Imported.ToLocalTime().ToString("g") +
                (snapshot.HasHeader ? "\n" + snapshot.Versions + " · Header generation " + snapshot.Generation +
                    " · Header CRC32 " + snapshot.Checksum.ToString("X8") : "\nHeader metadata unavailable") +
                (String.IsNullOrWhiteSpace(entry.Notes) ? "" : "\nNotes " + entry.Notes))));
            var buttons = new WrapPanel();
            parent.Children.Add(buttons);
            buttons.Children.Add(IntelligenceWidgets.Button("Edit library details", () => EditLibrary(entry)));
            buttons.Children.Add(IntelligenceWidgets.Button("Check integrity", () => BrainOperation(() =>
            {
                var rechecked = BrainSnapshot.Read(entry.File);
                MessageBox.Show(this, rechecked.Status, Title, MessageBoxButton.OK,
                    rechecked.Valid ? MessageBoxImage.Information : MessageBoxImage.Warning);
            })));
            var backup = IntelligenceWidgets.Button("Save backup copy", () => ExportBrain(entry, true));
            var export = IntelligenceWidgets.Button("Export exact copy", () => ExportBrain(entry, false));
            var restore = IntelligenceWidgets.Button("Prepare card restore", () => RestoreBrain(entry), true);
            backup.IsEnabled = export.IsEnabled = snapshot.Valid;
            restore.IsEnabled = snapshot.CanRestore;
            buttons.Children.Add(backup); buttons.Children.Add(export); buttons.Children.Add(restore);
            if (!snapshot.Valid)
            {
                parent.Children.Add(IntelligenceWidgets.Text("Estimates and transfer are unavailable for this snapshot. The original remains in the archive."));
                return;
            }
            var stats = new WrapPanel();
            parent.Children.Add(stats);
            IntelligenceWidgets.Metric(stats, "Learning experiences", snapshot.Counters[0].ToString("N0"));
            IntelligenceWidgets.Metric(stats, "Explored contexts", snapshot.Counters[3] + "/" + BrainSnapshot.ContextCount);
            IntelligenceWidgets.Metric(stats, "Trained actions", snapshot.Counters[4] + "/" + BrainSnapshot.ActionCount);
            IntelligenceWidgets.Metric(stats, "Learning coverage", snapshot.Coverage.ToString("P1"));
            IntelligenceWidgets.Heading(parent, "Read-only context-action table");
            IntelligenceWidgets.Table(parent, ActionRows(snapshot, null, false), ActionColumns, height: 250);
            RecentTable(parent, snapshot, null, false);
            Comparisons(parent, entry);
        }

        private void EditLibrary(BrainLibraryEntry entry)
        {
            var name = new TextBox { Text = entry.Name, Margin = new Thickness(0, 0, 0, 8), MaxLength = 100 };
            var group = new TextBox { Text = entry.Group ?? "", Margin = new Thickness(0, 0, 0, 8), MaxLength = 60 };
            var notes = new TextBox { Text = entry.Notes, AcceptsReturn = true, TextWrapping = TextWrapping.Wrap,
                Height = 130, VerticalScrollBarVisibility = ScrollBarVisibility.Auto, Margin = new Thickness(0, 0, 0, 12), MaxLength = 4000 };
            var edit = new Window { Owner = this, Title = "Edit local brain entry", Width = 460, SizeToContent = SizeToContent.Height,
                WindowStartupLocation = WindowStartupLocation.CenterOwner, Background = CustardTheme.Background };
            var body = new StackPanel { Margin = new Thickness(17) };
            edit.Content = body;
            body.Children.Add(IntelligenceWidgets.Text("Name"));
            body.Children.Add(name);
            body.Children.Add(IntelligenceWidgets.Text("Group (optional)"));
            body.Children.Add(group);
            body.Children.Add(IntelligenceWidgets.Text("Notes"));
            body.Children.Add(notes);
            body.Children.Add(IntelligenceWidgets.Button("Save metadata", () => BrainOperation(() =>
            {
                IntelligenceLibrary.Label(entry, name.Text, notes.Text, group.Text);
                edit.DialogResult = true;
            }), true));
            if (edit.ShowDialog() == true)
            {
                updating = true;
                brain.Items.Refresh();
                brain.SelectedItem = entry;
                updating = false;
                RefreshView();
            }
        }

        private void ExportBrain(BrainLibraryEntry entry, bool backup)
        {
            var picker = new SaveFileDialog { FileName = backup ? "brain-backup.bin" : "Brain-export.bin",
                Filter = "WaddleBrain snapshot|*.bin", AddExtension = true, DefaultExt = ".bin", OverwritePrompt = false };
            if (picker.ShowDialog(this) != true) return;
            BrainOperation(() =>
            {
                IntelligenceLibrary.ExactCopy(entry, picker.FileName);
                status.Text = "Verified exact copy saved to " + picker.FileName;
            });
        }

        private void ExportFresh()
        {
            var picker = new SaveFileDialog { FileName = "Fresh-brain.bin", Filter = "WaddleBrain snapshot|*.bin",
                DefaultExt = ".bin", AddExtension = true, OverwritePrompt = false };
            if (picker.ShowDialog(this) != true) return;
            BrainOperation(() =>
            {
                IntelligenceLibrary.ExportEmpty(picker.FileName);
                status.Text = "Verified untrained snapshot saved to " + picker.FileName;
            });
        }

        private void RestoreBrain(BrainLibraryEntry entry)
        {
            string folder = ChooseFolder("Select the microSD root or a staging folder for WaddleBrain/Import.bin.");
            if (folder == null) return;
            BrainOperation(() =>
            {
                string pending = library.PrepareRestore(entry, folder, summary => MessageBox.Show(this, summary,
                    "Prepare brain restore", MessageBoxButton.YesNo, MessageBoxImage.Warning, MessageBoxResult.No) == MessageBoxResult.Yes);
                if (pending == null) return;
                status.Text = "Compatible snapshot staged at " + pending;
                MessageBox.Show(this, "On the idle Cardputer, open Brain Management (I, page 13), press U to preview the staged file, and press Enter to confirm.",
                    "Brain restore staged", MessageBoxButton.OK, MessageBoxImage.Information);
            });
        }

        private void BrainOperation(Action task)
        {
            try { task(); }
            catch (Exception error)
            {
                if (!IntelligenceLibrary.FileError(error) && !(error is ArgumentException)) throw;
                MessageBox.Show(this, error.Message, Title, MessageBoxButton.OK, MessageBoxImage.Warning);
            }
        }

        private void Comparisons(Panel parent, BrainLibraryEntry baseline)
        {
            IntelligenceWidgets.Heading(parent, "Compare snapshots",
                "The selected brain is the reference. Select one or more library entries to compare. Save generations do not establish lineage or model quality.");
            var candidates = catalog.Brains.Where(entry => entry != baseline).ToArray();
            if (candidates.Length == 0)
            {
                parent.Children.Add(IntelligenceWidgets.Text("Import another snapshot to compare learned coverage and reward estimates."));
                return;
            }
            var selection = new ListBox { ItemsSource = candidates, SelectionMode = SelectionMode.Extended,
                Height = 85, BorderBrush = CustardTheme.Border, Margin = new Thickness(0, 0, 0, 8) };
            parent.Children.Add(selection);
            var results = new StackPanel();
            parent.Children.Add(results);
            selection.SelectionChanged += (sender, args) =>
            {
                results.Children.Clear();
                var chosen = selection.SelectedItems.Cast<BrainLibraryEntry>().ToArray();
                var compatible = chosen.Where(entry => BrainSnapshot.Comparable(baseline.Snapshot, entry.Snapshot)).ToArray();
                foreach (var item in chosen.Except(compatible))
                    results.Children.Add(IntelligenceWidgets.Card(IntelligenceWidgets.Text(item.Name + " · Incompatible or invalid snapshot. Numerical comparison unavailable.")));
                if (compatible.Length == 0) return;
                IntelligenceWidgets.Table(results, SummaryComparison(baseline, compatible),
                    new[] { "Snapshot", "Generation", "Experiences", "Coverage", "Contexts", "Actions",
                        "Economy n", "Balanced n", "Performance n", "New contexts", "New actions", "Changed preferences" }, height: 150);
                var charts = new WrapPanel();
                results.Children.Add(charts);
                var snapshots = new[] { baseline }.Concat(compatible).ToArray();
                IntelligenceWidgets.Bars(charts, "Trained context-action pairs", snapshots.Select(item => IntelligenceView.Pair(item.Name, item.Snapshot.Counters[4])));
                IntelligenceWidgets.Bars(charts, "Cumulative learning experiences", snapshots.Select(item => IntelligenceView.Pair(item.Name, item.Snapshot.Counters[0])));
                var picker = IntelligenceWidgets.Choice("Compare matrix with", compatible.Select(entry => entry.Name));
                IntelligenceWidgets.Labeled(results, "Side-by-side learned matrices", picker);
                var comparison = new StackPanel();
                results.Children.Add(comparison);
                Action draw = () =>
                {
                    comparison.Children.Clear();
                    if (picker.SelectedIndex < 0) return;
                    var target = compatible[picker.SelectedIndex];
                    IntelligenceWidgets.Heading(comparison, baseline.Name + " ↔ " + target.Name);
                    IntelligenceWidgets.Table(comparison, ComparisonRows(baseline.Snapshot, target.Snapshot),
                        new[] { "Context", "Profile", "Reference estimate", "Reference n", "Compared estimate", "Compared n",
                            "Reward delta", "Change", "Reference preference", "Compared preference" }, height: 310);
                    if (baseline.Snapshot.Format == BrainSnapshot.FormatVersion && target.Snapshot.Format == BrainSnapshot.FormatVersion)
                    {
                        IntelligenceWidgets.Heading(comparison, "Adaptive preference changes");
                        var changed = Enumerable.Range(0, BrainSnapshot.ContextCount).Select(index => new {
                            Context = new BrainContext(index),
                            Before = BrainContext.Preference(baseline.Snapshot, index, recent: true).Label,
                            After = BrainContext.Preference(target.Snapshot, index, recent: true).Label
                        }).Where(item => item.Before != item.After).ToArray();
                        if (changed.Length == 0) comparison.Children.Add(IntelligenceWidgets.Text("Adaptive preference labels match for these snapshots."));
                        else IntelligenceWidgets.Table(comparison, changed.Select(item => new CenterRow(item.Context.ToString(), item.Before, item.After)),
                            new[] { "Context", baseline.Name, target.Name }, height: 165);
                    }
                    IntelligenceWidgets.Heading(comparison, "Lifetime counters");
                    IntelligenceWidgets.Table(comparison, BrainSnapshot.CounterNames.Select((name, index) => new CenterRow(name,
                        baseline.Snapshot.Counters[index].ToString("N0"), target.Snapshot.Counters[index].ToString("N0"))),
                        new[] { "Counter", baseline.Name, target.Name }, height: 190);
                };
                picker.SelectionChanged += (pickerSender, pickerArgs) => draw();
                draw();
            };
        }

        private static IEnumerable<CenterRow> SummaryComparison(BrainLibraryEntry baseline, BrainLibraryEntry[] items)
        {
            foreach (var entry in new[] { baseline }.Concat(items))
            {
                var data = entry.Snapshot;
                var totals = ProfileCounts(data).Select(item => item.Value.ToString("N0")).ToArray();
                int trained = 0, contexts = 0, preferences = 0;
                for (int i = 0; i < BrainSnapshot.ContextCount; ++i)
                {
                    bool before = false, after = false;
                    for (int a = 0; a < 3; ++a)
                    {
                        int flat = i * 3 + a;
                        bool knownBefore = baseline.Snapshot.Actions[flat].Count > 0;
                        bool knownAfter = data.Actions[flat].Count > 0;
                        before |= knownBefore; after |= knownAfter;
                        if (knownAfter && !knownBefore) ++trained;
                    }
                    if (after && !before) ++contexts;
                    if (BrainContext.Preference(data, i).Label != BrainContext.Preference(baseline.Snapshot, i).Label) ++preferences;
                }
                yield return new CenterRow(entry == baseline ? entry.Name + " (reference)" : entry.Name, data.Generation.ToString(),
                    data.Counters[0].ToString("N0"), data.Coverage.ToString("P1"), data.Counters[3].ToString(), data.Counters[4].ToString(),
                    totals[0], totals[1], totals[2], contexts.ToString(), trained.ToString(), preferences.ToString());
            }
        }

        internal static IEnumerable<CenterRow> ComparisonRows(BrainSnapshot before, BrainSnapshot after)
        {
            if (!BrainSnapshot.Comparable(before, after)) yield break;
            for (int i = 0; i < BrainSnapshot.ContextCount; ++i)
            {
                var first = BrainContext.Preference(before, i);
                var second = BrainContext.Preference(after, i);
                for (int a = 0; a < 3; ++a)
                {
                    var old = before.Actions[i * 3 + a];
                    var current = after.Actions[i * 3 + a];
                    yield return new CenterRow(new BrainContext(i).ToString(), BrainContext.Profiles[a],
                        old.Reward, old.Count.ToString("N0"), current.Reward, current.Count.ToString("N0"),
                        old.Count > 0 && current.Count > 0 ? (current.Estimate - old.Estimate).ToString("+0.000;-0.000;0.000") : "Unavailable",
                        BrainSnapshot.Compare(old, current), first.Label, second.Label);
                }
            }
        }
    }
}
