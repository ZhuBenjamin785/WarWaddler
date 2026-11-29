using System;
using System.IO;
using System.Linq;

namespace SignalRoute
{
    internal enum BrainIntegrity { Valid, Corrupt, Incompatible }

    internal struct RecentEvidence
    {
        public readonly float Mean, Moment, WeightSquares, OutingSquares;
        public readonly ushort Age;
        public readonly byte Samples;

        public RecentEvidence(float mean, float moment, float weights, float outings, ushort age, byte samples)
        {
            Mean = mean; Moment = moment; WeightSquares = weights; OutingSquares = outings;
            Age = age; Samples = samples;
        }

        public bool Valid(uint measured)
        {
            if (Samples == 0) return Mean == 0 && Moment == 0 && WeightSquares == 0 && OutingSquares == 0 && Age == 0;
            if (Samples > measured || !(Mean >= 0 && Mean <= 1) || !(Moment >= 0 && Moment <= .251f) ||
                !(WeightSquares > 0 && WeightSquares <= 1) || !(OutingSquares >= WeightSquares - .00001f && OutingSquares <= 1))
                return false;
            return Samples == 1 ? Moment == 0 && WeightSquares == 1 && OutingSquares == 1 :
                WeightSquares < 1 && WeightSquares * Samples >= .9999f;
        }

        public double? StdDev { get { return Samples > 1 ? (double?)Math.Sqrt(Moment / (1 - (double)WeightSquares)) : null; } }
        public double Effective
        {
            get { return Samples == 0 ? 0 : Math.Min(Samples, Math.Min(1.0 / WeightSquares, 1.0 / OutingSquares)) / (1 + Age / 24.0); }
        }
        public double Width
        {
            get
            {
                if (Samples == 0) return .65;
                double width = (.13 + .8 * (StdDev ?? .5)) / Math.Sqrt(Math.Max(.25, Effective)) + .10 * Age / (24 + Age);
                return Math.Min(.65, Math.Max(.025, width));
            }
        }
        public string Strength(bool prior)
        {
            if (Samples == 0) return prior ? "Limited" : "Unknown";
            if (Samples < 4 || Effective < 1.5 || Age >= 36) return "Limited";
            return Samples >= 12 && Effective >= 4 && Age < 24 && Width <= .18 ? "Established" : "Developing";
        }
    }

    internal struct BrainAction
    {
        public readonly float Estimate;
        public readonly uint Count;
        public readonly float MeasuredMean, M2;
        public readonly uint Measured, Outings, LargestOuting;
        public readonly RecentEvidence Recent;
        public BrainAction(float estimate, uint count, float measuredMean = 0, float m2 = 0,
                           uint measured = 0, uint outings = 0, uint largestOuting = 0, RecentEvidence recent = default(RecentEvidence))
        {
            Estimate = estimate; Count = count; MeasuredMean = measuredMean; M2 = m2;
            Measured = measured; Outings = outings; LargestOuting = largestOuting;
            Recent = recent;
        }
        public double? Variance { get { return Measured < 2 ? (double?)null : M2 / (double)(Measured - 1); } }
        public double? StdDev { get { return Variance.HasValue ? (double?)Math.Sqrt(Variance.Value) : null; } }
        public double? Concentration { get { return Measured == 0 ? (double?)null : LargestOuting / (double)Measured; } }
        public double Width
        {
            get
            {
                if (Measured == 0 || LargestOuting == 0) return 0.65;
                double effective = Math.Min(Outings, Measured / (double)LargestOuting);
                double legacy = (Count - Measured) / (double)Count;
                return Math.Min(0.65, Math.Max(0.025, (0.13 + 0.8 * (StdDev ?? 0.5)) / Math.Sqrt(effective) + 0.28 * legacy));
            }
        }
        public string Strength
        {
            get
            {
                if (Count == 0) return "Unknown";
                if (Measured < 4 || Outings < 2 || (ulong)LargestOuting * 4 > (ulong)Measured * 3) return "Limited";
                return Measured >= 12 && Outings >= 4 && LargestOuting <= Measured / 2 &&
                    (ulong)Measured * 4 >= (ulong)Count * 3 && Width <= 0.18 ? "Established" : "Developing";
            }
        }
        public bool Valid
        {
            get
            {
                if (!Recent.Valid(Measured) || !(Estimate >= 0 && Estimate <= 1) || (Count == 0 && Estimate != 0) ||
                    Measured > Count || !(MeasuredMean >= 0 && MeasuredMean <= 1) ||
                    !(M2 >= 0 && M2 <= Measured * 0.251f) || (Measured < 2 && M2 != 0)) return false;
                if (Measured == 0) return Outings == 0 && LargestOuting == 0 && MeasuredMean == 0;
                return Outings > 0 && LargestOuting > 0 && LargestOuting <= Measured &&
                    Outings <= Measured - LargestOuting + 1 && (ulong)Outings * LargestOuting >= Measured;
            }
        }
        public string Reward { get { return Count == 0 ? "UNTRAINED" : Estimate.ToString("0.000"); } }
        public string RecentStrength { get { return Recent.Strength(Count > 0); } }
        public double PolicyUtility
        {
            get
            {
                if (Recent.Samples == 0) return Count == 0 ? -1 : Estimate;
                if (Recent.Samples >= BrainContext.MinimumSamples || Recent.Samples == Count) return Recent.Mean;
                return Estimate + Recent.Samples / (double)BrainContext.MinimumSamples * (Recent.Mean - Estimate);
            }
        }
    }

