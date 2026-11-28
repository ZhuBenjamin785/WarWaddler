using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;

namespace SignalRoute
{
    internal sealed class IntelligenceFilter
    {
        public DateTime? From, Through;
        public string Profile, Movement, Radio, Battery, Gps;
        public uint? RewardVersion;
        public bool Dated { get { return From.HasValue || Through.HasValue; } }

        public bool Matches(WaddleSession session, uint elapsed)
        {
            if (!Dated) return true;
            if (!session.StartUtc.HasValue) return false;
            double day = session.StartUtc.Value.UtcDateTime.Ticks / (double)TimeSpan.TicksPerDay + elapsed / 86400000.0;
            return (!From.HasValue || day >= From.Value.Date.Ticks / (double)TimeSpan.TicksPerDay) &&
                (!Through.HasValue || day < Through.Value.Date.Ticks / (double)TimeSpan.TicksPerDay + 1);
        }

        public bool Matches(DiagnosticRow row)
        {
            if (!Matches(row.Session, row.Elapsed)) return false;
            if (Profile != null && row.Profile != Profile && row.Field("recommended_profile") != Profile &&
                row.Field("previous_profile") != Profile) return false;
            if (Movement != null && row.Dimension("Movement") != Movement) return false;
            if (Radio != null && row.Dimension("Radio") != Radio) return false;
            if (Battery != null && row.Dimension("Battery") != Battery) return false;
            if (Gps != null && row.Dimension("GPS") != Gps) return false;
            if (RewardVersion.HasValue)
            {
                var evaluation = row.Session.EvaluationLink(row);
                if ((row.UInt("reward_version") ?? (evaluation == null ? null : evaluation.UInt("reward_version"))) != RewardVersion)
                    return false;
            }
            return true;
        }

    }

    internal sealed class IntelligenceView
    {
        public readonly WaddleSession[] Sessions;
        public readonly DiagnosticRow[] Telemetry, Evaluations, Learning, Decisions, Transitions;
        public readonly IntelligenceFilter Filter;

        public IntelligenceView(WaddleSession[] sessions, IntelligenceFilter filter)
        {
            Sessions = sessions; Filter = filter;
            Telemetry = Rows(IntelligenceKind.T);
            Evaluations = Rows(IntelligenceKind.E);
            Learning = Rows(IntelligenceKind.L);
            Decisions = Rows(IntelligenceKind.S).Concat(Rows(IntelligenceKind.A)).ToArray();
            Transitions = Telemetry.Where(row => row.Event == "profile_transition").ToArray();
        }

        private DiagnosticRow[] Rows(IntelligenceKind kind)
        { return Sessions.SelectMany(session => session.Rows(kind)).Where(Filter.Matches).ToArray(); }

        public IEnumerable<ProfileResult> ProfileResults(string groupBy)
        {
            return Evaluations.Where(row => row.Eligible && row.Profile != null)
                .GroupBy(row => new { row.RewardGroup, row.Profile, Category = groupBy == "Context"
                    ? row.OwnContext.ToString() : groupBy == "Movement" ? row.Dimension("Movement") ?? "Unavailable" : "All" })
                .OrderBy(group => group.Key.RewardGroup).ThenBy(group => group.Key.Category).ThenBy(group => group.Key.Profile)
                .Select(group => new ProfileResult(group.Key.RewardGroup, group.Key.Category, group.Key.Profile, group.ToArray()));
        }

        public IEnumerable<DecisionRecord> DecisionRecords()
        {
            var selected = new HashSet<DiagnosticRow>(Decisions);
            return Sessions.SelectMany(session => session.Rows(IntelligenceKind.S).Concat(session.Rows(IntelligenceKind.A)))
                .Where(row => Filter.Matches(row.Session, row.Elapsed))
                .GroupBy(row => new { row.Session, row.Kind, Id = row.UInt("decision_id").Value })
                .Where(group => group.Any(selected.Contains))
                .Select(group => new DecisionRecord(group.OrderBy(row => row.Elapsed).ThenBy(row => row.Number).ToArray()));
        }

