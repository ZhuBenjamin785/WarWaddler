using System;
using System.Collections.Generic;
using System.Linq;
using System.Windows;
using System.Windows.Controls;

namespace SignalRoute
{
    internal sealed partial class IntelligenceWindow
    {
        private string sessionChoice;
        private string routeChoice = IntelligenceRoute.Modes[0];
        private string decisionChoice = "All";

        private void Decisions(Panel parent)
        {
            IntelligenceWidgets.Heading(parent, "Decision History",
                "Shadow recommendations, controller requests and executed transitions appear as separate events. Matching decisions retain their linked stages inside the selected dates.");
            string[] categories = { "All", "Exploration", "Exploitation", "Fallback", "Successful transitions",
                "Blocked transitions", "Manual overrides", "Reliability failures" };
            var selector = IntelligenceWidgets.Choice("Decision event filter", categories, Array.IndexOf(categories, decisionChoice));
            var section = new StackPanel();
            IntelligenceWidgets.Labeled(parent, "Decision type", selector);
            parent.Children.Add(section);
            Action draw = () =>
            {
                decisionChoice = (string)selector.SelectedItem;
                section.Children.Clear();
                var records = view.DecisionRecords().Where(record => record.Matches(decisionChoice)).ToArray();
                var metrics = new WrapPanel();
                section.Children.Add(metrics);
                foreach (var metric in new[] {
                    Tuple.Create("Recommendations", records.Count(record => record.Recommendation != null)),
                    Tuple.Create("Applied transitions", records.Count(record => record.Applied)),
                    Tuple.Create("Blocked or cancelled", records.Count(record => record.Blocked)),
                    Tuple.Create("Already active", records.Count(record => record.Matched)),
                    Tuple.Create("Followed manually", records.Count(record => record.Followed)),
                    Tuple.Create("Manual overrides", records.Count(record => record.ManualOverride)),
                    Tuple.Create("Safety fallbacks", records.Count(record => record.SafetyFallback)),
                    Tuple.Create("Reliability incidents", records.Count(record => record.ReliabilityFailure))
                }) IntelligenceWidgets.Metric(metrics, metric.Item1, metric.Item2.ToString("N0"));
                var bars = new WrapPanel();
                section.Children.Add(bars);
                IntelligenceWidgets.Bars(bars, "Recorded transition blockers", IntelligenceView.Count(records
                    .SelectMany(record => record.Events.Where(row => row.Blocked).Select(row => row.Field("reason")).Distinct())));
                var inspection = IntelligenceWidgets.Text("Select an event to inspect its original recommendation, evidence, and any associated evaluation.");
                section.Children.Add(IntelligenceWidgets.Card(inspection));
                IntelligenceWidgets.Table(section, records.SelectMany(record => record.Events)
                    .OrderBy(row => row.Session.Id).ThenBy(row => row.Elapsed).ThenBy(row => row.Number)
                    .Select(row => new CenterRow(row, row.Session.Id, Clock(row), row.Kind == IntelligenceKind.S ? "Shadow" : "Autonomous",
                        row.Field("decision_id"), row.Event, row.OwnContext.ToString(),
                        row.Field(row.Kind == IntelligenceKind.S ? "active_at_decision" : "previous_profile"),
                        row.Field("recommended_profile"), row.Field("selection_type"), row.Field("selection_reason") ?? row.Field("reason"),
                        row.Field("confidence"), row.Field("controller_outcome"), row.Field("requested_profile"), row.Profile,
                        OutcomeText(row.Session.EvaluationLink(row)), row.Flag("manual_override") ? "Yes" : "",
                        row.Flag("safety_fallback") ? "Yes" : "")),
                    new[] { "Waddle", "Time", "Source", "Decision ID", "Event", "Context", "Previously active",
                        "Recommended", "Selection", "Reason", "Confidence", "Controller outcome", "Requested", "Recorded active",
                        "Linked evaluation", "Manual override", "Safety fallback" },
                    picked: item => inspection.Text = Describe(item.Record), height: 375);
            };
            selector.SelectionChanged += (sender, args) => draw();
            draw();
        }