    internal sealed class BrainSnapshot
    {
        // firmware/src/BrainCodec.cpp, LearningEngine.h, OperatingProfile.h, PerformanceEvaluator.h
        public const int ContextCount = 108, ProfileCount = 3, ActionCount = ContextCount * ProfileCount;
        public const int FormatVersion = 4, AlgorithmId = 1, AlgorithmVersion = 2, LegacyRewardVersion = 1, RewardVersion = 2;
        public const int LegacyContextVersion = 1, ContextVersion = 2, ProfileVersion = 1;
        public const uint CanonicalComposition = 1313270797u, CanonicalConfiguration = 3821574711u;
        private const int HeaderBytes = 36, HistoryBytes = 48, IdentityBytes = 8, LegacyPayloadBytes = HistoryBytes + ActionCount * 8;
        private const int PriorPayloadBytes = LegacyPayloadBytes + IdentityBytes;
        private const int HistoricalPayloadBytes = HistoryBytes + IdentityBytes + ActionCount * 28;
        private const int PayloadBytes = HistoryBytes + IdentityBytes + ActionCount * 48;
        private static int PayloadLength(int format)
        {
            return format == 1 ? LegacyPayloadBytes : format == 2 ? PriorPayloadBytes : format == 3 ? HistoricalPayloadBytes : PayloadBytes;
        }
        public static readonly string[] CounterNames = {
            "Applied learning experiences", "Engine rejections", "Confirmed profile failures", "Explored contexts",
            "Trained context-action pairs", "Exploration recommendations", "Exploitation recommendations",
            "Accepted positive experiences", "Confirmed negative experiences", "Rejected experiences",
            "Successful autonomous transitions", "Completed waddles"
        };

        public BrainIntegrity Integrity;
        public bool HasHeader;
        public string Status;
        public ushort Format, Algorithm, AlgorithmRevision, Reward, Context, Profile, Contexts, Profiles;
        public ulong Generation;
        public uint Checksum, Composition, Configuration;
        public uint[] Counters;
        public BrainAction[] Actions;
        public bool Valid { get { return Integrity == BrainIntegrity.Valid; } }
        public bool CanRestore { get { return Valid && AlgorithmRevision == AlgorithmVersion && Context == ContextVersion &&
            Reward == RewardVersion && Composition == CanonicalComposition && Configuration == CanonicalConfiguration; } }
        public double Coverage { get { return Valid ? Counters[4] / (double)ActionCount : 0; } }
        public string Versions
        {
            get { return String.Format("Format {0} · Algorithm {1} · Outcomes {2} · Reward {3} · Context {4} · Profiles {5}",
                Format, Algorithm, AlgorithmRevision, Reward, Context, Profile) +
                (Configuration == 0 ? "" : " · Composition " + Composition + " · Evaluator " + Configuration); }
        }

