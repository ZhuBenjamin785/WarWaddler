using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Threading;

namespace SignalRoute
{
    internal enum IntelligenceKind { R, T, E, L, S, A, Brain, Unknown }

    internal sealed class DiagnosticRow
    {
        public readonly WaddleSession Session;
        public readonly IntelligenceKind Kind;
        private readonly Dictionary<string, int> columns;
        private readonly string[] fields;
        private readonly string rewardGroup;
        private readonly BrainContext context;
        public readonly uint Elapsed;
        public readonly int Number;
        public bool ConflictingEvaluation;

        public DiagnosticRow(WaddleSession session, IntelligenceKind kind, Dictionary<string, int> columns,
                             string[] fields, uint elapsed, int number)
        {
            Session = session; Kind = kind; this.columns = columns; this.fields = fields; Elapsed = elapsed; Number = number;
            if (kind == IntelligenceKind.E) rewardGroup = ReadRewardGroup();
            context = ReadContext();
        }

        public string Field(string name)
        {
            int index;
            if (!columns.TryGetValue(name, out index)) return null;
            var value = fields[index];
            return value.Length == 0 || value == "N/A" ? null : value;
        }

        public uint? UInt(string name)
        {
            uint value;
            return UInt32.TryParse(Field(name), NumberStyles.None, CultureInfo.InvariantCulture, out value) ? value : (uint?)null;
        }

        public double? Decimal(string name)
        {
            double value;
            return Double.TryParse(Field(name), NumberStyles.Float, CultureInfo.InvariantCulture, out value) &&
                !Double.IsNaN(value) && !Double.IsInfinity(value) ? value : (double?)null;
        }

        public double? Score(string name)
        {
            double? value = Decimal(name);
            return value >= 0 && value <= 1 ? value : null;
        }

        public bool Flag(string name) { return Field(name) == "1"; }
        public uint ContextSchema { get { return Field("context_version") == null ? BrainSnapshot.LegacyContextVersion : UInt("context_version") ?? 0u; } }
        public string Event { get { return Field("event"); } }
        public string Profile
        {
            get
            {
                if (Kind == IntelligenceKind.A) return Field("actual_profile") ?? Field("previous_profile");
                return Field(Kind == IntelligenceKind.S ? "active_profile" : "operating_profile");
            }
        }
        public bool Recommendation
        {
            get { return Kind == IntelligenceKind.S ? Event == "decision" :
                Kind == IntelligenceKind.A && (Event == "decision" || Event == "safety_fallback") &&
                Field("recommended_profile") != null; }
        }
        public bool Applied { get { return Kind == IntelligenceKind.A && Event == "transition" && Field("controller_outcome") == "applied"; } }
        public bool Blocked
        {
            get { return Kind == IntelligenceKind.A && Event != "evaluation" &&
                  (Field("controller_outcome") == "blocked" || Field("controller_outcome") == "cancelled"); }
        }
        public bool ReliabilityFailure { get { return Kind == IntelligenceKind.E && Field("reliability_constraint") == "FAIL"; } }
        public string RewardGroup { get { return rewardGroup; } }
        public static readonly string[] V2Components = { "reliability", "survey_adequacy", "resource_efficiency", "processing_health" };
        private static readonly double[] V2Weights = { 0.35, 0.30, 0.25, 0.10 };
        public uint? RewardSchema { get { return UInt("reward_version"); } }
        public bool HasContract { get { return columns.ContainsKey("reward_composition_id") || columns.ContainsKey("evaluator_config_id"); } }
        public bool CompatibleContract
        {
            get
            {
                if (!BrainSnapshot.KnownComposition(RewardSchema, ContextSchema) ||
                    !BrainSnapshot.KnownOutcome(OutcomeVersion, RewardSchema, ContextSchema)) return false;
                if (!HasContract) return true;
                return RewardSchema == BrainSnapshot.RewardVersion && OutcomeVersion == BrainSnapshot.AlgorithmVersion &&
                    UInt("reward_composition_id") == BrainSnapshot.CanonicalComposition &&
                    UInt("evaluator_config_id") == BrainSnapshot.CanonicalConfiguration && UInt("session_token") > 0;
            }
        }
        public string ContractDetail
        {
            get
            {
                return !HasContract ? (CompatibleContract ? "Historical contract" : "Unsupported historical schema") :
                    (CompatibleContract ? "Verified scoring contract" : "Unsupported scoring contract") +
                    " · Composition " + (Field("reward_composition_id") ?? "unavailable") +
                    " · Evaluator " + (Field("evaluator_config_id") ?? "unavailable");
            }
        }
        public string OutcomeCohort
        {
            get
            {
                return "Reward " + (RewardSchema.HasValue ? RewardSchema.Value.ToString() : "unknown") +
                    " · Context " + ContextSchema + " · Outcomes " + OutcomeVersion + " · " +
                    (CompatibleContract && RewardSchema == BrainSnapshot.RewardVersion &&
                     OutcomeVersion == BrainSnapshot.AlgorithmVersion ? "Evaluator " + BrainSnapshot.CanonicalConfiguration :
                     ContractDetail);
            }
        }
        public uint OutcomeVersion { get { return Field("outcome_version") == null ? 1u : UInt("outcome_version") ?? 0u; } }
        public string Attribution
        {
            get { return Field("failure_attribution") ?? (ReliabilityFailure ? "unknown" : null); }
        }
        public bool TerminalEligible
        {
            get
            {
                return Kind == IntelligenceKind.E && !ConflictingEvaluation && CompatibleContract && OutcomeVersion == BrainSnapshot.AlgorithmVersion &&
                    RewardSchema == BrainSnapshot.RewardVersion && ContextSchema == BrainSnapshot.ContextVersion &&
                    Field("evaluation_outcome") == "terminal_failure" && Field("end_reason") == "terminal_failure" &&
                    Attribution == "confirmed_profile" && Field("failure_evidence") == "isolated" &&
                    (Field("failure_type") == "profile_deadline" || Field("failure_type") == "internal_queue") &&
                    Field("failure_during_transition") == "0" && Field("full_window") == "0" &&
                    UInt("contributor_mask") == 0 && Score("reward") == 0 &&
                    V2Components.All(part => Field(part) == null && Score("effective_" + part + "_weight") == 0) &&
                    (!HasContract || (UInt("failure_elapsed_ms") == Elapsed && UInt("failure_amount") > 0)) && Flag("stable_context") &&
                    OwnContext.Index >= 0 && UInt("closing_context") == (uint)OwnContext.Index && Flag("terminal_eligible");
            }
        }
        public bool SafetyIntervention
        {
            get { return Field("safety_action") == "stop_and_cooldown" || Field("safety_action") == "stop_recording" ||
                         Field("safety_action") == "suspend_autonomy"; }
        }

