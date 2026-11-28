using System;
using System.IO;
using System.Linq;

namespace SignalRoute
{
    internal enum BrainIntegrity { Valid, Corrupt, Incompatible }

    internal struct BrainAction
    {
        public readonly float Estimate;
        public readonly uint Count;
        public BrainAction(float estimate, uint count) { Estimate = estimate; Count = count; }
        public string Reward { get { return Count == 0 ? "UNTRAINED" : Estimate.ToString("0.000"); } }
    }

    internal sealed class BrainSnapshot
    {
        // firmware/src/BrainCodec.cpp, LearningEngine.h, OperatingProfile.h, PerformanceEvaluator.h
        public const int ContextCount = 108, ProfileCount = 3, ActionCount = ContextCount * ProfileCount;
        public const int FormatVersion = 1, AlgorithmId = 1, AlgorithmVersion = 1, RewardVersion = 1;
        public const int ContextVersion = 1, ProfileVersion = 1;
        private const int HeaderBytes = 36, HistoryBytes = 48, PayloadBytes = HistoryBytes + ActionCount * 8;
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
        public uint Checksum;
        public uint[] Counters;
        public BrainAction[] Actions;
        public bool Valid { get { return Integrity == BrainIntegrity.Valid; } }
        public double Coverage { get { return Valid ? Counters[4] / (double)ActionCount : 0; } }
        public string Versions
        {
            get { return String.Format("Format {0} · Algorithm {1}/{2} · Reward {3} · Context {4} · Profiles {5}",
                Format, Algorithm, AlgorithmRevision, Reward, Context, Profile); }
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
                    if (result.Format != FormatVersion || result.Algorithm != AlgorithmId ||
                        result.AlgorithmRevision != AlgorithmVersion || result.Reward != RewardVersion ||
                        result.Context != ContextVersion || result.Profile != ProfileVersion ||
                        result.Contexts != ContextCount || result.Profiles != ProfileCount || length != PayloadBytes)
                    {
                        result.Integrity = BrainIntegrity.Incompatible;
                        result.Status = "Unsupported versions or dimensions. Payload and checksum unverified.";
                        return result;
                    }
                }
                result.Status = "Invalid generation or snapshot length.";
                if (result.Generation == 0 || file.Length != HeaderBytes + PayloadBytes) return result;
                byte[] payload = input.ReadBytes(PayloadBytes);
                result.Status = "CRC32 mismatch.";
                if (payload.Length != PayloadBytes || (Crc(Crc(UInt32.MaxValue, header, 32), payload, PayloadBytes)
                                                         ^ UInt32.MaxValue) != result.Checksum) return result;

                result.Status = "Learning table or counters are inconsistent.";
                var counters = new uint[CounterNames.Length];
                var actions = new BrainAction[ActionCount];
                using (var data = new BinaryReader(new MemoryStream(payload)))
                {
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
                            if (!(reward >= 0 && reward <= 1) || (count == 0 && reward != 0)) return result;
                            actions[i * ProfileCount + j] = new BrainAction(reward, count);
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
                result.Status = "Compatible · CRC32 verified";
                return result;
            }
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
            return before != null && after != null && before.Valid && after.Valid && before.Versions == after.Versions;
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
                output.Write(payload);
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
        // This display threshold is also the autonomous controller's default minimum gain.
        private const double SmallRewardGap = 0.05;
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

        public static BrainPreference Preference(BrainSnapshot brain, int index)
        {
            var actions = brain.Actions.Skip(index * 3).Take(3).ToArray();
            var supported = Enumerable.Range(0, 3).Where(i => actions[i].Count >= MinimumSamples)
                .OrderByDescending(i => actions[i].Estimate).ThenBy(i => i == 1 ? -1 : i).ToArray();
            if (actions.All(action => action.Count == 0)) return new BrainPreference("UNTRAINED", -1, null);
            if (supported.Length < 3) return new BrainPreference("Insufficient evidence", -1, null);
            int top = supported[0];
            double gap = (double)actions[top].Estimate - actions[supported[1]].Estimate;
            double evidence = Math.Min(1, actions.Min(action => action.Count) / 20.0) * Math.Min(1, gap / 0.15);
            if (gap <= SmallRewardGap) return new BrainPreference("Similar estimates", -1, evidence);
            return new BrainPreference(Profiles[top] + " leads", top, evidence);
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