        private void Session(Panel parent)
        {
            IntelligenceWidgets.Heading(parent, "Session Analysis",
                "Timeline lanes share the same elapsed clock. Select a chart point, table row, or gold route marker to inspect an event.");
            if (view.Sessions.Length == 0)
            {
                parent.Children.Add(IntelligenceWidgets.Text("Import a waddle or broaden the filters to see its route and intelligence timeline."));
                return;
            }
            int selected = Array.FindIndex(view.Sessions, session => session.Id == sessionChoice);
            var picker = IntelligenceWidgets.Choice("Waddle to inspect", view.Sessions.Select(session => session.Id), Math.Max(0, selected));
            var section = new StackPanel();
            IntelligenceWidgets.Labeled(parent, "Waddle", picker);
            parent.Children.Add(section);
            picker.SelectionChanged += (sender, args) => ShowSession(section, view.Sessions[picker.SelectedIndex]);
            ShowSession(section, view.Sessions[picker.SelectedIndex]);
        }

        private void ShowSession(Panel section, WaddleSession session)
        {
            sessionChoice = session.Id;
            section.Children.Clear();
            var survey = session.Survey;
            var telemetry = view.Telemetry.Where(row => row.Session == session).ToArray();
            var evaluations = view.Evaluations.Where(row => row.Session == session).ToArray();
            var learning = view.Learning.Where(row => row.Session == session).ToArray();
            var decisions = view.Decisions.Where(row => row.Session == session).ToArray();
            var transitions = view.Transitions.Where(row => row.Session == session).ToArray();
            var incidents = evaluations.Where(row => row.ReliabilityFailure || row.SafetyIntervention)
                .Concat(decisions.Where(row => row.Event == "recording_fault" || row.Event == "profile_deadline")).ToArray();
            var cards = new WrapPanel();
            IntelligenceWidgets.Heading(section, "Whole waddle metadata", session.StartUtc.HasValue ?
                session.StartUtc.Value.UtcDateTime.ToString("u") : "Recorded elapsed clock. UTC start unavailable.");
            section.Children.Add(cards);
            IntelligenceWidgets.Metric(cards, "Duration", session.Duration.HasValue ? IntelligenceView.Elapsed(session.Duration.Value) :
                (session.Latest == 0 ? "Unavailable" : "≥ " + IntelligenceView.Elapsed(session.Latest)));
            IntelligenceWidgets.Metric(cards, "Distance", survey == null || !survey.HasRecordedDistance && survey.MappedRouteMeters == 0 ? "Unavailable" :
                (survey.MappedRouteMeters / 1609.344).ToString("0.00") + (survey.HasRecordedDistance ? " mi measured" : " mi mapped"));
            IntelligenceWidgets.Metric(cards, "Unique discoveries", survey == null ? "Unavailable" : survey.Networks.Count.ToString("N0"));
            IntelligenceWidgets.Metric(cards, "Observations", survey == null ? "Unavailable" : session.Observations.ToString("N0"));
            var starts = session.Rows(IntelligenceKind.T).Select(row => row.UInt("evaluation_attempts_opened")).Max();
            if (starts.HasValue)
                IntelligenceWidgets.Metric(cards, "Observed window starts", Math.Max(starts.Value, (uint)session.Rows(IntelligenceKind.E).Count()).ToString("N0"));
            var last = session.Rows(IntelligenceKind.T).LastOrDefault(row => row.Event == "session_end");
            IntelligenceWidgets.Metric(cards, "GPS coverage", last == null || !last.Decimal("gps_coverage_pct").HasValue ? "Unavailable" :
                (last.Decimal("gps_coverage_pct").Value / 100).ToString("P1"));
            if (session.Warnings.Count > 0) section.Children.Add(IntelligenceWidgets.Text(String.Join("\n", session.Warnings)));
            var charts = new WrapPanel();
            section.Children.Add(charts);
            IntelligenceWidgets.Bars(charts, "Filtered movement samples", IntelligenceView.Count(telemetry.Select(row => row.Dimension("Movement"))));
            IntelligenceWidgets.Bars(charts, "Filtered environment samples", IntelligenceView.Count(telemetry.Select(row => row.OwnContext.ToString())));
            IntelligenceWidgets.Bars(charts, "Filtered evaluation windows", new[] {
                IntelligenceView.Pair("Logged attempts", evaluations.Length),
                IntelligenceView.Pair("Reached full duration", evaluations.Count(row => row.Flag("full_window"))),
                IntelligenceView.Pair("Accepted scores", learning.Count(row => row.Field("outcome") == "accepted" && IntelligenceView.Accepted(row))),
                IntelligenceView.Pair("Accepted negatives", learning.Count(row => row.Field("outcome") == "negative" && IntelligenceView.Accepted(row))) });
            IntelligenceWidgets.Bars(charts, "Filtered outcomes", IntelligenceView.Count(learning.Select(row => row.Field("outcome"))));
            if (last != null)
                IntelligenceWidgets.Bars(charts, "Whole waddle profile time", BrainContext.Profiles
                    .Select(name => new { Name = name, Milliseconds = last.UInt(name.ToLowerInvariant() + "_session_ms") })
                    .Where(item => item.Milliseconds.HasValue).Select(item => IntelligenceView.Pair(item.Name, item.Milliseconds.Value / 60000.0)), " min");
            if (survey != null && survey.MovementSummary.Count > 0)
            {
                IntelligenceWidgets.Heading(section, "Recorded movement totals · Whole waddle");
                IntelligenceWidgets.Table(section, survey.MovementSummary.Where(line => line.StartsWith("# movement_mode=", StringComparison.Ordinal))
                    .Select(line => line.Substring("# movement_mode=".Length).Split(',')).Where(parts => parts.Length == 3)
                    .Select(parts => new CenterRow(parts[0], Milliseconds(parts[1]), Miles(parts[2]))),
                    new[] { "Movement", "Time", "Distance (mi)" }, height: 150);
            }

            IntelligenceWidgets.Heading(section, "Filtered timeline");
            var inspection = IntelligenceWidgets.Text("Select a timeline event or route pin.");
            section.Children.Add(IntelligenceWidgets.Card(inspection));
            IntelligenceTimeline timeline = null;
            Action<DiagnosticRow> inspect = row =>
            {
                if (timeline != null) timeline.Select(row.Elapsed);
                inspection.Text = Describe(row);
            };
            var rewardGroups = evaluations.Where(row => row.RewardGroup != null).GroupBy(row => row.RewardGroup).ToArray();
            var rewardPicker = IntelligenceWidgets.Choice("Session timeline reward composition", rewardGroups.Select(group => group.Key));
            if (rewardGroups.Length > 0) IntelligenceWidgets.Labeled(section, "Observed reward composition", rewardPicker);
            var chart = new StackPanel();
            section.Children.Add(chart);
            Action drawChart = () =>
            {
                chart.Children.Clear();
                var measured = rewardPicker.SelectedIndex < 0 ? Enumerable.Empty<DiagnosticRow>() : rewardGroups[rewardPicker.SelectedIndex];
                timeline = new IntelligenceTimeline(session.Latest, new[] {
                    new IntelligenceTimeline.Track("Speed (mph)", telemetry, row => row.Decimal("smoothed_speed_mph") ?? row.Decimal("gps_speed_mph")),
                    new IntelligenceTimeline.Track("Movement", telemetry, row => Band(BrainContext.Movements, row.Dimension("Movement")),
                        row => Palette.Movement(row.Dimension("Movement")), scale: 1),
                    new IntelligenceTimeline.Track("Active profile", telemetry, row => Band(BrainContext.Profiles, row.Profile),
                        row => Palette.Profile(row.Profile), scale: 1),
                    new IntelligenceTimeline.Track("Radio activity", telemetry, row => Band(BrainContext.RadioLevels, row.Dimension("Radio")),
                        row => Palette.Quality(row.Dimension("Radio")), scale: 1),
                    new IntelligenceTimeline.Track("Battery", telemetry, row => Band(BrainContext.BatteryLevels, row.Dimension("Battery")),
                        row => Palette.Quality(row.Dimension("Battery")), scale: 1),
                    new IntelligenceTimeline.Track("GPS quality", telemetry, row => Band(BrainContext.GpsLevels, row.Dimension("GPS")),
                        row => Palette.Quality(row.Dimension("GPS")), scale: 1),
                    new IntelligenceTimeline.Track("Observed reward", measured, row => row.Score("reward"), scale: 1, maxGap: 0),
                    new IntelligenceTimeline.Track("Learning", learning, row => 0.5,
                        row => Palette.Quality(row.Field("outcome") == "accepted" ? "Good" : row.Field("outcome") == "negative" ? "Poor" : "Moderate")),
                    new IntelligenceTimeline.Track("Autonomous", decisions.Where(row => row.Kind == IntelligenceKind.A), row => 0.5,
                        row => Palette.Quality(row.Applied ? "Good" : row.Blocked ? "Poor" : "Moderate")),
                    new IntelligenceTimeline.Track("Reliability", incidents, row => 0.5, row => Palette.Quality("Poor"))
                }, inspect);
                chart.Children.Add(timeline);
            };
            rewardPicker.SelectionChanged += (sender, args) => drawChart();
            drawChart();
            if (survey != null && survey.RouteSamples.Count > 0)
            {
                IntelligenceWidgets.Heading(section, "Intelligence route · Offline",
                    "Gold markers use a verified receiver fix or two verified fixes no more than 15 seconds apart on the same route segment. Markers indicate the receiver’s position.");
                var routePicker = IntelligenceWidgets.Choice("Route color overlay", IntelligenceRoute.Modes,
                    Array.IndexOf(IntelligenceRoute.Modes, routeChoice));
                var actions = new WrapPanel();
                IntelligenceWidgets.Labeled(actions, "Color route by", routePicker);
                var map = new SurveyMap { Height = 380 };
                actions.Children.Add(IntelligenceWidgets.Button("Fit route", map.Fit));
                section.Children.Add(actions);
                var legend = new WrapPanel();
                section.Children.Add(legend);
                section.Children.Add(IntelligenceWidgets.Card(map));
                map.SetSurvey(survey);
                map.IntelligencePicked += pin =>
                {
                    inspect(pin.Row);
                    inspection.Text += pin.Estimated ? "  ·  Receiver position interpolated between verified fixes." :
                        "  ·  Receiver position from a verified fix.";
                };
                int generation = 0;
                Action newLayer = async () =>
                {
                    routeChoice = (string)routePicker.SelectedItem;
                    string mode = routeChoice;
                    int request = ++generation;
                    var captured = view;
                    legend.Children.Clear();
                    foreach (var entry in RouteLegend(mode))
                    {
                        var key = IntelligenceWidgets.Text("● " + entry.Key, 12, true);
                        key.Margin = new Thickness(0, 3, 12, 4);
                        key.Foreground = SurveyMap.Paint(entry.Value);
                        legend.Children.Add(key);
                    }
                    var route = await System.Threading.Tasks.Task.Run(() => IntelligenceRoute.Build(session, captured, mode));
                    if (!closed && request == generation && captured == view && map.IsLoaded) map.SetIntelligence(route);
                    else if (!closed && request == generation && captured == view && !map.IsLoaded)
                        map.Loaded += (sender, args) => { if (request == generation && captured == view) map.SetIntelligence(route); };
                };
                routePicker.SelectionChanged += (sender, args) => newLayer();
                newLayer();
            }
            else section.Children.Add(IntelligenceWidgets.Text("No verified GPS route is available for this waddle. Intelligence events remain inspectable by elapsed time."));

            IntelligenceWidgets.Heading(section, "Filtered event records");
            var events = learning.Concat(evaluations).Concat(transitions).Concat(decisions).OrderBy(row => row.Elapsed);
            IntelligenceWidgets.Table(section, events.Select(row => new CenterRow(row, Clock(row), KindName(row.Kind),
                    row.Event ?? row.Field("outcome") ?? row.Field("end_reason"), row.Profile,
                    row.OwnContext.ToString(), row.Field("reason") ?? (row.Field("evaluation_rejection") ?? "").Replace('_', ' '),
                    IntelligenceView.Format(row.Score("reward")))),
                new[] { "Time", "Source", "Event", "Profile", "Context", "Reason", "Measured reward" }, item => inspect(item.Record), 375);
        }