        private string ReadRewardGroup()
        {
            if (!CompatibleContract ||
                (OutcomeVersion == BrainSnapshot.AlgorithmVersion && Field("evaluation_outcome") != "complete_v2")) return null;
            uint? mask = UInt("contributor_mask");
            if (RewardSchema == BrainSnapshot.RewardVersion)
            {
                if (mask != 15) return null;
                double sum = 0;
                for (int i = 0; i < V2Components.Length; ++i)
                {
                    var score = Score(V2Components[i]);
                    var weight = Score("effective_" + V2Components[i] + "_weight");
                    if (!score.HasValue || !weight.HasValue || Math.Abs(weight.Value - V2Weights[i]) > 0.000005) return null;
                    sum += V2Weights[i] * score.Value;
                }
                var gate = Field("reliability_constraint");
                var reward = Score("reward");
                if ((gate != "PASS" && gate != "FAIL") || !reward.HasValue ||
                    Math.Abs(reward.Value - (gate == "FAIL" ? 0 : sum)) > 0.00002) return null;
                return OutcomeCohort + " · Reliability 35% / Adequacy 30% / Resources 25% / Health 10%";
            }
            // Reward v1 never assigns an energy score, because the firmware has no energy measurement.
            if (!mask.HasValue || mask == 0 || mask > 15 || (mask.Value & 2) != 0) return null;
            string[] parts = { "reliability", "energy", "processing", "gps" };
            var weights = new List<string>();
            double total = 0;
            for (int i = 0; i < parts.Length; ++i)
            {
                string part = parts[i];
                bool available = (mask.Value & (1 << i)) != 0;
                double? weight = Score("effective_" + part + "_weight");
                if (!weight.HasValue || (available && (!Score(part == "gps" ? "gps_quality" : part).HasValue || weight <= 0)) ||
                    (!available && weight != 0)) return null;
                total += weight.Value;
                if (available) weights.Add(part + " " + weight.Value.ToString("P3", CultureInfo.InvariantCulture));
            }
            return Math.Abs(total - 1) <= 0.00005 ? "v" + UInt("reward_version") + " · Context " +
                ContextSchema + " · " + String.Join(" / ", weights) : null;
        }
        public bool Eligible
        {
            get { return Kind == IntelligenceKind.E && !ConflictingEvaluation && Attribution != "external" && Flag("full_window") && Flag("sufficient_evidence") &&
                Flag("comparable") && (ContextSchema == BrainSnapshot.LegacyContextVersion || Flag("stable_context")) &&
                BrainContext.Profiles.Contains(Profile) && Score("reward").HasValue && RewardGroup != null; }
        }