        public IEnumerable<KeyValuePair<string, double>> ProfileTimes()
        {
            if (Filter.Dated || Filter.Movement != null || Filter.Radio != null || Filter.Battery != null ||
                Filter.Gps != null || Filter.RewardVersion.HasValue) yield break;
            var available = Sessions.Select(session => session.Rows(IntelligenceKind.T)
                .LastOrDefault(row => row.Event == "session_end")).Where(row => row != null).ToArray();
            foreach (string profile in BrainContext.Profiles)
            {
                if (Filter.Profile != null && Filter.Profile != profile) continue;
                string field = profile.ToLowerInvariant() + "_session_ms";
                var durations = available.Select(row => row.UInt(field)).Where(value => value.HasValue).ToArray();
                if (durations.Length > 0) yield return Pair(profile + " · " + durations.Length + " ended sessions",
                    durations.Sum(value => value.Value / 60000.0));
            }
        }

        public static IEnumerable<KeyValuePair<string, double>> Count(IEnumerable<string> values)
        {
            return values.GroupBy(value => value ?? "Unavailable").OrderByDescending(group => group.Count())
                .ThenBy(group => group.Key).Select(group => Pair(group.Key, group.Count()));
        }

        public static KeyValuePair<string, double> Pair(string name, double value)
        { return new KeyValuePair<string, double>(name, value); }

        public static bool Accepted(DiagnosticRow row)
        {
            return row.UInt("reward_version") == BrainSnapshot.RewardVersion &&
                (row.Field("outcome") == "accepted" || row.Field("outcome") == "negative");
        }

        public static string Elapsed(uint ms)
        {
            var time = TimeSpan.FromMilliseconds(ms);
            return ((int)time.TotalHours).ToString("00") + time.ToString(@"\:mm\:ss\.fff");
        }
        public static string Format(double? value, string pattern = "0.000") { return value.HasValue ? value.Value.ToString(pattern) : "Unavailable"; }
        public static string OrUnavailable(string value) { return value ?? "Unavailable"; }
    }

    internal sealed class ProfileResult
    {
        public readonly string Group, Category, Profile;
        public readonly DiagnosticRow[] Samples;
        public readonly double Mean, Median;
        public readonly int Failures, KnownReliability;

        public ProfileResult(string group, string category, string profile, DiagnosticRow[] samples)
        {
            Group = group; Category = category; Profile = profile; Samples = samples;
            double[] rewards = samples.Select(row => row.Score("reward").Value).OrderBy(value => value).ToArray();
            Mean = rewards.Average();
            Median = (rewards[(rewards.Length - 1) / 2] + rewards[rewards.Length / 2]) / 2;
            Failures = samples.Count(row => row.ReliabilityFailure);
            KnownReliability = samples.Count(row => row.ReliabilityFailure || row.Field("reliability_constraint") == "PASS");
        }

        public string Score(string field)
        {
            var measured = Samples.Select(row => row.Score(field)).Where(score => score.HasValue).ToArray();
            return measured.Length == 0 ? "Unavailable" :
                IntelligenceView.Format(measured.Average()) + " (n=" + measured.Length + ")";
        }
    }

    internal sealed class DecisionRecord
    {
        public readonly DiagnosticRow[] Events;
        public DecisionRecord(DiagnosticRow[] events) { Events = events; }
        public DiagnosticRow Recommendation { get { return Events.FirstOrDefault(row => row.Recommendation); } }
        public bool Applied { get { return Events.Any(row => row.Applied); } }
        public bool Blocked { get { return Events.Any(row => row.Blocked); } }
        public bool ManualOverride { get { return Events.Any(row => row.Flag("manual_override")); } }
        public bool SafetyFallback { get { return Events.Any(row => row.Flag("safety_fallback")); } }
        public bool Matched { get { return Events.Any(row => row.Flag("matched_at_decision")) ||
            (Recommendation != null && Recommendation.Field("previous_profile") == Recommendation.Field("recommended_profile")); } }
        public bool Followed { get { return Events.Any(row => row.Flag("followed_manually")); } }
        public bool ReliabilityFailure { get { return Events.Any(row => row.Event == "recording_fault" ||
            (row.Session.EvaluationLink(row) != null && row.Session.EvaluationLink(row).ReliabilityFailure)); } }

        public bool Matches(string selection)
        {
            switch (selection)
            {
                case "Exploration": return Events.Any(row => row.Field("selection_type") == "exploration");
                case "Exploitation": return Events.Any(row => row.Field("selection_type") == "exploitation");
                case "Fallback": return SafetyFallback || Events.Any(row => row.Field("selection_type") == "fallback");
                case "Successful transitions": return Applied;
                case "Blocked transitions": return Blocked;
                case "Manual overrides": return ManualOverride;
                case "Reliability failures": return ReliabilityFailure;
                default: return true;
            }
        }
    }

