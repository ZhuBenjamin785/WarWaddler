using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;

namespace SignalRoute
{
    internal sealed class DuckProfile
    {
        internal const int Size = 172;
        private static readonly DateTime Epoch = new DateTime(1970, 1, 1, 0, 0, 0, DateTimeKind.Utc);
        internal static readonly string[] Moods = {
            "Content", "Happy", "Excited", "Curious", "Confident", "Confused", "Focused", "Proud", "Hungry",
            "Very hungry", "Sleepy", "Sleeping", "Bored", "Tired", "Overwhelmed", "Worried", "Relieved",
            "Adventurous", "Grateful"
        };
        internal static readonly string[] Badges = {
            "First Waddle", "Little Explorer", "Trail Duck", "Adventurer", "Expedition Duck", "Marathon Waddler",
            "Ten Outings", "Fifty Outings", "Ten Survey Hours", "Hundred Survey Hours", "First Lesson",
            "Hundred Lessons", "Established Preference", "Autonomous Outing", "First Meal", "Twenty-Five Meals"
        };
        internal readonly ulong Id, Powered, Survey, Distance, Walking, Cycling, Driving, Resting, LastOutingPowered, LongestDistance;
        internal readonly uint Generation, Adoption, LastOuting, Longest, Completed, Meaningful, Interrupted, Fed, Learned,
            Terminal, Probes, Transitions, Milestones, Captured;
        internal readonly int Food;
        internal readonly string Name, Mood;

        private DuckProfile(byte[] bytes)
        {
            using (var input = new BinaryReader(new MemoryStream(bytes, false)))
            {
                input.BaseStream.Position = 8;
                Generation = input.ReadUInt32();
                input.ReadUInt32();
                Id = input.ReadUInt64(); Powered = input.ReadUInt64(); Survey = input.ReadUInt64(); Distance = input.ReadUInt64();
                Walking = input.ReadUInt64(); Cycling = input.ReadUInt64(); Driving = input.ReadUInt64(); Resting = input.ReadUInt64();
                LastOutingPowered = input.ReadUInt64(); LongestDistance = input.ReadUInt64();
                Adoption = input.ReadUInt32(); LastOuting = input.ReadUInt32(); Longest = input.ReadUInt32();
                Completed = input.ReadUInt32(); Meaningful = input.ReadUInt32(); Interrupted = input.ReadUInt32(); Fed = input.ReadUInt32();
                Learned = input.ReadUInt32(); Terminal = input.ReadUInt32(); Probes = input.ReadUInt32(); Transitions = input.ReadUInt32();
                Milestones = input.ReadUInt32(); Captured = input.ReadUInt32(); Food = input.ReadInt32();
                int mood = input.ReadByte(), options = input.ReadByte(), badge = input.ReadByte(), length = input.ReadByte();
                var name = input.ReadBytes(14);
                var remaining = Distance;
                foreach (ulong category in new[] { Walking, Cycling, Driving, Resting })
                {
                    if (category > remaining) throw Invalid();
                    remaining -= category;
                }
                if (Generation == 0 || Id == 0 || mood >= Moods.Length || options > 7 ||
                    Milestones >= (1u << Badges.Length) ||
                    (badge != Badges.Length && (badge > Badges.Length || (Milestones & (1u << badge)) == 0)) ||
                    Meaningful > Completed || LastOutingPowered > Powered || LongestDistance > Distance || Longest > Survey ||
                    !DateValid(Adoption) || !DateValid(LastOuting) || !DateValid(Captured) || (LastOuting != 0 && Meaningful == 0) ||
                    length > 14 || input.ReadUInt16() != 0) throw Invalid();
                for (int i = 0; i < name.Length; ++i)
                    if (i < length ? !NameCharacter((char)name[i]) : name[i] != 0) throw Invalid();
                Name = length == 0 ? "Duck" : Encoding.ASCII.GetString(name, 0, length);
                Mood = Moods[mood];
            }
        }