        public BrainContext OwnContext { get { return context; } }

        private BrainContext ReadContext()
        {
            if (ContextSchema == BrainSnapshot.ContextVersion)
            {
                string column = Kind == IntelligenceKind.E ? "opening_context" :
                    Kind == IntelligenceKind.L ? "start_context" : Kind == IntelligenceKind.T ? "context_id" : "context";
                uint? key = UInt(column);
                return new BrainContext(key < BrainSnapshot.ContextCount ? (int)key.Value : -1);
            }
            if (ContextSchema != BrainSnapshot.LegacyContextVersion) return new BrainContext(-1);
            if (Kind == IntelligenceKind.S || Kind == IntelligenceKind.A || Kind == IntelligenceKind.L)
            {
                uint? index = UInt(Kind == IntelligenceKind.L ? "evaluated_context" : "context");
                return new BrainContext(index < BrainSnapshot.ContextCount ? (int)index.Value : -1);
            }
            if (Kind == IntelligenceKind.E)
                return BrainContext.Classify(Field("movement_mode"), Field("radio_activity"), Decimal("battery_pct"),
                    UInt("gps_valid_sentences") >= 3 && UInt("gps_live_ms") > 0 ? Score("gps_fix_fraction") : null);
            return BrainContext.Classify(Field("movement_mode"), Field("radio_activity"), Decimal("battery_pct"),
                Field("gps_status") == null || Field("gps_status") == "No data" ? null : Decimal("gps_coverage_pct") / 100);
        }
        public string Dimension(string field)
        {
            var context = OwnContext;
            if (ContextSchema != BrainSnapshot.LegacyContextVersion)
            {
                if (ContextSchema != BrainSnapshot.ContextVersion) return null;
                switch (field)
                {
                    case "Movement": return context.Movement ?? Field("context_movement");
                    case "Radio": return context.Radio ?? Field("context_radio_band");
                    case "Battery": return context.Battery ?? Field("context_battery_band");
                    case "GPS": return context.Gps ?? Field("context_gps_band");
                    default: return null;
                }
            }
            switch (field)
            {
                case "Movement": return context.Movement ?? Field("movement_mode");
                case "Radio": return context.Radio ?? Field("radio_activity");
                case "Battery":
                    double? battery = Decimal("battery_pct");
                    return context.Battery ?? (battery >= 0 && battery <= 100 ?
                        BrainContext.BatteryLevels[battery < 25 ? 0 : battery <= 60 ? 1 : 2] : null);
                case "GPS":
                    double? gps = Kind == IntelligenceKind.E ?
                        (UInt("gps_valid_sentences") >= 3 && UInt("gps_live_ms") > 0 ? Score("gps_fix_fraction") : null) :
                        Field("gps_status") == "No data" ? null : Decimal("gps_coverage_pct") / 100;
                    return context.Gps ?? (gps >= 0 && gps <= 1 ? BrainContext.GpsLevels[gps < 0.50 ? 0 : gps < 0.80 ? 1 : 2] : null);
                default: return null;
            }
        }
    }

