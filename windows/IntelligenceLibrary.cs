using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text.RegularExpressions;
using System.Threading;
using System.Xml.Linq;

namespace SignalRoute
{
    internal sealed class BrainLibraryEntry
    {
        public string File, OriginalPath, Name, Notes, Group;
        public DateTimeOffset Imported;
        public BrainSnapshot Snapshot;
        public string DisplayName { get { return String.IsNullOrWhiteSpace(Group) ? Name : Group + " / " + Name; } }
        public override string ToString() { return DisplayName; }
    }

    internal sealed class IntelligenceCatalog
    {
        public readonly List<WaddleSession> Sessions = new List<WaddleSession>();
        public readonly List<BrainLibraryEntry> Brains = new List<BrainLibraryEntry>();
        public readonly List<string> Warnings = new List<string>();
        public readonly List<string> ImportWarnings = new List<string>();
        public int Added, Duplicates;
    }

    internal sealed class IntelligenceLibrary
    {
        private static readonly Regex SessionFile = new Regex(@"^([RTELSA])([0-9A-F]{7})(?:-[0-9]+)?\.CSV$",
            RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
        private readonly string root;
        private string Archive { get { return Path.Combine(root, "Originals"); } }

        public IntelligenceLibrary(string root) { this.root = root; }
        public static IntelligenceLibrary Local()
        {
            return new IntelligenceLibrary(UserStorage.Intelligence);
        }

        public IntelligenceCatalog Import(IEnumerable<string> inputs, CancellationToken cancellation, Action<string> progress)
        {
            var result = new IntelligenceCatalog();
            Directory.CreateDirectory(Archive);
            foreach (string source in Discover(inputs, result.ImportWarnings, cancellation))
            {
                cancellation.ThrowIfCancellationRequested();
                progress("Archiving " + Path.GetFileName(source));
                try
                {
                    var spec = Identify(source);
                    if (spec == null) { result.ImportWarnings.Add(Path.GetFileName(source) + " · Unsupported WarWaddler file."); continue; }
                    if (ArchiveFile(source, spec, cancellation)) ++result.Added;
                    else ++result.Duplicates;
                }
                catch (Exception error) { if (!FileError(error)) throw; result.ImportWarnings.Add(Path.GetFileName(source) + " · " + error.Message); }
            }
            progress("Indexing sessions and checking snapshot integrity…");
            ReadCatalog(result, cancellation);
            return result;
        }

        public IntelligenceCatalog Load(CancellationToken cancellation)
        {
            var result = new IntelligenceCatalog();
            ReadCatalog(result, cancellation);
            return result;
        }

        private IEnumerable<string> Discover(IEnumerable<string> inputs, List<string> warnings, CancellationToken cancellation)
        {
            var files = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var visited = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (string input in inputs)
            {
                cancellation.ThrowIfCancellationRequested();
                if (Directory.Exists(input))
                {
                    var pending = new Stack<string>();
                    pending.Push(input);
                    while (pending.Count > 0)
                    {
                        cancellation.ThrowIfCancellationRequested();
                        string directory = pending.Pop();
                        if (!visited.Add(directory) || String.Equals(Archive, directory, StringComparison.OrdinalIgnoreCase)) continue;
                        string[] folders, names;
                        try
                        {
                            names = Directory.GetFiles(directory);
                            folders = Directory.GetDirectories(directory);
                        }
                        catch (Exception error) { if (!FileError(error)) throw; warnings.Add(directory + " · " + error.Message); continue; }
                        foreach (string path in names)
                        {
                            if (NamedCandidate(path) && files.Add(path)) yield return path;
                        }
                        foreach (string folder in folders)
                        {
                            try { if ((File.GetAttributes(folder) & FileAttributes.ReparsePoint) == 0) pending.Push(folder); }
                            catch (Exception error) { if (!FileError(error)) throw; warnings.Add(folder + " · " + error.Message); }
                        }
                    }
                    continue;
                }
                if (files.Add(input)) yield return input;
                Match pattern = SessionFile.Match(Path.GetFileName(input));
                if (!pattern.Success) continue;
                // Exact adjacent 8.3 siblings are the firmware's native naming convention.
                foreach (char prefix in "RTELSA")
                {
                    string adjacent = Path.Combine(Path.GetDirectoryName(input), prefix + pattern.Groups[2].Value + ".CSV");
                    if (File.Exists(adjacent) && files.Add(adjacent)) yield return adjacent;
                }
            }
        }

        private static bool NamedCandidate(string path)
        {
            string name = Path.GetFileName(path);
            string ext = Path.GetExtension(name);
            return ext.Equals(".csv", StringComparison.OrdinalIgnoreCase) ||
                name.Equals("brain.bak", StringComparison.OrdinalIgnoreCase) ||
                name.Equals("brain.tmp", StringComparison.OrdinalIgnoreCase) ||
                ext.Equals(".bin", StringComparison.OrdinalIgnoreCase);
        }

        private static SourceSpec Identify(string path)
        {
            string name = Path.GetFileName(path);
            if (!Path.GetExtension(name).Equals(".csv", StringComparison.OrdinalIgnoreCase))
            {
                if (!NamedCandidate(path) && !String.Equals(Path.GetExtension(name), ".bak", StringComparison.OrdinalIgnoreCase)) return null;
                return new SourceSpec { Kind = IntelligenceKind.Brain };
            }
            using (var reader = File.OpenText(path))
            {
                string header = reader.ReadLine();
                var kind = DiagnosticCsv.Detect(header);
                if (kind == IntelligenceKind.Unknown) return null;
                Match nameMatch = SessionFile.Match(name);
                string session = nameMatch.Success ? "R" + nameMatch.Groups[2].Value.ToUpperInvariant() : null;
                if (kind != IntelligenceKind.R)
                {
                    int column = Array.IndexOf(header.Split(','), "session_id");
                    if (session == null)
                    {
                        string line;
                        while ((line = reader.ReadLine()) != null)
                        {
                            var values = line.Split(',');
                            if (values.Length > column && Regex.IsMatch(values[column], "^R[0-9A-F]{7}$", RegexOptions.IgnoreCase))
                            { session = values[column].ToUpperInvariant(); break; }
                        }
                    }
                    if (session == null) throw new InvalidDataException("Diagnostic session ID missing. Keep the firmware filename or include a valid session_id.");
                    if (nameMatch.Success && !nameMatch.Groups[1].Value.Equals(kind.ToString(), StringComparison.OrdinalIgnoreCase))
                        throw new InvalidDataException("The filename prefix conflicts with the diagnostic header.");
                }
                return new SourceSpec { Kind = kind, Session = session ?? "Legacy" };
            }
        }

        private bool ArchiveFile(string source, SourceSpec spec, CancellationToken cancellation)
        {
            string stage = Path.Combine(root, ".import-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(stage);
            try
            {
                var raw = Path.Combine(stage, "original" + Path.GetExtension(source));
                string hash;
                using (var input = new FileStream(source, FileMode.Open, FileAccess.Read, FileShare.Read))
                using (var output = File.Open(raw, FileMode.CreateNew))
                using (var sha = SHA256.Create())
                {
                    var buffer = new byte[65536];
                    int read;
                    while ((read = input.Read(buffer, 0, buffer.Length)) != 0)
                    {
                        cancellation.ThrowIfCancellationRequested();
                        output.Write(buffer, 0, read);
                        sha.TransformBlock(buffer, 0, read, buffer, 0);
                    }
                    sha.TransformFinalBlock(buffer, 0, 0);
                    hash = BitConverter.ToString(sha.Hash).Replace("-", "").ToLowerInvariant();
                }
                if (spec.Session == "Legacy") spec.Session = "Legacy " + hash.Substring(0, 12);
                string key = spec.Kind + "-" + spec.Session + "-" + hash;
                string destination = Path.Combine(Archive, key);
                if (Directory.Exists(destination)) return false;
                var metadata = new XElement("original",
                    new XAttribute("kind", spec.Kind), new XAttribute("session", spec.Session ?? ""),
                    new XAttribute("file", Path.GetFileName(raw)), new XAttribute("source", Path.GetFullPath(source)),
                    new XAttribute("imported", DateTimeOffset.UtcNow.ToString("o", CultureInfo.InvariantCulture)));
                metadata.Save(Path.Combine(stage, "source.xml"));
                cancellation.ThrowIfCancellationRequested();
                try { Directory.Move(stage, destination); }
                catch (IOException) { if (Directory.Exists(destination)) return false; throw; }
                return true;
            }
            finally
            {
                if (Directory.Exists(stage))
                {
                    File.Delete(Path.Combine(stage, "original" + Path.GetExtension(source)));
                    File.Delete(Path.Combine(stage, "source.xml"));
                    Directory.Delete(stage);
                }
            }
        }

        private void ReadCatalog(IntelligenceCatalog output, CancellationToken cancellation)
        {
            if (!Directory.Exists(Archive)) return;
            var files = new List<ArchiveEntry>();
            foreach (string directory in Directory.EnumerateDirectories(Archive))
            {
                cancellation.ThrowIfCancellationRequested();
                try
                {
                    var meta = XElement.Load(Path.Combine(directory, "source.xml"));
                    IntelligenceKind kind;
                    string filename = (string)meta.Attribute("file");
                    if (String.IsNullOrEmpty(filename) || filename != Path.GetFileName(filename) ||
                        !Enum.TryParse((string)meta.Attribute("kind"), out kind) || kind == IntelligenceKind.Unknown)
                        throw new InvalidDataException("Invalid local archive metadata.");
                    var entry = new ArchiveEntry { Kind = kind, Path = Path.Combine(directory, filename),
                        Original = (string)meta.Attribute("source"), Session = (string)meta.Attribute("session") };
                    if (kind != IntelligenceKind.Brain) { files.Add(entry); continue; }
                    var brain = new BrainLibraryEntry { File = entry.Path, OriginalPath = entry.Original,
                        Name = Path.GetFileName(entry.Original), Imported = (DateTimeOffset)meta.Attribute("imported"),
                        Snapshot = BrainSnapshot.Read(entry.Path), Notes = "" };
                    output.Brains.Add(brain);
                    if (!brain.Snapshot.Valid) output.Warnings.Add(brain.Name + " · " + brain.Snapshot.Status);
                    string info = Path.Combine(directory, "brain.xml");
                    if (File.Exists(info))
                    {
                        var labels = XElement.Load(info);
                        brain.Name = (string)labels.Element("name") ?? brain.Name;
                        brain.Notes = (string)labels.Element("notes") ?? "";
                        brain.Group = (string)labels.Element("group") ?? "";
                    }
                }
                catch (Exception error)
                { if (!FileError(error) && !(error is FormatException) && !(error is System.Xml.XmlException)) throw; output.Warnings.Add(Path.GetFileName(directory) + " · " + error.Message); }
            }

            foreach (var group in files.GroupBy(item => item.Session, StringComparer.OrdinalIgnoreCase).OrderBy(group => group.Key))
            {
                cancellation.ThrowIfCancellationRequested();
                var session = new WaddleSession(group.Key);
                output.Sessions.Add(session);
                var resolved = group.GroupBy(item => item.Kind).Select(log => new
                {
                    Kind = log.Key,
                    Original = SelectLongestPrefix(log.ToArray(), cancellation)
                }).ToArray();
                bool conflicting = resolved.Any(log => log.Original == null);
                if (conflicting) session.Warnings.Add("Different originals share this session ID. Diagnostic relationships are withheld. Originals are preserved in the archive.");
                foreach (var fileGroup in resolved)
                {
                    session.Present.Add(fileGroup.Kind);
                    var entry = fileGroup.Original;
                    if (entry == null || (conflicting && fileGroup.Kind != IntelligenceKind.R)) continue;
                    try
                    {
                        if (entry.Kind != IntelligenceKind.R) DiagnosticCsv.Read(entry.Path, entry.Kind, session, cancellation);
                        else
                        {
                            using (var reader = File.OpenText(entry.Path))
                                session.Survey = Survey.Load(reader, cancellation);
                            session.ObservationFile = entry.Path;
                            session.StartUtc = session.Survey.StartUtc;
                            session.Observations = session.Survey.Samples.Sum(sample => sample.ObservationCount);
                            if (session.Survey.IgnoredRows > 0 || session.Survey.InvalidGpsRows > 0)
                                session.Warnings.Add("R · " + session.Survey.IgnoredRows + " malformed rows and " +
                                    session.Survey.InvalidGpsRows + " invalid GPS readings.");
                        }
                    }
                    catch (Exception error) { if (!FileError(error)) throw; session.Warnings.Add(entry.Kind + " · " + error.Message); }
                }
                session.Index();
                if (session.Survey == null) session.Warnings.Add("Observation CSV unavailable. Route and discovery totals may be missing.");
                if (session.Present.Count > 1 && !session.Duration.HasValue)
                    session.Warnings.Add("No session-end event. The latest timestamp is a duration lower bound.");
                output.Warnings.AddRange(session.Warnings.Select(warning => session.Id + " · " + warning));
            }
            output.Brains.Sort((first, second) => second.Imported.CompareTo(first.Imported));
        }

        private static ArchiveEntry SelectLongestPrefix(ArchiveEntry[] copies, CancellationToken cancellation)
        {
            if (copies.Length == 1) return copies[0];
            try
            {
                var sorted = copies.OrderByDescending(copy => new FileInfo(copy.Path).Length).ToArray();
                var candidate = sorted[0];
                using (var full = File.OpenRead(candidate.Path))
                {
                    var first = new byte[32768];
                    var second = new byte[32768];
                    foreach (var copy in sorted.Skip(1))
                    {
                        full.Position = 0;
                        using (var partial = File.OpenRead(copy.Path))
                        {
                            using (var readFull = new BinaryReader(full, System.Text.Encoding.UTF8, true))
                            using (var readPartial = new BinaryReader(partial))
                            {
                                while (partial.Position < partial.Length)
                                {
                                    cancellation.ThrowIfCancellationRequested();
                                    int count = (int)Math.Min(first.Length, partial.Length - partial.Position);
                                    if (readFull.Read(first, 0, count) != count || readPartial.Read(second, 0, count) != count)
                                        return null;
                                    for (int i = 0; i < count; ++i)
                                        if (first[i] != second[i]) return null;
                                }
                            }
                        }
                    }
                }
                return candidate;
            }
            catch (Exception error) { if (!FileError(error)) throw; return null; }
        }

        public static void Label(BrainLibraryEntry entry, string name, string notes, string group = "")
        {
            name = name.Trim();
            group = group.Trim();
            if (name.Length == 0 || name.Length > 100 || notes.Length > 4000 || group.Length > 60)
                throw new ArgumentException("Use a name of 1–100 characters, a group of at most 60 characters, and notes of at most 4,000 characters.");
            string metadata = Path.Combine(Path.GetDirectoryName(entry.File), "brain.xml");
            string temporary = metadata + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                new XElement("brain", new XElement("name", name), new XElement("notes", notes),
                    new XElement("group", group)).Save(temporary);
                if (File.Exists(metadata)) File.Replace(temporary, metadata, null);
                else File.Move(temporary, metadata);
            }
            finally { if (File.Exists(temporary)) File.Delete(temporary); }
            entry.Name = name; entry.Notes = notes; entry.Group = group;
        }

        public static void ExactCopy(BrainLibraryEntry entry, string destination)
        {
            if (!entry.Snapshot.Valid) throw new InvalidDataException("Choose a compatible verified brain.");
            PreserveCopy(entry.File, destination, entry.Snapshot);
        }

        public static void ExportEmpty(string destination)
        {
            string temporary = destination + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                using (var file = File.Open(temporary, FileMode.CreateNew))
                {
                    byte[] bytes = BrainSnapshot.Empty();
                    file.Write(bytes, 0, bytes.Length);
                }
                if (!BrainSnapshot.Read(temporary).Valid) throw new InvalidDataException("The fresh brain did not pass validation.");
                File.Move(temporary, destination);
            }
            finally { if (File.Exists(temporary)) File.Delete(temporary); }
        }