        private static IEnumerable<KeyValuePair<string, string>> RouteLegend(string mode)
        {
            yield return new KeyValuePair<string, string>("Event marker", "#8A5417");
            yield return new KeyValuePair<string, string>("Base route / no supporting data", "#537760");
            if (mode == IntelligenceRoute.Modes[1])
                foreach (var label in BrainContext.Profiles) yield return new KeyValuePair<string, string>(label, Palette.Profile(label));
            if (mode == IntelligenceRoute.Modes[2])
                foreach (var label in BrainContext.Movements) yield return new KeyValuePair<string, string>(label, Palette.Movement(label));
            if (mode == IntelligenceRoute.Modes[3] || mode == IntelligenceRoute.Modes[4] || mode == IntelligenceRoute.Modes[5])
            {
                string[] labels = mode == IntelligenceRoute.Modes[3] ? new[] { "<0.40", "0.40–<0.75", "0.75–1.00" } :
                    mode == IntelligenceRoute.Modes[4] ? BrainContext.GpsLevels : BrainContext.RadioLevels;
                for (int i = 0; i < 3; ++i) yield return new KeyValuePair<string, string>(labels[i], Palette.Quality(BrainContext.GpsLevels[i]));
            }
        }

        private static double? Band(string[] choices, string value)
        {
            int index = Array.IndexOf(choices, value);
            return index < 0 ? (double?)null : (index + 1.0) / (choices.Length + 1);
        }