    internal sealed class WaddleSession
    {
        public readonly string Id;
        public readonly Dictionary<IntelligenceKind, List<DiagnosticRow>> Logs = new Dictionary<IntelligenceKind, List<DiagnosticRow>>();
        public readonly HashSet<IntelligenceKind> Present = new HashSet<IntelligenceKind>();
        public readonly List<string> Warnings = new List<string>();
        public Survey Survey;
        public string ObservationFile;
        public DateTimeOffset? StartUtc;
        public uint? Duration;
        public uint Latest;
        public int Observations;
        private readonly Dictionary<uint, DiagnosticRow> evaluationsByNumber = new Dictionary<uint, DiagnosticRow>();
        private readonly Dictionary<uint, DiagnosticRow> evaluationsByEnd = new Dictionary<uint, DiagnosticRow>();
        private readonly Dictionary<uint, DiagnosticRow> verifiedLinks = new Dictionary<uint, DiagnosticRow>();
        private readonly Dictionary<DiagnosticRow, DiagnosticRow> links = new Dictionary<DiagnosticRow, DiagnosticRow>();
        public bool EvaluationOrdinalsReliable;
        public WaddleSession(string id) { Id = id; }

        public IEnumerable<DiagnosticRow> Rows(IntelligenceKind kind)
        {
            List<DiagnosticRow> records;
            return Logs.TryGetValue(kind, out records) ? (IEnumerable<DiagnosticRow>)records : Enumerable.Empty<DiagnosticRow>();
        }

        public DiagnosticRow EvaluationLink(DiagnosticRow row)
        {
            DiagnosticRow result;
            return links.TryGetValue(row, out result) ? result : null;
        }

        public void Index()
        {
            uint? end = Rows(IntelligenceKind.T).Where(row => row.Event == "session_end").Select(row => (uint?)row.Elapsed).Max();
            end = end ?? Rows(IntelligenceKind.E).Where(row => row.Field("end_reason") == "session_end").Select(row => (uint?)row.Elapsed).Max();
            Duration = end;
            Latest = Logs.Values.SelectMany(rows => rows).Select(row => row.Elapsed).DefaultIfEmpty(0u).Max();
            if (Survey != null && Survey.Samples.Count > 0) Latest = Math.Max(Latest, Survey.Samples.Last().Elapsed);
            foreach (var row in Rows(IntelligenceKind.E))
            {
                // Historical rows use physical order. New rows carry a stable ID even when timestamps coincide.
                var id = row.UInt("evaluation_id") ?? (uint)row.Number;
                DiagnosticRow other;
                if (evaluationsByNumber.TryGetValue(id, out other))
                {
                    if (other != null) other.ConflictingEvaluation = true;
                    row.ConflictingEvaluation = true;
                    evaluationsByNumber[id] = null;
                }
                else evaluationsByNumber.Add(id, row);
                if (evaluationsByEnd.ContainsKey(row.Elapsed)) evaluationsByEnd[row.Elapsed] = null;
                else evaluationsByEnd.Add(row.Elapsed, row);
            }
            DiagnosticRow latestEnding = null;
            foreach (var row in Rows(IntelligenceKind.E).Where(row => row.UInt("evaluation_id") > 0)
                .OrderBy(row => row.UInt("start_elapsed_ms")).ThenBy(row => row.Elapsed))
            {
                if (latestEnding != null && row.UInt("start_elapsed_ms") < latestEnding.Elapsed)
                    row.ConflictingEvaluation = latestEnding.ConflictingEvaluation = true;
                if (latestEnding == null || row.Elapsed > latestEnding.Elapsed) latestEnding = row;
            }
            if (Rows(IntelligenceKind.E).Any(row => row.ConflictingEvaluation))
                Warnings.Add("Conflicting evaluation windows remain visible and are excluded from scored comparisons.");
            var orderedEnds = evaluationsByEnd.Keys.OrderBy(value => value).ToList();
            var learningByEvaluation = new Dictionary<DiagnosticRow, DiagnosticRow>();
            bool conflictingLearning = false;
            foreach (var row in Rows(IntelligenceKind.L))
            {
                uint? id = row.UInt("evaluation_id");
                DiagnosticRow match;
                if (!id.HasValue) continue;
                bool found = row.OutcomeVersion == BrainSnapshot.AlgorithmVersion
                    ? evaluationsByNumber.TryGetValue(id.Value, out match)
                    : evaluationsByEnd.TryGetValue(row.Elapsed, out match);
                if (!found || match == null || match.Elapsed != row.Elapsed || match.OutcomeVersion != row.OutcomeVersion ||
                    match.UInt("start_elapsed_ms") != row.UInt("evaluation_start_ms") || match.Profile != row.Profile ||
                    match.UInt("reward_version") != row.UInt("reward_version") || match.ContextSchema != row.ContextSchema ||
                    match.HasContract != row.HasContract ||
                    match.Field("reward_composition_id") != row.Field("reward_composition_id") ||
                    match.Field("evaluator_config_id") != row.Field("evaluator_config_id") ||
                    match.Field("session_token") != row.Field("session_token")) continue;
                DiagnosticRow existing;
                if (verifiedLinks.TryGetValue(id.Value, out existing) && existing != match) verifiedLinks[id.Value] = null;
                else verifiedLinks[id.Value] = match;
                if (!learningByEvaluation.TryGetValue(match, out existing))
                {
                    learningByEvaluation.Add(match, row);
                    links[row] = match;
                }
                else if (existing != null &&
                    (existing.Field("outcome") != row.Field("outcome") || existing.Score("reward") != row.Score("reward") ||
                     existing.OwnContext.Index != row.OwnContext.Index || existing.Attribution != row.Attribution ||
                     existing.Field("evaluation_outcome") != row.Field("evaluation_outcome")))
                {
                    links.Remove(existing);
                    learningByEvaluation[match] = null;
                    conflictingLearning = true;
                }
                if ((match.UInt("evaluation_id") ?? (uint)match.Number) != id.Value) EvaluationOrdinalsReliable = false;
            }
            if (conflictingLearning)
                Warnings.Add("Conflicting learning rows remain visible and are excluded from scored comparisons.");
            foreach (var row in Rows(IntelligenceKind.S).Concat(Rows(IntelligenceKind.A)))
            {
                uint? id = row.UInt("evaluation_id");
                DiagnosticRow match;
                if (!id.HasValue) continue;
                if (!verifiedLinks.TryGetValue(id.Value, out match) &&
                    (!EvaluationOrdinalsReliable || !evaluationsByNumber.TryGetValue(id.Value, out match))) continue;
                if (match == null || match.Elapsed > row.Elapsed || match.ContextSchema != row.ContextSchema) continue;
                if (row.Kind == IntelligenceKind.S && match.UInt("start_elapsed_ms") != row.UInt("window_start_ms")) continue;
                // advance() can publish the window boundary just before the controller logs its event.
                if (row.Kind == IntelligenceKind.A && (row.Event != "evaluation" ||
                    match.Profile != row.Field("actual_profile") ||
                    (orderedEnds.Count > 0 && LastAtOrBefore(orderedEnds, row.Elapsed) != match.Elapsed))) continue;
                links[row] = match;
            }
        }