        private static void PreserveCopy(string source, string destination, BrainSnapshot expected = null)
        {
            if (File.Exists(destination)) throw new IOException("The destination already exists. Choose a new filename.");
            string temporary = destination + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                File.Copy(source, temporary, false);
                if (expected != null)
                {
                    var actual = BrainSnapshot.Read(temporary);
                    if (!BrainSnapshot.Comparable(expected, actual) ||
                        expected.Generation != actual.Generation || expected.Checksum != actual.Checksum)
                        throw new InvalidDataException("The source snapshot is invalid or has changed. Reopen the library before exporting it.");
                }
                File.Move(temporary, destination);
            }
            finally { if (File.Exists(temporary)) File.Delete(temporary); }
        }

        public string PrepareRestore(BrainLibraryEntry entry, string folder, Func<string, bool> confirm)
        {
            var snapshot = BrainSnapshot.Read(entry.File);
            if (!snapshot.CanRestore) throw new InvalidDataException("This firmware requires a verified brain with the supported scoring composition, evaluator configuration, and outcome semantics.");
            if (!BrainSnapshot.Comparable(entry.Snapshot, snapshot) ||
                snapshot.Generation != entry.Snapshot.Generation || snapshot.Checksum != entry.Snapshot.Checksum)
                throw new InvalidDataException("The source snapshot is invalid or has changed. Reopen the library before preparing a restore.");
            var brainFolder = Path.Combine(folder, "WaddleBrain");
            if (!Directory.Exists(folder)) throw new DirectoryNotFoundException("Choose the microSD root or a staging folder.");
            string pending = Path.Combine(brainFolder, "Import.bin");
            if (File.Exists(pending)) throw new IOException("Import.bin already exists. Archive or move it before staging a replacement.");
            var recoverable = new[] { "brain.bin", "brain.tmp", "brain.bak" }.Select(name => Path.Combine(brainFolder, name))
                .Where(File.Exists).ToArray();
            string summary = entry.Name + Environment.NewLine + snapshot.Versions + Environment.NewLine +
                "Generation " + snapshot.Generation + " · " + snapshot.Counters[0] + " experiences · " + snapshot.Coverage.ToString("P1") +
                " coverage" + Environment.NewLine + Environment.NewLine +
                (recoverable.Length > 0 ? "Existing primary, recovery, and backup files found here will be copied to the Windows library first." :
                    "No active brain.bin was found here. The firmware will preserve its available current brain when you confirm on the device.") +
                Environment.NewLine + "Stage Import.bin for manual confirmation on the Cardputer?";
            if (!confirm(summary)) return null;
            if (recoverable.Length > 0)
            {
                string backup = Path.Combine(root, "Restore backups", Guid.NewGuid().ToString("N"));
                Directory.CreateDirectory(backup);
                foreach (string path in recoverable) PreserveCopy(path, Path.Combine(backup, Path.GetFileName(path)));
            }
            Directory.CreateDirectory(brainFolder);
            ExactCopy(entry, pending);
            return pending;
        }

        internal static bool FileError(Exception error)
        { return error is IOException || error is InvalidDataException || error is UnauthorizedAccessException || error is System.Security.SecurityException; }

        private sealed class SourceSpec { public IntelligenceKind Kind; public string Session; }
        private sealed class ArchiveEntry { public IntelligenceKind Kind; public string Path, Original, Session; }
    }
}