        public static BrainSnapshot Read(string path)
        {
            using (var file = File.OpenRead(path))
            using (var input = new BinaryReader(file))
            {
                var result = new BrainSnapshot { Integrity = BrainIntegrity.Corrupt, Status = "Invalid or incomplete WDBR header." };
                byte[] header = input.ReadBytes(HeaderBytes);
                if (header.Length != HeaderBytes || header[0] != 'W' || header[1] != 'D' ||
                    header[2] != 'B' || header[3] != 'R') return result;
                result.HasHeader = true;
                using (var head = new BinaryReader(new MemoryStream(header)))
                {
                    head.ReadUInt32();
                    result.Format = head.ReadUInt16(); result.Algorithm = head.ReadUInt16();
                    result.AlgorithmRevision = head.ReadUInt16(); result.Reward = head.ReadUInt16();
                    result.Context = head.ReadUInt16(); result.Profile = head.ReadUInt16();
                    result.Contexts = head.ReadUInt16(); result.Profiles = head.ReadUInt16();
                    uint length = head.ReadUInt32();
                    result.Generation = head.ReadUInt64();
                    result.Checksum = head.ReadUInt32();
                    if ((result.Format < 1 || result.Format > FormatVersion) || result.Algorithm != AlgorithmId ||
                        !KnownOutcome(result.AlgorithmRevision, result.Reward, result.Context) ||
                        !KnownComposition(result.Reward, result.Context) ||
                        result.Profile != ProfileVersion ||
                        result.Contexts != ContextCount || result.Profiles != ProfileCount ||
                        length != PayloadLength(result.Format))
                    {
                        result.Integrity = BrainIntegrity.Incompatible;
                        result.Status = "Unsupported versions or dimensions. Payload and checksum unverified.";
                        return result;
                    }
                }
                result.Status = "Invalid generation or snapshot length.";
                int payloadLength = PayloadLength(result.Format);
                if (result.Generation == 0 || file.Length != HeaderBytes + payloadLength) return result;
                byte[] payload = input.ReadBytes(payloadLength);
                result.Status = "CRC32 mismatch.";
                if (payload.Length != payloadLength || (Crc(Crc(UInt32.MaxValue, header, 32), payload, payloadLength)
                                                         ^ UInt32.MaxValue) != result.Checksum) return result;

                result.Status = "Learning table or counters are inconsistent.";
                var counters = new uint[CounterNames.Length];
                var actions = new BrainAction[ActionCount];
                using (var data = new BinaryReader(new MemoryStream(payload)))
                {
                    if (result.Format >= 2)
                    {
                        result.Composition = data.ReadUInt32();
                        result.Configuration = data.ReadUInt32();
                    }
                    else if (result.Reward == RewardVersion)
                    {
                        result.Composition = CanonicalComposition;
                        if (result.AlgorithmRevision == AlgorithmVersion) result.Configuration = CanonicalConfiguration;
                    }
                    for (int i = 0; i < counters.Length; ++i) counters[i] = data.ReadUInt32();
                    if (counters[0] != Saturate((ulong)counters[7] + counters[8]) || counters[2] != counters[8] ||
                        counters[2] > counters[0] || counters[1] > counters[9]) return result;
                    ulong total = 0;
                    uint contexts = 0, trained = 0;
                    for (int i = 0; i < ContextCount; ++i)
                    {
                        bool known = false;
                        for (int j = 0; j < ProfileCount; ++j)
                        {
                            float reward = data.ReadSingle();
                            uint count = data.ReadUInt32();
                            float historicalMean = 0, historicalMoment = 0;
                            uint measured = 0, outings = 0, largestOuting = 0;
                            if (result.Format >= 3)
                            {
                                historicalMean = data.ReadSingle(); historicalMoment = data.ReadSingle();
                                measured = data.ReadUInt32(); outings = data.ReadUInt32(); largestOuting = data.ReadUInt32();
                            }
                            var recent = default(RecentEvidence);
                            if (result.Format == FormatVersion)
                            {
                                recent = new RecentEvidence(data.ReadSingle(), data.ReadSingle(), data.ReadSingle(),
                                    data.ReadSingle(), data.ReadUInt16(), data.ReadByte());
                                if (data.ReadByte() != 0) return result;
                            }
                            var action = new BrainAction(reward, count, historicalMean, historicalMoment,
                                measured, outings, largestOuting, recent);
                            if (!action.Valid) return result;
                            actions[i * ProfileCount + j] = action;
                            total += count;
                            if (count > 0) { ++trained; known = true; }
                        }
                        if (known) ++contexts;
                    }
                    if (contexts != counters[3] || trained != counters[4] || Saturate(total) != counters[0]) return result;
                }
                result.Counters = counters;
                result.Actions = actions;
                result.Integrity = BrainIntegrity.Valid;
                result.Status = result.CanRestore ? (result.Format < FormatVersion ?
                    "Compatible · Recent evidence unavailable · CRC32 verified" : "Compatible · CRC32 verified") :
                    result.Format >= 2 ? "Evaluator or outcome incompatible · CRC32 verified · archival export" :
                    "Historical brain · CRC32 verified · archival export";
                return result;
            }
        }

