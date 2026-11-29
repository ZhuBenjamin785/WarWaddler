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
            var actionScope = ActionScope(accepted);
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
                IntelligenceWidgets.Metric(cards, "Explored contexts in logs", accepted.Where(row => row.OwnContext.Index >= 0).Select(row => new { row.RewardSchema, row.ContextSchema, row.OutcomeVersion, row.OwnContext.Index }).Distinct().Count().ToString("N0"));
                IntelligenceWidgets.Metric(cards, "Action coverage in logs", (ExperiencePairs(accepted) / (double)actionScope).ToString("P1"));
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
                IntelligenceView.Pair("Outside these logs", actionScope - ExperiencePairs(accepted)) });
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
            var actionScope = ActionScope(accepted);
            var rows = new List<CenterRow>();
            foreach (var day in records)
            {
                accumulated += day.Count();
                foreach (var row in day.Where(row => row.OwnContext.Index >= 0 && BrainContext.Profiles.Contains(row.Profile)))
                    seen.Add(row.RewardSchema + "/" + row.ContextSchema + "/" + row.OutcomeVersion + "/" + row.OwnContext.Index + "/" + row.Profile);
                rows.Add(new CenterRow(day.Key.ToString("yyyy-MM-dd"), day.Count().ToString("N0"), accumulated.ToString("N0"),
                    (seen.Count / (double)actionScope).ToString("P1")));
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

        private static int ActionScope(IEnumerable<DiagnosticRow> rows)
        {
            return BrainSnapshot.ActionCount * Math.Max(1, rows.Where(row => row.OwnContext.Index >= 0)
                .Select(row => new { row.RewardSchema, row.ContextSchema, row.OutcomeVersion }).Distinct().Count());
        }

        private static int ExperiencePairs(IEnumerable<DiagnosticRow> accepted)
        {
            return accepted.Where(row => row.OwnContext.Index >= 0 && BrainContext.Profiles.Contains(row.Profile))
                .Select(row => new { row.RewardSchema, row.ContextSchema, row.OutcomeVersion, Context = row.OwnContext.Index, row.Profile }).Distinct().Count();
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
                var actionScope = ActionScope(progress);
                var points = new Dictionary<DiagnosticRow, double>();
                var seen = new HashSet<string>();
                foreach (var row in progress)
                {
                    if (row.OwnContext.Index >= 0 && BrainContext.Profiles.Contains(row.Profile))
                        seen.Add(row.RewardSchema + "/" + row.ContextSchema + "/" + row.OutcomeVersion + "/" + row.OwnContext.Index + "/" + row.Profile);
                    points[row] = seen.Count / (double)actionScope;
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
            int attempts = view.Evaluations.Length;
            if (attempts > 0)
                insights.Add(view.Evaluations.Count(row => row.Flag("full_window")) + " of " + attempts +
                    " logged evaluation attempts reached full duration. Profile Performance shows completed windows, learning coverage, and failures.");
            if (SelectedBrain != null && SelectedBrain.Snapshot.Valid)
            {
                var model = SelectedBrain.Snapshot;
                insights.Add("The selected brain has " + (BrainSnapshot.ContextCount - model.Counters[3]) +
                    " unexplored contexts out of " + BrainSnapshot.ContextCount + ".");
            }
            if (view.Evaluations.Any(row => row.RewardSchema == BrainSnapshot.RewardVersion))
                insights.Add("Reward V2 uses scan and display activity as a resource proxy. Electrical energy is unmeasured.");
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
            IntelligenceWidgets.Bars(charts, "Recommendation evidence", IntelligenceView.Count(view.Decisions
                .Where(row => row.Recommendation).Select(row => row.Field("policy_evidence") ?? row.Field("confidence"))));
            IntelligenceWidgets.Bars(charts, "Recommendation selection", IntelligenceView.Count(view.Decisions
                .Where(row => row.Recommendation).Select(row => row.Field("selection_type"))));
            IntelligenceWidgets.Bars(charts, "Exploration reasons", IntelligenceView.Count(view.Decisions
                .Where(row => row.Recommendation && row.Field("selection_type") == "exploration")
                .Select(row => row.Field("probe_kind"))));
            Progression(parent, view.Learning.Where(IntelligenceView.Accepted).ToArray());
            AdaptiveProgression(parent);
            var item = SelectedBrain;
            IntelligenceWidgets.Heading(parent, "Learned context-action estimates",
                "Evidence uses measured variability, distinct contributing outings, concentration, and separation from alternatives.");
            if (item == null || !item.Snapshot.Valid) parent.Children.Add(IntelligenceWidgets.Text("Select a compatible snapshot to inspect the learned table."));
            else
            {
                IntelligenceWidgets.Bars(charts, "Snapshot evidence across 324 context-profile pairs",
                    IntelligenceView.Count(item.Snapshot.Actions.Select(action => action.Strength)));
                IntelligenceWidgets.Table(parent, ActionRows(item.Snapshot, null, true), ActionColumns);
                RecentTable(parent, item.Snapshot, null, true);
            }
            IntelligenceWidgets.Heading(parent, "Historical learning events");
            IntelligenceWidgets.Table(parent, view.Learning.Select(row => new CenterRow(row, row.Session.Id,
                    IntelligenceView.Elapsed(row.Elapsed), row.Profile, row.OwnContext.ToString(), row.Field("outcome"),
                    row.Field("reason"), IntelligenceView.Format(row.Score("reward")), row.Field("reward_version"))),
                new[] { "Session", "Elapsed", "Profile", "Context", "Outcome", "Reason", "Observed reward", "Reward version" });
        }

        private static readonly string[] ActionColumns = {
            "Context", "Profile", "Mean utility", "Accepted", "Measured", "Outings", "Largest share", "Utility SD",
            "Evidence", "Preference"
        };

        private void RecentTable(Panel parent, BrainSnapshot snapshot, int? selectedContext, bool useFilter)
        {
            IntelligenceWidgets.Heading(parent, "Adaptive decision memory",
                "Evidence age counts eligible decision windows and 30-minute gaps in activity. The preference column uses the recent estimate when available.");
            if (snapshot.Format < BrainSnapshot.FormatVersion)
                parent.Children.Add(IntelligenceWidgets.Text("This snapshot predates adaptive memory. Its lifetime utility can initialize the device until new outcomes arrive."));
            IntelligenceWidgets.Table(parent, RecentRows(snapshot, selectedContext, useFilter),
                new[] { "Context", "Profile", "Lifetime", "Recent", "Recent SD", "Effective evidence", "Evidence age",
                    "Current strength", "Initialization", "Adaptive preference" }, height: selectedContext.HasValue ? 145 : 210);
        }

        private IEnumerable<CenterRow> RecentRows(BrainSnapshot snapshot, int? selectedContext, bool useFilter)
        {
            for (int i = 0; i < BrainSnapshot.ContextCount; ++i)
            {
                if (selectedContext.HasValue && selectedContext.Value != i) continue;
                var context = new BrainContext(i);
                if (useFilter && !ContextPasses(context)) continue;
                var preference = BrainContext.Preference(snapshot, i, recent: true);
                for (int a = 0; a < BrainSnapshot.ProfileCount; ++a)
                {
                    string name = BrainContext.Profiles[a];
                    if (useFilter && view.Filter.Profile != null && view.Filter.Profile != name) continue;
                    var action = snapshot.Actions[i * BrainSnapshot.ProfileCount + a];
                    var recent = action.Recent;
                    string origin = recent.Samples == 0 ? (action.Count == 0 ? "Unobserved" : "Lifetime prior") :
                        recent.Samples < BrainContext.MinimumSamples && action.Count > recent.Samples ? "Blended with prior" : "Observed";
                    yield return new CenterRow(context.ToString(), name, action.Reward,
                        recent.Samples == 0 ? "Unavailable" : recent.Mean.ToString("0.000"),
                        IntelligenceView.Format(recent.StdDev), recent.Samples == 0 ? "Unavailable" : recent.Effective.ToString("0.00"),
                        recent.Samples == 0 ? "Unavailable" : recent.Age + (recent.Age >= 36 ? " · stale" : ""),
                        action.RecentStrength, origin, preference.Label);
                }
            }
        }

        private void AdaptiveProgression(Panel parent)
        {
            IntelligenceWidgets.Heading(parent, "Lifetime and recent utility over time",
                "The chart uses recorded policy decisions for one context and profile within one waddle.");
            var choices = view.Decisions.Where(row => row.Recommendation && row.UInt("evidence_version") == 2 &&
                row.OwnContext.Index >= 0 && BrainContext.Profiles.Any(name =>
                    row.Score(name.ToLowerInvariant() + "_adaptive_utility").HasValue))
                .GroupBy(row => new { row.Session, row.OwnContext.Index }).ToArray();
            if (choices.Length == 0)
            {
                parent.Children.Add(IntelligenceWidgets.Text("Adaptive history is unavailable in the imported decisions."));
                return;
            }
            var session = IntelligenceWidgets.Choice("Waddle and context", choices.Select(group => group.Key.Session.Id + " · " + new BrainContext(group.Key.Index)));
            var profile = IntelligenceWidgets.Choice("Utility profile", BrainContext.Profiles);
            var controls = new WrapPanel();
            IntelligenceWidgets.Labeled(controls, "Waddle and context", session);
            IntelligenceWidgets.Labeled(controls, "Profile", profile);
            parent.Children.Add(controls);
            var area = new StackPanel();
            parent.Children.Add(area);
            Action draw = () =>
            {
                area.Children.Clear();
                if (session.SelectedIndex < 0 || profile.SelectedIndex < 0) return;
                var group = choices[session.SelectedIndex];
                string prefix = BrainContext.Profiles[profile.SelectedIndex].ToLowerInvariant();
                var note = IntelligenceWidgets.Text("Select a recorded point to inspect freshness and the utility difference.");
                area.Children.Add(new IntelligenceTimeline(group.Key.Session.Latest, new[] {
                    new IntelligenceTimeline.Track("Lifetime utility", group, row => row.Score(prefix + "_reward"),
                        maxGap: UInt32.MaxValue, scale: 1),
                    new IntelligenceTimeline.Track("Adaptive utility", group, row => row.Score(prefix + "_adaptive_utility"),
                        maxGap: UInt32.MaxValue, scale: 1)
                }, row => note.Text = IntelligenceView.Elapsed(row.Elapsed) + " · Recent minus lifetime " +
                    IntelligenceView.Format(row.Decimal(prefix + "_utility_delta"), "+0.000;-0.000;0.000") +
                    " · Evidence age " + (row.Field(prefix + "_evidence_age") ?? "Unavailable")));
                area.Children.Add(note);
            };
            session.SelectionChanged += (sender, args) => draw();
            profile.SelectionChanged += (sender, args) => draw();
            draw();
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
                    var outings = action.Measured == 0 ? "Unavailable" : action.Outings.ToString();
                    yield return new CenterRow(context.ToString(), name, action.Reward, action.Count.ToString(),
                        action.Count > action.Measured ? action.Measured + " (historical variance unavailable)" : action.Measured.ToString(),
                        outings, IntelligenceView.Format(action.Concentration, "P0"), IntelligenceView.Format(action.StdDev),
                        action.Strength, preference.Profile == a ? "Established lead" : preference.Label);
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
                "The matrix uses all three actions in each context and uses adaptive evidence for Stage 8F snapshots.");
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
                            var preference = BrainContext.Preference(item.Snapshot, index, recent: item.Snapshot.Format == BrainSnapshot.FormatVersion);
                            var entries = item.Snapshot.Actions.Skip(index * 3).Take(3).ToArray();
                            string caption = preference.Label + "\n" + (preference.Profile >= 0 ?
                                "Utility " + (item.Snapshot.Format == BrainSnapshot.FormatVersion ?
                                    entries[preference.Profile].PolicyUtility.ToString("0.000") : entries[preference.Profile].Reward) :
                                "Samples " + String.Join(" / ", entries.Select(action => action.Count))) +
                                "\nMeasured " + String.Join(" / ", entries.Select(action => action.Measured));
                            var button = IntelligenceWidgets.Button(caption, () =>
                            {
                                selected.Children.Clear();
                                IntelligenceWidgets.Heading(selected, new BrainContext(index).ToString());
                                IntelligenceWidgets.Table(selected, ActionRows(item.Snapshot, index, false),
                                    ActionColumns, height: 140);
                                RecentTable(selected, item.Snapshot, index, false);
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
                    Context = new BrainContext(index), Preference = BrainContext.Preference(item.Snapshot, index,
                        recent: item.Snapshot.Format == BrainSnapshot.FormatVersion),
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
            parent.Children.Add(IntelligenceWidgets.Text("Reward V2 weights are 35% reliability, 30% survey adequacy, 25% resource efficiency, and 10% processing health. Session Analysis shows measured inputs and reasons for rejected windows."));
            if (view.Evaluations.Any(row => row.RewardSchema == BrainSnapshot.LegacyRewardVersion))
                parent.Children.Add(IntelligenceWidgets.Text("Historical Reward V1 redistributes unavailable weights. Its evaluations are grouped by recorded composition."));
            var operations = view.OperationalResults().ToArray();
            if (operations.Length > 0) ShowOperationalResults(parent, operations);
            IntelligenceWidgets.Heading(parent, "Comparable scored windows",
                "Use the window outcomes above when interpreting scores. Mean and median here describe the imported, comparable windows.");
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
                    item.Score("reliability"), item.Score("survey_adequacy"), item.Score("resource_efficiency"), item.Score("processing_health"),
                    item.Score("processing"), item.Score("gps_quality"), item.Score("energy"),
                    item.KnownReliability == 0 ? "Unavailable" : (item.Failures / (double)item.KnownReliability).ToString("P1") +
                        " (" + item.Failures + "/" + item.KnownReliability + ")",
                    item.Samples.Count(attributed.Contains).ToString())),
                    new[] { "Composition", "Group", "Profile", "n", "Mean reward", "Median reward", "Reliability", "Survey adequacy",
                        "Resource efficiency", "Processing health", "V1 processing", "V1 GPS service", "V1 energy", "Gate failure rate", "Confirmed attribution" });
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
                IntelligenceWidgets.Bars(times, "Reward V2 evaluation rejections", IntelligenceView.Count(view.Evaluations
                    .Where(row => row.RewardSchema == BrainSnapshot.RewardVersion && row.Field("evaluation_rejection") != "eligible")
                    .Select(row => (row.Field("evaluation_rejection") ?? "Unavailable").Replace('_', ' '))));
                IntelligenceWidgets.Bars(times, "Reliability gate failures · all windows",
                    IntelligenceView.Count(view.Evaluations.Where(row => row.ReliabilityFailure).Select(row => row.Profile)));
            };
            selector.SelectionChanged += (sender, args) => draw();
            draw();
        }

        private void ShowOperationalResults(Panel parent, OperationalSummary[] results)
        {
            IntelligenceWidgets.Heading(parent, "Window outcomes by profile",
                "Attempts count imported evaluation rows, including partial windows. Abrupt loss of storage or power can leave a window unlogged. Acceptance uses linked learning events. Expected utility includes attributable terminal outcomes.");
            IntelligenceWidgets.Table(parent, results.Select(item => new CenterRow(item.Profile, item.Cohort,
                item.Attempts.ToString(), item.Completed + " (" + item.CompletionRate.ToString("P1") + ")",
                item.Passing + " / " + item.Attempts + " (" + (item.Passing / (double)item.Attempts).ToString("P1") + ")",
                item.Positive.ToString(), item.Negative.ToString(), item.Rejected.ToString(), IntelligenceView.Format(item.RejectionRate, "P1"),
                item.AcceptanceRate.ToString("P1"), IntelligenceView.Format(item.CompleteMean),
                IntelligenceView.Format(item.AcceptedMean), IntelligenceView.Format(item.AcceptedOutcomeMean))), new[] { "Profile", "Scoring contract", "Logged attempts",
                    "Full windows", "Full and passed", "Accepted scores", "Accepted negatives", "Learner rejections", "Rejection rate",
                    "Accepted / attempts", "Complete reward mean", "Accepted complete mean", "Expected utility" }, height: 215);

            IntelligenceWidgets.Heading(parent, "Recorded failures and interruptions",
                "Counts group the primary classification per window. The active profile identifies the observed association. Only isolated profile evidence supports confirmed attribution.");
            IntelligenceWidgets.Table(parent, results.Select(item => new CenterRow(item.Profile, item.Cohort,
                item.Confirmed.ToString(), item.Uncertain.ToString(), item.External.ToString(), item.Environmental.ToString(),
                item.UserStops.ToString(), item.Insufficient.ToString(), item.Incomplete.ToString(), item.Incompatible.ToString(),
                item.OtherRejected.ToString(), item.Safety.ToString())), new[] { "Profile", "Scoring contract",
                    "Confirmed profile", "Uncertain", "External", "Environment", "User stops", "Insufficient evidence",
                    "Incomplete", "Incompatible", "Other rejected", "Safety actions" }, height: 205);
            var inspection = IntelligenceWidgets.Text("Select an incident to view the evidence and frozen context.");
            parent.Children.Add(IntelligenceWidgets.Card(inspection));
            var incidents = view.Evaluations.Where(row => row.Attribution != null && row.Attribution != "none")
                .OrderByDescending(row => row.Elapsed);
            IntelligenceWidgets.Table(parent, incidents.Select(row => new CenterRow(row, row.Session.Id, IntelligenceView.Elapsed(row.Elapsed),
                row.Profile, row.Field("failure_type") ?? "reliability gate", row.Attribution,
                row.Field("failure_evidence"), row.Field("safety_action"), row.Field("failure_count"))), new[] { "Waddle", "Window end",
                    "Active profile", "Primary incident", "Attribution", "Evidence", "Safety action", "Incidents" },
                item => { inspection.Text = Describe(item.Record); }, 245);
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