        private static uint LastAtOrBefore(List<uint> values, uint elapsed)
        {
            int match = values.BinarySearch(elapsed);
            return match >= 0 ? values[match] : values[~match - 1];
        }

        public Coordinates? Locate(uint elapsed)
        {
            bool estimated;
            return Locate(elapsed, out estimated);
        }

        public Coordinates? Locate(uint elapsed, out bool estimated)
        {
            estimated = false;
            if (Survey == null) return null;
            var points = Survey.RouteSamples;
            int low = 0, high = points.Count;
            while (low < high)
            {
                int middle = low + (high - low) / 2;
                if (points[middle].Elapsed < elapsed) low = middle + 1;
                else high = middle;
            }
            if (low == points.Count || points[low].Quality != GpsQuality.Verified) return null;
            var after = points[low];
            if (after.Elapsed == elapsed) return after.Position;
            if (low == 0) return null;
            var before = points[low - 1];
            uint span = after.Elapsed - before.Elapsed;
            if (before.Quality != GpsQuality.Verified || span > 15000 || !Survey.ContinuesRoute(before, after)) return null;
            estimated = true;
            return Coordinates.Interpolate(before.Position, after.Position, (elapsed - before.Elapsed) / (double)span);
        }
    }

    internal static class DiagnosticCsv
    {
        private static readonly Dictionary<IntelligenceKind, string> Required = new Dictionary<IntelligenceKind, string>
        {
            { IntelligenceKind.T, "session_id,elapsed_ms,movement_mode,radio_activity,gps_status" },
            { IntelligenceKind.E, "session_id,start_elapsed_ms,end_elapsed_ms,duration_ms,operating_profile,reward,confidence,reward_version" },
            { IntelligenceKind.L, "session_id,evaluation_id,elapsed_ms,evaluation_start_ms,operating_profile,evaluated_context,outcome,reward_version" },
            { IntelligenceKind.S, "session_id,decision_id,event,elapsed_ms,window_start_ms,evaluation_id,context,active_profile,recommended_profile" },
            { IntelligenceKind.A, "session_id,decision_id,event,elapsed_ms,context,previous_profile,controller_outcome,actual_profile,evaluation_id" }
        };