        public static bool KnownOutcome(uint revision, uint? reward, uint context)
        {
            return revision == 1 || (revision == AlgorithmVersion && reward == RewardVersion && context == ContextVersion);
        }

        public static bool KnownComposition(uint? reward, uint context)
        {
            return (reward == LegacyRewardVersion && (context == LegacyContextVersion || context == ContextVersion)) ||
                (reward == RewardVersion && context == ContextVersion);
        }

        private static uint Saturate(ulong value) { return (uint)Math.Min(value, UInt32.MaxValue); }

        internal static uint Crc(uint crc, byte[] bytes, int length)
        {
            for (int i = 0; i < length; ++i)
            {
                crc ^= bytes[i];
                for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xedb88320u : 0);
            }
            return crc;
        }

        public static bool Comparable(BrainSnapshot before, BrainSnapshot after)
        {
            return before != null && after != null && before.Valid && after.Valid &&
                (before.Format == 1 || before.CanRestore) && (after.Format == 1 || after.CanRestore) &&
                before.Algorithm == after.Algorithm && before.AlgorithmRevision == after.AlgorithmRevision &&
                before.Reward == after.Reward && before.Context == after.Context && before.Profile == after.Profile &&
                before.Composition == after.Composition && before.Configuration == after.Configuration;
        }

        internal static byte[] Empty()
        {
            using (var stream = new MemoryStream())
            using (var output = new BinaryWriter(stream))
            {
                output.Write(new[] { (byte)'W', (byte)'D', (byte)'B', (byte)'R' });
                foreach (ushort field in new ushort[] { FormatVersion, AlgorithmId, AlgorithmVersion, RewardVersion,
                                                        ContextVersion, ProfileVersion, ContextCount, ProfileCount })
                    output.Write(field);
                output.Write((uint)PayloadBytes);
                output.Write(1ul);
                output.Write(0u);
                var payload = new byte[PayloadBytes];
                output.Write(CanonicalComposition);
                output.Write(CanonicalConfiguration);
                output.Write(payload, IdentityBytes, payload.Length - IdentityBytes);
                stream.Position = HeaderBytes;
                stream.Read(payload, 0, payload.Length);
                uint crc = Crc(Crc(UInt32.MaxValue, stream.ToArray(), 32), payload, payload.Length) ^ UInt32.MaxValue;
                stream.Position = 32;
                output.Write(crc);
                return stream.ToArray();
            }
        }