        private static string Clock(DiagnosticRow row)
        {
            return row.Session.StartUtc.HasValue && row.Session.StartUtc.Value.UtcTicks <= DateTimeOffset.MaxValue.UtcTicks -
                (long)row.Elapsed * TimeSpan.TicksPerMillisecond
                ? row.Session.StartUtc.Value.AddMilliseconds(row.Elapsed).UtcDateTime.ToString("u")
                : IntelligenceView.Elapsed(row.Elapsed);
        }

        private static string Milliseconds(string value)
        {
            uint elapsed;
            return UInt32.TryParse(value, out elapsed) ? IntelligenceView.Elapsed(elapsed) : "Unavailable";
        }

        private static string Miles(string value)
        {
            ulong mm;
            return UInt64.TryParse(value, out mm) ? (mm / 1609344.0).ToString("0.00") : "Unavailable";
        }

        private static string OutcomeText(DiagnosticRow row)
        {
            return row == null ? "Unavailable" : row.Profile + " · measured reward " +
                IntelligenceView.Format(row.Score("reward")) + " · reliability " + (row.Field("reliability_constraint") ?? "unavailable");
        }

        private static string Describe(DiagnosticRow row)
        {
            var parts = new List<string> { row.Session.Id + "  ·  " + Clock(row) + "  ·  " + KindName(row.Kind) };
            if (row.Event != null) parts.Add(row.Event);
            if (row.Kind == IntelligenceKind.E || row.Kind == IntelligenceKind.L) parts.Add(row.ContractDetail);
            if (row.ConflictingEvaluation) parts.Add("Conflicting evaluation identity");
            if (row.Profile != null) parts.Add("Active profile " + row.Profile);
            if (row.OwnContext.Index >= 0) parts.Add(row.OwnContext.ToString());
            if (row.ContextSchema == BrainSnapshot.ContextVersion)
            {
                string[] reasons = { "ready", "insufficient evidence", "stale", "unavailable", "incomplete scan",
                    "truncated scan", "scan duration out of range", "uncertain movement", "host GPS service delay" };
                string[] dimensions = { "movement", "radio", "battery", "GPS" };
                foreach (var field in new[] { "context_reasons", "opening_context_reasons", "closing_context_reasons" })
                {
                    var mask = row.UInt(field);
                    if (!mask.HasValue || mask.Value == 0) continue;
                    for (int i = 0; i < dimensions.Length; ++i)
                    {
                        uint reason = (mask.Value >> (i * 4)) & 15;
                        if (reason != 0) parts.Add(field.Replace('_', ' ') + " " + dimensions[i] + " " +
                            (reason < reasons.Length ? reasons[reason] : "unknown"));
                    }
                }
            }
            if (row.Kind == IntelligenceKind.E && row.RewardSchema == BrainSnapshot.RewardVersion)
            {
                foreach (string component in DiagnosticRow.V2Components)
                    parts.Add(component.Replace('_', ' ') + " " + IntelligenceView.Format(row.Score(component)));
                foreach (string proxy in new[] { "wifi_opportunities", "ble_opportunities", "wifi_uncovered_ms",
                             "ble_uncovered_ms", "radio_busy_ms", "display_frames", "duration_ms", "buffered_radio_rows",
                             "unconfirmed_observations", "recorded_observations", "observable_drops", "excess_poll_ms", "gps_excess_poll_ms" })
                    parts.Add(proxy.Replace('_', ' ') + " " + (row.Field(proxy) ?? "Unavailable"));
                parts.Add("efficiency gate " + (row.Field("efficiency_gate") == null ? "unavailable" :
                          row.Flag("efficiency_gate") ? "open" : "closed"));
                parts.Add("evaluation " + (row.Field("evaluation_rejection") ?? "unavailable").Replace('_', ' '));
            }
            if (row.Kind == IntelligenceKind.E && row.OutcomeVersion == BrainSnapshot.AlgorithmVersion)
            {
                if (row.Field("evaluation_outcome") == "terminal_failure")
                    parts.Add(row.TerminalEligible ? "Terminal outcome utility 0. Eligibility supported" :
                        "Terminal outcome excluded from learning");
                var failureAt = row.UInt("failure_elapsed_ms");
                if (failureAt.HasValue) parts.Add("incident time " + IntelligenceView.Elapsed(failureAt.Value));
                uint mask = row.UInt("failure_mask") ?? 0;
                string[] types = { "storage I/O", "card removed", "radio buffer", "index capacity", "identifier",
                    "Wi-Fi scan", "BLE scan", "radios unavailable", "GPS reception", "GPS unavailable", "GPS servicing",
                    "foreground gap", "profile transition", "user stop", "insufficient evidence", "recording loss",
                    "profile deadline", "internal queue" };
                var observed = types.Where((name, index) => (mask & (1u << index)) != 0).ToArray();
                if (observed.Length > 0) parts.Add("recorded evidence " + String.Join(", ", observed));
            }
            foreach (var field in new[] { "outcome_version", "evaluation_outcome", "failure_type", "failure_attribution",
                     "failure_evidence", "failure_amount", "failure_detail", "failure_during_transition", "failure_count", "failure_mask",
                     "safety_action", "learning_intake", "context_version", "normalized_radio_index", "radio_pairs", "context_gps_samples",
                     "context_gps_fixes", "context_gps_state", "radio_last_attempt", "matching_context_samples", "changed_context_samples", "uncertain_context_samples", "decision_id", "evaluation_id", "window_start_ms", "evaluation_start_ms",
                     "previous_profile", "active_at_decision", "recommended_profile", "selection_type", "selection_reason",
                     "confidence", "economy_reward", "economy_count", "balanced_reward", "balanced_count",
                     "performance_reward", "performance_count", "controller_outcome", "requested_profile", "actual_profile",
                     "reason", "restricted_profile_mask", "dwell_remaining_ms", "validity", "matched_at_decision", "followed_manually",
                     "manual_override", "safety_fallback", "outcome", "reward_version", "reliability_constraint", "reward",
                     "end_reason", "smoothed_speed_mph", "gps_speed_mph", "movement_mode", "radio_activity",
                     "battery_pct", "gps_status", "gps_coverage_pct", "sd_write_errors", "dropped_observations" })
            {
                string value = row.Field(field);
                if (value != null) parts.Add(field.Replace('_', ' ') + " " + value);
            }
            var evidenceVersion = row.UInt("evidence_version");
            if (evidenceVersion == 1 || evidenceVersion == 2)
            {
                var mask = row.UInt("eligible_profile_mask") ?? 0;
                parts.Add("policy evidence " + (row.Field("policy_evidence") ?? "Unavailable"));
                parts.Add("probe " + (row.Field("probe_kind") ?? "Unavailable"));
                parts.Add("exploration chance " + IntelligenceView.Format(row.Score("exploration_probability"), "P1"));
                var fallback = row.Field("fallback_reason");
                if (fallback != null) parts.Add("policy fallback " + fallback);
                for (int i = 0; i < BrainContext.Profiles.Length; ++i)
                {
                    string name = BrainContext.Profiles[i], label = name.ToLowerInvariant();
                    parts.Add(name + ((mask & (1u << i)) != 0 ? " eligible" : " excluded") +
                        " · lifetime utility " + (row.Field(label + "_reward") ?? "Unavailable") +
                        " · measured " + (row.Field(label + "_measured") ?? "Unavailable") +
                        " · outings " + (row.Field(label + "_outings") ?? "Unavailable") +
                        " · largest outing " + (row.Field(label + "_largest_outing") ?? "Unavailable") +
                        " · SD " + (row.Field(label + "_utility_sd") ?? "Unavailable") +
                        " · " + (row.Field(label + "_strength") ?? "Unavailable") +
                        " · utility radius " + (row.Field(label + "_uncertainty") ?? "Unavailable") +
                        " · bonus " + (row.Field(label + "_bonus") ?? "Unavailable") +
                        " · selection score " + (row.Field(label + "_decision_score") ?? "Unavailable"));
                    if (evidenceVersion == 2)
                    {
                        parts.Add(name + " recent utility " + (row.Field(label + "_adaptive_utility") ?? "Unavailable") +
                            " · change " + (row.Field(label + "_utility_delta") ?? "Unavailable") +
                            " · policy utility " + (row.Field(label + "_policy_utility") ?? "Unavailable") +
                            " · effective evidence " + (row.Field(label + "_recent_effective") ?? "Unavailable") +
                            " · recent SD " + (row.Field(label + "_recent_sd") ?? "Unavailable") +
                            " · age " + (row.Field(label + "_evidence_age") ?? "Unavailable") +
                            " · recent radius " + (row.Field(label + "_recent_radius") ?? "Unavailable") +
                            " · " + (row.Field(label + "_recent_strength") ?? "Unavailable") +
                            " · " + (row.Field(label + "_adaptive_origin") ?? "Unavailable"));
                    }
                }
            }
            if (row.Kind != IntelligenceKind.E && row.UInt("evaluation_id").HasValue) parts.Add("Associated evaluation: " + OutcomeText(row.Session.EvaluationLink(row)));
            return String.Join("  ·  ", parts);
        }
    }
}
