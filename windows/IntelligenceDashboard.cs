using System;
using System.Collections.Generic;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace SignalRoute
{
    internal sealed partial class IntelligenceWindow
    {
        private void Overview(Panel parent)
        {
            bool lifetime = scope.SelectedIndex == 1;
            var item = SelectedBrain;
            IntelligenceWidgets.Heading(parent, lifetime ? "Lifetime learning · Selected snapshot" : "Waddle overview · Historical logs",
                item == null ? "Import a Cardputer brain snapshot to view lifetime learning. Session charts use imported logs." :
                item.Name + " · " + item.Snapshot.Status);
            var cards = new WrapPanel();
            parent.Children.Add(cards);
            if (lifetime)
            {
                if (item != null && item.Snapshot.Valid)
                {
                    var snapshot = item.Snapshot;
                    foreach (int index in new[] { 0, 7, 8, 9, 11, 10, 5, 6, 3, 4 })
                        IntelligenceWidgets.Metric(cards, BrainSnapshot.CounterNames[index], snapshot.Counters[index].ToString("N0"));
                    IntelligenceWidgets.Metric(cards, "Accepted including negatives",
                        ((ulong)snapshot.Counters[7] + snapshot.Counters[8]).ToString("N0"));
                    IntelligenceWidgets.Metric(cards, "Action coverage", snapshot.Coverage.ToString("P1"), "Trained context-action pairs / 324.");
                    IntelligenceWidgets.Metric(cards, "Save generation", snapshot.Generation.ToString());
                    IntelligenceWidgets.Metric(cards, "Lifetime decisions", "Unavailable", "The snapshot stores applied transitions and exploration and exploitation counters. It has no total controller decision count.");
                    var usage = new WrapPanel();
                    parent.Children.Add(usage);
                    IntelligenceWidgets.Bars(usage, "Experiences by trained action", ProfileCounts(snapshot));
                    IntelligenceWidgets.Bars(usage, "Recommendation counters", new[] {
                        IntelligenceView.Pair("Exploration", snapshot.Counters[5]), IntelligenceView.Pair("Exploitation", snapshot.Counters[6]) });
                    IntelligenceWidgets.Bars(usage, "Learning coverage · 324 possible", new[] {
                        IntelligenceView.Pair("Trained", snapshot.Counters[4]), IntelligenceView.Pair("Untrained", BrainSnapshot.ActionCount - snapshot.Counters[4]) });
                }
                else parent.Children.Add(IntelligenceWidgets.Text("Select a compatible brain to see its cumulative counts."));
                IntelligenceWidgets.Heading(parent, "Historical progression", "A snapshot is a single state. The charts below use imported sessions and current filters.");
            }
            var history = view.Learning;
            var decisions = view.DecisionRecords().ToArray();
            var accepted = history.Where(IntelligenceView.Accepted).ToArray();
            if (!lifetime)
            {
                IntelligenceWidgets.Metric(cards, "Learning events", history.Length.ToString("N0"));
                IntelligenceWidgets.Metric(cards, "Accepted experiences", accepted.Length.ToString("N0"));
                IntelligenceWidgets.Metric(cards, "Confirmed negative", accepted.Count(row => row.Field("outcome") == "negative").ToString("N0"));
                IntelligenceWidgets.Metric(cards, "Rejected", history.Count(row => row.Field("outcome") == "rejected").ToString("N0"));
                IntelligenceWidgets.Metric(cards, "Ended waddles", view.Sessions.Count(session => session.Duration.HasValue &&
                    view.Filter.Matches(session, session.Duration.Value)).ToString("N0"));
                IntelligenceWidgets.Metric(cards, "Autonomous decision records", decisions.Count(group => group.Events[0].Kind == IntelligenceKind.A &&
                    (group.Recommendation != null || group.Events.Any(row => row.Event == "decision" || row.Event == "safety_fallback"))).ToString("N0"));
                IntelligenceWidgets.Metric(cards, "Applied transitions", decisions.Count(group => group.Applied).ToString("N0"));
                IntelligenceWidgets.Metric(cards, "Explored contexts in logs", accepted.Select(row => row.OwnContext.Index).Where(i => i >= 0).Distinct().Count().ToString("N0"));
                IntelligenceWidgets.Metric(cards, "Action coverage in logs", (ExperiencePairs(accepted) / (double)BrainSnapshot.ActionCount).ToString("P1"));
                if (item != null && item.Snapshot.Valid) IntelligenceWidgets.Metric(cards, "Selected brain generation", item.Snapshot.Generation.ToString());
            }
            var charts = new WrapPanel();
            parent.Children.Add(charts);
            IntelligenceWidgets.Bars(charts, "Learning event outcomes", IntelligenceView.Count(history.Select(row => row.Field("outcome"))));
            IntelligenceWidgets.Bars(charts, "Historical profile use", view.ProfileTimes(), " min");
            IntelligenceWidgets.Bars(charts, "Recommendation selection", IntelligenceView.Count(decisions.Where(itemDecision =>
                itemDecision.Recommendation != null).Select(value => value.Recommendation.Field("selection_type"))));
            IntelligenceWidgets.Bars(charts, "Observed context-action coverage", new[] {
                IntelligenceView.Pair("In imported learning events", ExperiencePairs(accepted)),
                IntelligenceView.Pair("Outside these logs", BrainSnapshot.ActionCount - ExperiencePairs(accepted)) });
            Progression(parent, accepted);
            DailyTrends(parent, accepted);
            ShowInsights(parent);
        }

        private void DailyTrends(Panel parent, DiagnosticRow[] accepted)
        {
            var records = accepted.Where(row => UtcDay(row).HasValue).GroupBy(row => UtcDay(row).Value)
                .OrderBy(group => group.Key).ToArray();
            if (records.Length == 0) return;
            IntelligenceWidgets.Heading(parent, "Dated learning history · UTC",
                "Daily totals use the recording’s explicit UTC clock. Cumulative totals cover the displayed import and filters. Undated sessions are excluded.");
            var seen = new HashSet<string>();
            int accumulated = 0;
            var rows = new List<CenterRow>();
            foreach (var day in records)
            {
                accumulated += day.Count();
                foreach (var row in day.Where(row => row.OwnContext.Index >= 0 && BrainContext.Profiles.Contains(row.Profile)))
                    seen.Add(row.OwnContext.Index + "/" + row.Profile);
                rows.Add(new CenterRow(day.Key.ToString("yyyy-MM-dd"), day.Count().ToString("N0"), accumulated.ToString("N0"),
                    (seen.Count / (double)BrainSnapshot.ActionCount).ToString("P1")));
            }
            IntelligenceWidgets.Table(parent, rows, new[] { "UTC day", "Accepted", "Accumulated", "Action coverage" }, height: 185);
        }

        private static DateTime? UtcDay(DiagnosticRow row)
        {
            var start = row.Session.StartUtc;
            if (!start.HasValue || start.Value.UtcTicks > DateTimeOffset.MaxValue.UtcTicks - (long)row.Elapsed * TimeSpan.TicksPerMillisecond)
                return null;
            return start.Value.UtcDateTime.AddMilliseconds(row.Elapsed).Date;
        }

        private static int ExperiencePairs(IEnumerable<DiagnosticRow> accepted)
        {
            return accepted.Where(row => row.OwnContext.Index >= 0 && BrainContext.Profiles.Contains(row.Profile))
                .Select(row => new { Context = row.OwnContext.Index, row.Profile }).Distinct().Count();
        }

        private static IEnumerable<KeyValuePair<string, double>> ProfileCounts(BrainSnapshot brain)
        {
            return BrainContext.Profiles.Select((name, index) => IntelligenceView.Pair(name,
                brain.Actions.Where((action, offset) => offset % 3 == index).Sum(action => (double)action.Count)));
        }

        private void Progression(Panel parent, DiagnosticRow[] accepted)
        {
            IntelligenceWidgets.Heading(parent, "Learning and reward progression",
                "Each waddle has its own elapsed clock. Coverage shows distinct context-action pairs in the displayed log.");
            var eligibleSessions = new HashSet<WaddleSession>(accepted.Concat(view.Evaluations.Where(row => row.Eligible)).Select(row => row.Session));
            var choices = view.Sessions.Where(eligibleSessions.Contains).ToArray();
            if (choices.Length == 0)
            { parent.Children.Add(IntelligenceWidgets.Text("Import evaluation and learning CSVs to see measured progression.")); return; }
            var picker = IntelligenceWidgets.Choice("Progression waddle", choices.Select(session => session.Id));
            var layout = new StackPanel();
            parent.Children.Add(picker);
            parent.Children.Add(layout);
            Action draw = () =>
            {
                layout.Children.Clear();
                if (picker.SelectedIndex < 0) return;
                var session = choices[picker.SelectedIndex];
                var progress = accepted.Where(row => row.Session == session).OrderBy(row => row.Elapsed).ToArray();
                var points = new Dictionary<DiagnosticRow, double>();
                var seen = new HashSet<string>();
                foreach (var row in progress)
                {
                    if (row.OwnContext.Index >= 0 && BrainContext.Profiles.Contains(row.Profile))
                        seen.Add(row.OwnContext.Index + "/" + row.Profile);
                    points[row] = seen.Count / (double)BrainSnapshot.ActionCount;
                }
                var groups = view.Evaluations.Where(row => row.Session == session && row.Eligible).GroupBy(row => row.RewardGroup).ToArray();
                var composition = IntelligenceWidgets.Choice("Compatible reward composition", groups.Select(group => group.Key));
                if (groups.Length > 0) IntelligenceWidgets.Labeled(layout, "Observed reward composition", composition);
                var plot = new StackPanel();
                layout.Children.Add(plot);
                Action chart = () =>
                {
                    plot.Children.Clear();
                    var note = IntelligenceWidgets.Text("Select a point to inspect the accumulated count, coverage, or reward.");
                    var ranks = progress.Select((row, i) => new { row, Count = i + 1 }).ToDictionary(item => item.row, item => item.Count);
                    var measured = composition.SelectedIndex < 0 ? Enumerable.Empty<DiagnosticRow>() : groups[composition.SelectedIndex];
                    plot.Children.Add(new IntelligenceTimeline(session.Latest, new[] {
                        new IntelligenceTimeline.Track("Experiences", progress, row => ranks[row], maxGap: UInt32.MaxValue),
                        new IntelligenceTimeline.Track("Coverage", progress, row => points[row], maxGap: UInt32.MaxValue, scale: 1),
                        new IntelligenceTimeline.Track("Observed reward", measured, row => row.Score("reward"), scale: 1, maxGap: 65000)
                    }, row => note.Text = IntelligenceView.Elapsed(row.Elapsed) + " · " +
                        (row.Kind == IntelligenceKind.E ? "Observed reward " + IntelligenceView.Format(row.Score("reward")) + " · " + row.Profile :
                            ranks[row] + " accepted events · " + points[row].ToString("P1") + " coverage")));
                    plot.Children.Add(note);
                    if (composition.SelectedIndex >= 0)
                    {
                        var distribution = new WrapPanel();
                        plot.Children.Add(distribution);
                        RewardHistogram(distribution, measured);
                    }
                };
                composition.SelectionChanged += (sender, args) => chart();
                chart();
            };
            picker.SelectionChanged += (sender, args) => draw();
            draw();
        }

        private void ShowInsights(Panel parent)
        {
            IntelligenceWidgets.Heading(parent, "Insights from the current scope");
            var insights = new List<string>();
            var movements = IntelligenceView.Count(view.Telemetry.Select(row => row.Dimension("Movement")).Where(value => value != null)).FirstOrDefault();
            if (movements.Key != null) insights.Add(movements.Key + " was the most frequently sampled movement (" +
                movements.Value.ToString("N0") + " of " + view.Telemetry.Length.ToString("N0") + " telemetry rows).");
            var block = IntelligenceView.Count(view.Decisions.Where(row => row.Blocked).GroupBy(row => new {
                row.Session, Id = row.UInt("decision_id"), Reason = row.Field("reason") }).Select(group => group.Key.Reason)).FirstOrDefault();
            if (block.Key != null) insights.Add("The most frequent recorded blocker was “" + block.Key + "” (" + block.Value + " decisions).");
            foreach (var group in view.ProfileResults("All").GroupBy(item => item.Group))
            {
                var profiles = group.OrderByDescending(item => item.Mean).ToArray();
                if (profiles.Length < 2 || profiles[0].Samples.Length < 3 || profiles[1].Samples.Length < 3) continue;
                if (Math.Abs(profiles[0].Mean - profiles[1].Mean) < 0.00001) continue;
                insights.Add(profiles[0].Profile + " had the highest observed mean " + profiles[0].Mean.ToString("0.000") +
                    " (n=" + profiles[0].Samples.Length + ") in " + group.Key + ". Session conditions vary.");
                break;
            }
            if (SelectedBrain != null && SelectedBrain.Snapshot.Valid)
            {
                var model = SelectedBrain.Snapshot;
                insights.Add("The selected brain has " + (BrainSnapshot.ContextCount - model.Counters[3]) +
                    " unexplored contexts out of " + BrainSnapshot.ContextCount + ".");
            }
            if (view.Evaluations.Length > 0 && !view.Evaluations.Any(row => row.Score("energy").HasValue))
                insights.Add("Energy efficiency is unavailable across " + view.Evaluations.Length + " evaluation rows.");
            if (insights.Count == 0) insights.Add("Import session diagnostics or a brain snapshot to generate insights.");
            foreach (var insight in insights) parent.Children.Add(IntelligenceWidgets.Card(IntelligenceWidgets.Text(insight)));
        }

        private void Learning(Panel parent)
        {
            IntelligenceWidgets.Heading(parent, "Learning Analytics", "Measured evaluation outcomes come from sessions. Learned reward estimates come from the selected snapshot.");
            var charts = new WrapPanel();
            parent.Children.Add(charts);
            IntelligenceWidgets.Bars(charts, "Learning event outcomes", IntelligenceView.Count(view.Learning.Select(row => row.Field("outcome"))));
            IntelligenceWidgets.Bars(charts, "Rejection reasons", IntelligenceView.Count(view.Learning
                .Where(row => row.Field("outcome") == "rejected").Select(row => row.Field("reason"))));
            IntelligenceWidgets.Bars(charts, "Recommendation confidence", IntelligenceView.Count(view.Decisions
                .Where(row => row.Recommendation).Select(row => row.Field("confidence"))));
            IntelligenceWidgets.Bars(charts, "Recommendation selection", IntelligenceView.Count(view.Decisions
                .Where(row => row.Recommendation).Select(row => row.Field("selection_type"))));
            Progression(parent, view.Learning.Where(IntelligenceView.Accepted).ToArray());
            var item = SelectedBrain;
            IntelligenceWidgets.Heading(parent, "Learned context-action estimates",
                "Confidence measures experience and reward separation. Three samples per action are needed to display a supported lead.");
            if (item == null || !item.Snapshot.Valid) parent.Children.Add(IntelligenceWidgets.Text("Select a compatible snapshot to inspect the learned table."));
            else IntelligenceWidgets.Table(parent, ActionRows(item.Snapshot, null, true),
                new[] { "Context", "Profile", "Estimate", "Count", "Training", "Context evidence", "Relative preference" });
            IntelligenceWidgets.Heading(parent, "Historical learning events");
            IntelligenceWidgets.Table(parent, view.Learning.Select(row => new CenterRow(row, row.Session.Id,
                    IntelligenceView.Elapsed(row.Elapsed), row.Profile, row.OwnContext.ToString(), row.Field("outcome"),
                    row.Field("reason"), IntelligenceView.Format(row.Score("reward")), row.Field("reward_version"))),
                new[] { "Session", "Elapsed", "Profile", "Context", "Outcome", "Reason", "Observed reward", "Reward version" });
        }

        private IEnumerable<CenterRow> ActionRows(BrainSnapshot snapshot, int? selectedContext, bool useFilter)
        {
            for (int i = 0; i < BrainSnapshot.ContextCount; ++i)
            {
                if (selectedContext.HasValue && selectedContext != i) continue;
                var context = new BrainContext(i);
                if (useFilter && !ContextPasses(context)) continue;
                var preference = BrainContext.Preference(snapshot, i);
                for (int a = 0; a < 3; ++a)
                {
                    string name = BrainContext.Profiles[a];
                    if (useFilter && view.Filter.Profile != null && view.Filter.Profile != name) continue;
                    var action = snapshot.Actions[i * 3 + a];
                    yield return new CenterRow(context.ToString(), name, action.Reward, action.Count.ToString(),
                        action.Count == 0 ? "UNTRAINED" : action.Count < BrainContext.MinimumSamples ? "Under-sampled" : "Trained",
                        IntelligenceView.Format(preference.Evidence), preference.Profile == a ? "Leads" : preference.Label);
                }
            }
        }

        private bool ContextPasses(BrainContext context)
        {
            var filter = view.Filter;
            return (filter.Movement == null || context.Movement == filter.Movement) &&
                (filter.Radio == null || context.Radio == filter.Radio) &&
                (filter.Battery == null || context.Battery == filter.Battery) && (filter.Gps == null || context.Gps == filter.Gps);
        }

        private void EnvironmentView(Panel parent)
        {
            IntelligenceWidgets.Heading(parent, "Environmental Intelligence",
                "The preference matrix uses all three actions in each context. The charts below use sampled telemetry.");
            var item = SelectedBrain;
            if (item == null || !item.Snapshot.Valid)
                parent.Children.Add(IntelligenceWidgets.Text("Import a compatible brain to open the preference matrix."));
            else
            {
                int initialBattery = Math.Max(0, Array.IndexOf(BrainContext.BatteryLevels, view.Filter.Battery));
                int initialGps = Math.Max(0, Array.IndexOf(BrainContext.GpsLevels, view.Filter.Gps));
                var batteryFilter = IntelligenceWidgets.Choice("Matrix battery category", BrainContext.BatteryLevels, initialBattery);
                var gpsFilter = IntelligenceWidgets.Choice("Matrix GPS category", BrainContext.GpsLevels, initialGps);
                var selectors = new WrapPanel();
                IntelligenceWidgets.Labeled(selectors, "Battery category", batteryFilter);
                IntelligenceWidgets.Labeled(selectors, "GPS quality", gpsFilter);
                parent.Children.Add(selectors);
                var matrix = new StackPanel();
                var selected = new StackPanel();
                parent.Children.Add(matrix);
                parent.Children.Add(selected);
                Action draw = () =>
                {
                    matrix.Children.Clear();
                    selected.Children.Clear();
                    var grid = new Grid();
                    for (int i = 0; i < 4; ++i) grid.ColumnDefinitions.Add(new ColumnDefinition());
                    for (int i = 0; i < 5; ++i) grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
                    for (int r = 0; r < 3; ++r) Put(grid, IntelligenceWidgets.Text(BrainContext.RadioLevels[r] + " radio", 13, true), 0, r + 1);
                    for (int m = 0; m < 4; ++m)
                    {
                        Put(grid, IntelligenceWidgets.Text(BrainContext.Movements[m], 13, true), m + 1, 0);
                        for (int r = 0; r < 3; ++r)
                        {
                            int index = m * 27 + r * 9 + batteryFilter.SelectedIndex * 3 + gpsFilter.SelectedIndex;
                            var preference = BrainContext.Preference(item.Snapshot, index);
                            var entries = item.Snapshot.Actions.Skip(index * 3).Take(3).ToArray();
                            string caption = preference.Label + "\n" + (preference.Profile >= 0 ?
                                entries[preference.Profile].Reward + " · n=" + entries[preference.Profile].Count :
                                "Samples " + String.Join(" / ", entries.Select(action => action.Count))) +
                                "\nEvidence " + IntelligenceView.Format(preference.Evidence, "0.00");
                            var button = IntelligenceWidgets.Button(caption, () =>
                            {
                                selected.Children.Clear();
                                IntelligenceWidgets.Heading(selected, new BrainContext(index).ToString());
                                IntelligenceWidgets.Table(selected, ActionRows(item.Snapshot, index, false),
                                    new[] { "Context", "Profile", "Estimate", "Count", "Training", "Context evidence", "Preference" }, height: 140);
                            });
                            button.Margin = new Thickness(2);
                            button.ToolTip = new BrainContext(index).ToString();
                            if (preference.Profile >= 0)
                            {
                                button.Background = SurveyMap.Paint(Palette.Profile(BrainContext.Profiles[preference.Profile]));
                                button.Foreground = Brushes.White;
                                // The regular custard hover fill is too light for the matrix's white text.
                                button.ClearValue(Control.TemplateProperty);
                            }
                            else button.Background = SurveyMap.Paint(preference.Label == "UNTRAINED" ? "#EEEADF" :
                                preference.Label == "Similar estimates" ? "#E6DEF2" : "#F5E2AD");
                            Put(grid, button, m + 1, r + 1);
                        }
                    }
                    matrix.Children.Add(IntelligenceWidgets.Card(grid));
                };
                batteryFilter.SelectionChanged += (sender, args) => draw();
                gpsFilter.SelectionChanged += (sender, args) => draw();
                draw();

                var evidence = Enumerable.Range(0, BrainSnapshot.ContextCount).Select(index => new {
                    Context = new BrainContext(index), Preference = BrainContext.Preference(item.Snapshot, index),
                    Count = item.Snapshot.Actions.Skip(index * 3).Take(3).Sum(action => (long)action.Count)
                }).Where(entry => ContextPasses(entry.Context)).ToArray();
                IntelligenceWidgets.Heading(parent, "Exploration and evidence · Selected brain");
                IntelligenceWidgets.Table(parent, evidence.OrderBy(entry => entry.Count).Select(entry =>
                    new CenterRow(entry.Context.ToString(), entry.Count.ToString("N0"), entry.Preference.Label,
                        IntelligenceView.Format(entry.Preference.Evidence))), new[] { "Context", "Experiences", "Preference", "Evidence" }, height: 200);
            }

            var charts = new WrapPanel();
            parent.Children.Add(charts);
            foreach (string field in new[] { "Movement", "Radio", "Battery", "GPS" })
                IntelligenceWidgets.Bars(charts, field + " · Telemetry samples", IntelligenceView.Count(view.Telemetry.Select(row => row.Dimension(field))));
            IntelligenceWidgets.Bars(charts, "Most sampled contexts", IntelligenceView.Count(view.Telemetry.Select(row => row.OwnContext.ToString())));
        }

        private static void Put(Grid grid, UIElement child, int row, int column)
        { Grid.SetRow(child, row); Grid.SetColumn(child, column); grid.Children.Add(child); }

        private void Performance(Panel parent)
        {
            IntelligenceWidgets.Heading(parent, "Profile Performance",
                "Full, comparable evaluations with known reward composition. Compare rows with identical versions and effective weights. Conditions vary between evaluations.");
            parent.Children.Add(IntelligenceWidgets.Text("Reward v1 nominal weights · Reliability 45% · Energy 30% · Processing 20% · GPS service 5%. The firmware redistributes missing components. Battery telemetry measures level, so energy remains unavailable without a measured energy score."));
            var selector = IntelligenceWidgets.Choice("Group evaluation results", new[] { "All", "Movement", "Context" });
            var results = new StackPanel();
            IntelligenceWidgets.Labeled(parent, "Group by", selector);
            parent.Children.Add(results);
            Action draw = () =>
            {
                results.Children.Clear();
                var groups = view.ProfileResults((string)selector.SelectedItem).ToArray();
                var attributed = new HashSet<DiagnosticRow>(view.Learning
                    .Where(row => IntelligenceView.Accepted(row) && row.Field("outcome") == "negative")
                    .Select(row => row.Session.EvaluationLink(row)).Where(row => row != null));
                IntelligenceWidgets.Table(results, groups.Select(item => new CenterRow(item.Group, item.Category, item.Profile,
                    item.Samples.Length.ToString("N0"), item.Mean.ToString("0.000"), item.Median.ToString("0.000"),
                    item.Score("reliability"), item.Score("processing"), item.Score("gps_quality"), item.Score("energy"),
                    item.KnownReliability == 0 ? "Unavailable" : (item.Failures / (double)item.KnownReliability).ToString("P1") +
                        " (" + item.Failures + "/" + item.KnownReliability + ")",
                    item.Samples.Count(attributed.Contains).ToString())),
                    new[] { "Composition", "Group", "Profile", "n", "Mean reward", "Median reward", "Reliability", "Processing",
                        "GPS service", "Energy", "Gate failure rate", "Confirmed attribution" });
                var selectorItems = groups.Select(item => item.Profile + " · " + item.Category + " · " + item.Group + " (n=" + item.Samples.Length + ")").ToArray();
                if (selectorItems.Length > 0)
                {
                    var histogram = IntelligenceWidgets.Choice("Reward distribution group", selectorItems);
                    var chart = new WrapPanel();
                    IntelligenceWidgets.Labeled(results, "Reward distribution", histogram);
                    results.Children.Add(chart);
                    Action distribution = () =>
                    {
                        chart.Children.Clear();
                        if (histogram.SelectedIndex >= 0) RewardHistogram(chart, groups[histogram.SelectedIndex].Samples);
                    };
                    histogram.SelectionChanged += (sender, args) => distribution();
                    distribution();
                }
                var times = new WrapPanel();
                results.Children.Add(times);
                IntelligenceWidgets.Bars(times, "Recorded profile time", view.ProfileTimes(), " min");
                IntelligenceWidgets.Bars(times, "Reliability gate failures · all windows",
                    IntelligenceView.Count(view.Evaluations.Where(row => row.ReliabilityFailure).Select(row => row.Profile)));
            };
            selector.SelectionChanged += (sender, args) => draw();
            draw();
        }

        private static void RewardHistogram(Panel parent, IEnumerable<DiagnosticRow> samples)
        {
            var bins = new int[5];
            foreach (var row in samples)
            {
                double? reward = row.Score("reward");
                if (reward.HasValue) ++bins[Math.Min(4, (int)(reward.Value * 5))];
            }
            IntelligenceWidgets.Bars(parent, "Measured rewards · Count", bins.Select((count, i) =>
                IntelligenceView.Pair((i * 0.2).ToString("0.0") + " to " + ((i + 1) * 0.2).ToString("0.0"), count)));
        }
    }
}