        internal IEnumerable<string> Achievements
        {
            get { return Badges.Where((name, index) => (Milestones & (1u << index)) != 0); }
        }
        internal string Label { get { return Name + "  (" + Id.ToString("X16").Substring(8) + ")"; } }
        internal static string Utc(uint seconds)
        { return seconds == 0 ? "Unavailable" : Epoch.AddSeconds(seconds).ToString("yyyy-MM-dd HH:mm 'UTC'", CultureInfo.InvariantCulture); }
        internal static string Age(uint since, uint captured)
        { return since == 0 || captured < since ? "Unavailable" : ((captured - since) / 86400).ToString("N0") + " days"; }
        private static bool DateValid(uint date) { return date == 0 || (date >= 1577836800u && date <= 4102444799u); }
        private static bool NameCharacter(char c)
        { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || " -'.".Contains(c); }

        private static InvalidDataException Invalid() { return new InvalidDataException("The duck snapshot is invalid or unsupported."); }

        private static byte[] ReadBytes(string path)
        {
            using (var input = new BinaryReader(File.OpenRead(path)))
            {
                var bytes = input.ReadBytes(Size + 1);
                if (bytes.Length != Size) throw Invalid();
                return bytes;
            }
        }

        internal static DuckProfile Parse(byte[] bytes)
        {
            if (bytes.Length != Size || Encoding.ASCII.GetString(bytes, 0, 4) != "WWLF" ||
                bytes[4] != 1 || bytes[5] != 0 || bytes[6] != Size || bytes[7] != 0) throw Invalid();
            uint crc = UInt32.MaxValue;
            for (int i = 0; i < Size; ++i)
            {
                if (i >= 12 && i < 16) continue;
                crc ^= bytes[i];
                for (int j = 0; j < 8; ++j) crc = (crc >> 1) ^ ((crc & 1) == 0 ? 0u : 0xedb88320u);
            }
            if (~crc != BitConverter.ToUInt32(bytes, 12)) throw Invalid();
            return new DuckProfile(bytes);
        }

        internal static string Library { get { return Path.Combine(UserStorage.Root, "Duck Profiles"); } }

        internal static DuckProfile Import(string path)
        {
            var bytes = ReadBytes(path);
            var profile = Parse(bytes);
            Directory.CreateDirectory(Library);
            var destination = Path.Combine(Library, profile.Id.ToString("X16") + "-" + profile.Generation.ToString("D10") + ".wdl");
            var temporary = Path.Combine(Library, Guid.NewGuid().ToString("N") + ".tmp");
            try
            {
                File.WriteAllBytes(temporary, bytes);
                try { File.Move(temporary, destination); }
                catch (IOException)
                {
                    if (!File.Exists(destination)) throw;
                    if (!ReadBytes(destination).SequenceEqual(bytes))
                        throw new InvalidDataException("This duck already has a different snapshot with the same revision.");
                }
            }
            finally { if (File.Exists(temporary)) File.Delete(temporary); }
            return profile;
        }

        internal static DuckProfile[] Saved()
        {
            if (!Directory.Exists(Library)) return new DuckProfile[0];
            var pets = new Dictionary<ulong, DuckProfile>();
            foreach (string file in Directory.EnumerateFiles(Library, "*.wdl"))
                try
                {
                    var profile = Parse(ReadBytes(file));
                    DuckProfile previous;
                    if (!pets.TryGetValue(profile.Id, out previous) || previous.Generation < profile.Generation)
                        pets[profile.Id] = profile;
                }
                catch (Exception error)
                {
                    if (!(error is InvalidDataException) && !UserStorage.IsFileError(error)) throw;
                }
            return pets.Values.OrderBy(pet => pet.Name, StringComparer.CurrentCultureIgnoreCase).ThenBy(pet => pet.Id).ToArray();
        }
    }
}