        public static IntelligenceKind Detect(string header)
        {
            if (header == null) return IntelligenceKind.Unknown;
            var fields = new HashSet<string>(header.Split(','), StringComparer.Ordinal);
            if (Survey.IsRecordingHeader(header)) return IntelligenceKind.R;
            foreach (var pair in Required)
                if (pair.Value.Split(',').All(fields.Contains)) return pair.Key;
            return IntelligenceKind.Unknown;
        }

        public static void Read(string path, IntelligenceKind kind, WaddleSession session, CancellationToken cancellation)
        {
            using (var reader = File.OpenText(path))
            {
                var header = reader.ReadLine();
                if (Detect(header) != kind) throw new InvalidDataException("Unsupported diagnostic header.");
                var columns = new Dictionary<string, int>(StringComparer.Ordinal);
                var names = header.Split(',');
                for (int i = 0; i < names.Length; ++i)
                {
                    if (columns.ContainsKey(names[i])) throw new InvalidDataException("Duplicate diagnostic columns.");
                    columns.Add(names[i], i);
                }
                int bad = 0, versions = 0, contexts = 0, number = 0;
                var rows = new List<DiagnosticRow>();
                var unique = new HashSet<string>(StringComparer.Ordinal);
                var eventIds = new HashSet<uint>();
                string clock = kind == IntelligenceKind.E ? "end_elapsed_ms" : "elapsed_ms";
                string line;
                while ((line = reader.ReadLine()) != null)
                {
                    cancellation.ThrowIfCancellationRequested();
                    if (String.IsNullOrWhiteSpace(line)) continue;
                    ++number;
                    string[] fields = line.Split(','); // Firmware writes comma-free scalar fields.
                    uint elapsed;
                    if (fields.Length != names.Length || !String.Equals(fields[columns["session_id"]], session.Id,
                        StringComparison.OrdinalIgnoreCase) || !UInt32.TryParse(fields[columns[clock]], NumberStyles.None,
                        CultureInfo.InvariantCulture, out elapsed)) { ++bad; continue; }
                    var row = new DiagnosticRow(session, kind, columns, fields, elapsed, number);
                    if (kind == IntelligenceKind.E && (!row.UInt("start_elapsed_ms").HasValue ||
                        row.UInt("start_elapsed_ms") > elapsed || row.UInt("duration_ms") != elapsed - row.UInt("start_elapsed_ms")))
                    { ++bad; continue; }
                    if ((kind == IntelligenceKind.S || kind == IntelligenceKind.A) && !(row.UInt("decision_id") > 0) ||
                        kind == IntelligenceKind.L && (!(row.UInt("evaluation_id") > 0) ||
                        !row.UInt("evaluation_start_ms").HasValue || row.UInt("evaluation_start_ms") > elapsed))
                    { ++bad; continue; }
                    if (kind == IntelligenceKind.L ? !eventIds.Add(row.UInt("evaluation_id").Value) : !unique.Add(line))
                    { ++bad; continue; }
                    if ((kind == IntelligenceKind.E || kind == IntelligenceKind.L) && !row.CompatibleContract) ++versions;
                    string context = row.Field(kind == IntelligenceKind.L ? "evaluated_context" : "context");
                    if (context != null && row.OwnContext.Index < 0) ++contexts;
                    rows.Add(row);
                }
                session.Logs[kind] = rows.OrderBy(row => row.Elapsed).ThenBy(row => row.Number).ToList();
                if (kind == IntelligenceKind.E)
                    session.EvaluationOrdinalsReliable = bad == 0 && rows.Zip(rows.Skip(1),
                        (first, next) => first.Elapsed <= next.UInt("start_elapsed_ms")).All(ordered => ordered);
                if (bad > 0) session.Warnings.Add(kind + " · " + bad + " malformed, mismatched or duplicate rows skipped.");
                if (versions > 0) session.Warnings.Add(kind + " · " + versions + " rows with unsupported scoring contracts. Scores are excluded from compatible comparisons.");
                if (contexts > 0) session.Warnings.Add(kind + " · " + contexts + " unrecognized contexts. Context details are unavailable.");
            }
        }
    }
}