        public static string Compare(BrainAction before, BrainAction after)
        {
            if (before.Count == 0 && after.Count > 0) return "Newly trained";
            if (before.Count > 0 && after.Count == 0) return "Training absent in comparison";
            if (after.Count > before.Count) return "More experience";
            if (after.Count < before.Count) return "Less experience";
            return after.Estimate != before.Estimate ? "Estimate changed" : "Unchanged";
        }
    }

    internal struct BrainContext
    {
        public const int MinimumSamples = 3;
        public static readonly string[] Profiles = { "Economy", "Balanced", "Performance" };
        public static readonly string[] Movements = { "Resting", "Warwalking", "Warcycling", "Wardriving" };
        public static readonly string[] RadioLevels = { "Low", "Moderate", "High" };
        public static readonly string[] BatteryLevels = { "Low", "Moderate", "High" };
        public static readonly string[] GpsLevels = { "Poor", "Moderate", "Good" };
        public readonly int Index;
        public BrainContext(int index) { Index = index >= 0 && index < BrainSnapshot.ContextCount ? index : -1; }
        public string Movement { get { return Index < 0 ? null : Movements[Index / 27]; } }
        public string Radio { get { return Index < 0 ? null : RadioLevels[(Index / 9) % 3]; } }
        public string Battery { get { return Index < 0 ? null : BatteryLevels[(Index / 3) % 3]; } }
        public string Gps { get { return Index < 0 ? null : GpsLevels[Index % 3]; } }
        public override string ToString()
        {
            return Index < 0 ? "Unavailable" : String.Format("#{0} · {1} / {2} radio / {3} battery / {4} GPS",
                Index, Movement, Radio, Battery, Gps);
        }

        public static BrainContext Classify(string movement, string radio, double? battery, double? gpsFraction)
        {
            int m = Array.FindIndex(Movements, name => String.Equals(name, movement, StringComparison.OrdinalIgnoreCase));
            int r = Array.FindIndex(RadioLevels, name => String.Equals(name, radio, StringComparison.OrdinalIgnoreCase));
            if (m < 0 || r < 0 || !(battery >= 0 && battery <= 100) || !(gpsFraction >= 0 && gpsFraction <= 1))
                return new BrainContext(-1);
            int b = battery < 25 ? 0 : battery <= 60 ? 1 : 2;
            int g = gpsFraction < 0.50 ? 0 : gpsFraction < 0.80 ? 1 : 2;
            return new BrainContext(m * 27 + r * 9 + b * 3 + g);
        }

        public static BrainPreference Preference(BrainSnapshot brain, int index, bool recent = false)
        {
            var actions = brain.Actions.Skip(index * 3).Take(3).ToArray();
            Func<BrainAction, double> utility = action => recent ? action.PolicyUtility : action.Estimate;
            Func<BrainAction, string> strength = action => recent ? action.RecentStrength : action.Strength;
            Func<BrainAction, double> width = action => recent ? action.Recent.Width : action.Width;
            var supported = Enumerable.Range(0, 3).Where(i => actions[i].Count >= MinimumSamples)
                .OrderByDescending(i => utility(actions[i])).ThenBy(i => i == 1 ? -1 : i).ToArray();
            if (actions.All(action => action.Count == 0)) return new BrainPreference("UNTRAINED", -1, null);
            if (supported.Length < 3 || actions.Any(action => strength(action) == "Limited" || strength(action) == "Unknown"))
                return new BrainPreference("Limited evidence", -1, 0.25);
            int top = supported[0];
            var lead = actions[top];
            if (actions.All(action => strength(action) == "Established") &&
                supported.Skip(1).All(i => utility(lead) - width(lead) > utility(actions[i]) + width(actions[i])))
                return new BrainPreference(Profiles[top] + " established lead", top, 0.85);
            return new BrainPreference("Developing evidence", -1, 0.55);
        }
    }

    internal struct BrainPreference
    {
        public readonly string Label;
        public readonly int Profile;
        public readonly double? Evidence;
        public BrainPreference(string label, int profile, double? evidence) { Label = label; Profile = profile; Evidence = evidence; }
    }
}