    internal sealed class IntelligenceRoute
    {
        public static readonly string[] Modes = { "Standard route", "Active profile", "Movement", "Observed reward", "GPS quality", "Radio activity" };
        public readonly Dictionary<Sample, string> Colors = new Dictionary<Sample, string>();
        public readonly List<IntelligencePin> Pins = new List<IntelligencePin>();

        public static IntelligenceRoute Build(WaddleSession session, IntelligenceView view, string mode)
        {
            var result = new IntelligenceRoute();
            if (session.Survey == null) return result;
            var samples = session.Survey.RouteSamples;
            var telemetry = session.Rows(IntelligenceKind.T).ToArray();
            var windows = session.Rows(IntelligenceKind.E).ToArray();
            int t = -1, e = 0;
            for (int i = 1; i < samples.Count; ++i)
            {
                var before = samples[i - 1];
                var after = samples[i];
                if (mode == Modes[0] || before.Quality != GpsQuality.Verified || after.Quality != GpsQuality.Verified ||
                    !session.Survey.ContinuesRoute(before, after) || !view.Filter.Matches(session, before.Elapsed)) continue;
                // The complete interval must agree with one measured evaluation or nearby telemetry.
                while (t + 1 < telemetry.Length && telemetry[t + 1].Elapsed <= before.Elapsed) ++t;
                while (e < windows.Length && windows[e].Elapsed < after.Elapsed) ++e;
                DiagnosticRow at = t < 0 ? null : telemetry[t];
                DiagnosticRow next = t + 1 >= telemetry.Length ? null : telemetry[t + 1];
                var window = e < windows.Length ? windows[e] : null;
                string color = null;
                if (mode == Modes[3])
                {
                    if (window != null && window.UInt("start_elapsed_ms") <= before.Elapsed &&
                        window.RewardGroup != null && view.Filter.Matches(window))
                    {
                        double? score = window.Score("reward");
                        if (score.HasValue) color = Palette.Quality(score.Value < 0.4 ? "Poor" : score.Value < 0.75 ? "Moderate" : "Good");
                    }
                }
                else if (at != null && after.Elapsed - at.Elapsed <= 25000 &&
                    next != null && next.Elapsed >= after.Elapsed && next.Elapsed - at.Elapsed <= 25000 &&
                    view.Filter.Matches(at) && view.Filter.Matches(next))
                {
                    string value = RouteValue(at, mode);
                    if (value != null && value == RouteValue(next, mode))
                        color = mode == Modes[1] ? Palette.Profile(value) : mode == Modes[2] ? Palette.Movement(value) : Palette.Quality(value);
                }
                if (color != null) result.Colors.Add(after, color);
            }

            // Pin at most 300 events in the route view. The full event list remains available in the timeline table.
            var events = view.Evaluations.Concat(view.Learning).Concat(view.Decisions).Concat(view.Transitions)
                .Where(row => row.Session == session).OrderBy(row => row.Elapsed).ToArray();
            for (int i = 0, stride = Math.Max(1, (events.Length + 299) / 300); i < events.Length; i += stride)
            {
                var row = events[i];
                bool estimated;
                Coordinates? point = session.Locate(row.Elapsed, out estimated);
                if (point.HasValue) result.Pins.Add(new IntelligencePin { Row = row, Point = point.Value, Estimated = estimated });
            }
            return result;
        }

        private static string RouteValue(DiagnosticRow row, string mode)
        {
            return mode == Modes[1] ? row.Profile : mode == Modes[2] ? row.Dimension("Movement") :
                mode == Modes[4] ? row.Dimension("GPS") : row.Dimension("Radio");
        }
    }

    internal sealed class IntelligencePin { public DiagnosticRow Row; public Coordinates Point; public bool Estimated; }

    internal static class Palette
    {
        public const string Unknown = "#615B46";
        public static string Profile(string profile)
        {
            switch (profile)
            {
                case "Economy": return "#267455";
                case "Balanced": return "#335E8A";
                case "Performance": return "#9D4F22";
                default: return Unknown;
            }
        }

        public static string Movement(string movement)
        {
            switch (movement)
            {
                case "Resting": return "#676A60";
                case "Warwalking": return "#267455";
                case "Warcycling": return "#335E8A";
                case "Wardriving": return "#9A4775";
                default: return Unknown;
            }
        }

        public static string Quality(string quality)
        {
            switch (quality)
            {
                case "Good": case "High": return "#267455";
                case "Moderate": return "#8E6423";
                case "Poor": case "Low": return "#9D4C45";
                default: return Unknown;
            }
        }
    }
}
