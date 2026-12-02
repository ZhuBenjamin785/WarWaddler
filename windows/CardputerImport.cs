using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.IO.Ports;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;

namespace SignalRoute
{
    internal sealed class CardputerLinkException : IOException
    {
        public CardputerLinkException(string message, Exception cause = null) : base(message, cause) { }
    }

    internal sealed class CardputerImport
    {
        private const int ChunkSize = 1024;
        private const int ChunkStallTimeoutMs = 500;
        private static readonly Regex RecordingName = new Regex(@"\AR[0-9A-F]{7}\.CSV\z", RegexOptions.IgnoreCase);
        private static readonly Regex Digest = new Regex(@"\A[0-9a-f]{64}\z");
        private readonly Stream connection;
        private readonly CancellationToken cancellation;
        private readonly byte[] inbound = new byte[ChunkSize];
        private int offset, available;
        private int responseTimeout;
        private bool awaitingFrame, wakeupSent;
        private string phase = "connecting to the Cardputer";

        public static string RecordingsFolder
        {
            get { return UserStorage.Recordings; }
        }

        internal CardputerImport(Stream connection, CancellationToken cancellation)
        {
            this.connection = connection;
            this.cancellation = cancellation;
        }

        public static int Import(string port, bool clearCard, Action<string> saved, Action<string> status,
                                 CancellationToken cancellation)
        {
            return ImportCore(operation => WithPort(port, cancellation, operation), RecordingsFolder,
                              clearCard, saved, status, cancellation);
        }

        internal static int ImportCore(Func<Func<CardputerImport, int>, int> withPort, string folder,
                                       bool clearCard, Action<string> saved, Action<string> status,
                                       CancellationToken cancellation)
        {
            var finished = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var savedPaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            Action<string> reportSaved = path => { if (savedPaths.Add(path)) saved(path); };
            Retry(() => withPort(importer => importer.ImportAttempt(folder, clearCard, finished, reportSaved, status)),
                  status, cancellation);
            return savedPaths.Count;
        }

        public static int CountOnDevice(string port, Action<string> status, CancellationToken cancellation)
        {
            return Retry(() => WithPort(port, cancellation, importer => importer.ListRecordings().Count), status, cancellation);
        }

        private static int Retry(Func<int> attempt, Action<string> status, CancellationToken cancellation)
        {
            for (int number = 1; ; ++number)
            {
                cancellation.ThrowIfCancellationRequested();
                try { return attempt(); }
                catch (CardputerLinkException error)
                {
                    if (number >= 3) throw;
                    status(error.Message + " Reconnecting (" + (number + 1) + " of 3)…");
                    cancellation.WaitHandle.WaitOne(200);
                }
            }
        }

        private static int WithPort(string port, CancellationToken cancellation, Func<CardputerImport, int> operation)
        {
            using (var serial = new SerialPort(port, 115200))
            {
                serial.ReadTimeout = 3500;
                serial.WriteTimeout = 3000;
                try
                {
                    serial.Open();
                    cancellation.WaitHandle.WaitOne(100);
                    cancellation.ThrowIfCancellationRequested();
                    serial.DiscardInBuffer();
                }
                catch (IOException error)
                {
                    throw new CardputerLinkException("Could not open " + port + ".", error);
                }
                return operation(new CardputerImport(serial.BaseStream, cancellation));
            }
        }

        private int ImportAttempt(string folder, bool clearCard, HashSet<string> finished,
                                  Action<string> saved, Action<string> status)
        {
            var files = ListRecordings().FindAll(file => !finished.Contains(file.Key));
            if (files.Count == 0) return 0;
            Directory.CreateDirectory(folder);
            for (int i = 0; i < files.Count; ++i)
            {
                cancellation.ThrowIfCancellationRequested();
                var entry = files[i];
                status("Importing " + entry.Key + " (" + (i + 1) + " of " + files.Count + ")…");
                MoveRecording(folder, entry.Key, entry.Value, clearCard, saved, status);
                finished.Add(entry.Key);
            }
            if (!clearCard) ReleaseReceipt();
            return files.Count;
        }

        private List<KeyValuePair<string, long>> ListRecordings()
        {
            Handshake();

            phase = "reading the SD recording list";
            Command("LIST");
            return ReadTransferReply(ReadRecordingList);
        }

        private List<KeyValuePair<string, long>> ReadRecordingList()
        {
            var files = new List<KeyValuePair<string, long>>();
            var listed = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            for (string line = Reply(); line != "END"; line = Reply())
            {
                string[] fields = line.Split(' ');
                long length;
                if (fields.Length != 3 || fields[0] != "FILE" || !RecordingName.IsMatch(fields[1]) ||
                    !TryLength(fields[2], out length) || !listed.Add(fields[1]))
                    throw new InvalidDataException("The Cardputer sent an invalid recording list.");
                files.Add(new KeyValuePair<string, long>(fields[1], length));
            }

            return files;
        }

        private void MoveRecording(string folder, string name, long expectedLength, bool clearCard,
                                   Action<string> saved, Action<string> status)
        {
            phase = "opening " + name;
            Command("OPEN " + name);
            long length = ReadTransferReply(() => ReadLength("DATA "));
            if (length != expectedLength) throw new IOException("The recording changed on the SD card. Try importing again.");
            string staging = Path.Combine(folder, ".warwaddler-" + Guid.NewGuid().ToString("N") + ".part");
            try
            {
                string expectedHash;
                try
                {
                    using (var hash = SHA256.Create())
                    using (var destination = new FileStream(staging, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                    {
                        var chunk = new byte[ChunkSize];
                        long nextProgress = 32 * 1024;
                        for (long remaining = length; remaining > 0;)
                        {
                            phase = "reading " + name + " at byte " + (length - remaining).ToString(CultureInfo.InvariantCulture);
                            Command("NEXT");
                            int size = ReadTransferReply(() => ReadChunk(chunk, remaining));
                            destination.Write(chunk, 0, size);
                            hash.TransformBlock(chunk, 0, size, null, 0);
                            remaining -= size;
                            long received = length - remaining;
                            if (received >= nextProgress)
                            {
                                status("Receiving " + name + " · " + (100 * received / length) + "%");
                                nextProgress = received + 32 * 1024;
                            }
                        }
                        phase = "verifying " + name;
                        Command("NEXT");
                        string receipt = ReadTransferReply(Reply);
                        hash.TransformFinalBlock(Array.Empty<byte>(), 0, 0);
                        expectedHash = Hex(hash.Hash);
                        if (!receipt.StartsWith("SHA ", StringComparison.Ordinal) ||
                            !Digest.IsMatch(receipt.Substring(4)) || receipt.Substring(4) != expectedHash)
                            throw new InvalidDataException("The recording checksum did not match.");
                        destination.Flush(true);
                    }
                }
                catch (InvalidDataException error)
                {
                    throw new CardputerLinkException("The transfer failed validation while " + phase + ".", error);
                }

                string path = PlaceCopy(folder, name, staging, length, expectedHash);
                using (var copy = File.Open(path, FileMode.Open, FileAccess.Read, FileShare.Read))
                {
                    if (!Matches(copy, length, expectedHash))
                        throw new IOException("The saved Windows copy could not be verified. The recording is still on the SD card.");
                    saved(path);
                    if (!clearCard) return;
                    phase = "confirming SD cleanup for " + name;
                    Command("COMMIT " + name + " " + expectedHash);
                    if (Reply() != "REMOVED")
                        throw new IOException("The recording is saved on Windows. The Cardputer did not confirm removal.");
                }
            }
            finally
            {
                try { File.Delete(staging); }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
            }
        }

        private static string PlaceCopy(string folder, string name, string staging, long length, string expectedHash)
        {
            for (int suffix = 1; ; ++suffix)
            {
                string filename = suffix == 1 ? name : Path.GetFileNameWithoutExtension(name) + "-" + suffix + ".CSV";
                string path = Path.Combine(folder, filename);
                try
                {
                    File.Move(staging, path);
                    return path;
                }
                catch (IOException)
                {
                    if (!File.Exists(path)) throw;
                    using (var existing = File.Open(path, FileMode.Open, FileAccess.Read, FileShare.Read))
                        if (Matches(existing, length, expectedHash)) return path;
                }
            }
        }

        private static bool Matches(Stream file, long length, string expectedHash)
        {
            if (file.Length != length) return false;
            using (var hash = SHA256.Create()) return Hex(hash.ComputeHash(file)) == expectedHash;
        }

        private static string Hex(byte[] bytes) { return BitConverter.ToString(bytes).Replace("-", "").ToLowerInvariant(); }

        private long ReadLength(string prefix)
        {
            string line = Reply();
            long length;
            if (!line.StartsWith(prefix, StringComparison.Ordinal) || !TryLength(line.Substring(prefix.Length), out length))
                throw new InvalidDataException("The Cardputer sent an unexpected transfer response.");
            return length;
        }

        private static bool TryLength(string text, out long length)
        {
            return Int64.TryParse(text, NumberStyles.None, CultureInfo.InvariantCulture, out length) && length <= UInt32.MaxValue;
        }

        private void Handshake()
        {
            phase = "connecting to the Cardputer";
            string nonce = Guid.NewGuid().ToString("N").Substring(0, 16);
            byte[] ready = Encoding.ASCII.GetBytes("\nWW1 READY " + nonce + "\n");
            Write("\nWW1 HELLO " + nonce + "\n");
            // A reconnect can pick up trailing bytes from an interrupted transfer.
            int matched = 0;
            for (int i = 0; i < 65536; ++i)
            {
                Fill();
                byte value = inbound[offset++];
                if (value == ready[matched])
                {
                    if (++matched == ready.Length) return;
                }
                else matched = value == ready[0] ? 1 : 0;
            }
            throw new InvalidDataException("The selected port did not reply as WarWaddler. Boot the updated firmware normally.");
        }

        private void ReleaseReceipt()
        {
            try { Handshake(); }
            catch (CardputerLinkException) { }
            catch (InvalidDataException) { }
        }

        private void Command(string command) { Write("WW1 " + command + "\n"); }

        private void Write(string text)
        {
            cancellation.ThrowIfCancellationRequested();
            byte[] bytes = Encoding.ASCII.GetBytes(text);
            try { connection.Write(bytes, 0, bytes.Length); }
            catch (Exception error)
            {
                if (!(error is TimeoutException || error is IOException || error is InvalidOperationException)) throw;
                throw new CardputerLinkException("USB write failed while " + phase + ".", error);
            }
        }

        private string Reply()
        {
            string line = ReadLine();
            if (line.StartsWith("ERR ", StringComparison.Ordinal)) throw new IOException(line.Substring(4));
            return line;
        }

        private string ReadLine()
        {
            var value = new StringBuilder();
            for (int i = 0; i < 128; ++i)
            {
                Fill();
                int next = inbound[offset++];
                if (next == '\n') return value.ToString();
                if (next == '\r') continue;
                if (next < 32 || next > 126) break;
                value.Append((char)next);
            }
            throw new InvalidDataException("The Cardputer sent an invalid transfer response.");
        }

        private int ReadChunk(byte[] destination, long remaining)
        {
            long length = ReadLength("CHUNK ");
            if (length <= 0 || length > Math.Min(destination.Length, remaining))
                throw new InvalidDataException("The Cardputer sent an invalid data block.");
            for (int written = 0; written < length;)
            {
                Fill();
                int count = Math.Min((int)length - written, available - offset);
                Buffer.BlockCopy(inbound, offset, destination, written, count);
                offset += count;
                written += count;
            }
            return (int)length;
        }

        private T ReadTransferReply<T>(Func<T> read)
        {
            responseTimeout = connection.CanTimeout ? connection.ReadTimeout : Timeout.Infinite;
            awaitingFrame = true;
            wakeupSent = false;
            try
            {
                if (connection.CanTimeout) connection.ReadTimeout = ChunkStallTimeoutMs;
                T result = read();
                awaitingFrame = false;
                if (wakeupSent)
                {
                    string answer = ReadLine();
                    if (answer != "PONG" && answer != "ERR unknown import command")
                        throw new InvalidDataException("The USB recovery reply was out of sequence.");
                }
                return result;
            }
            catch (InvalidDataException error)
            {
                throw new CardputerLinkException("The transfer failed validation while " + phase + ".", error);
            }
            finally
            {
                awaitingFrame = false;
                if (connection.CanTimeout) connection.ReadTimeout = responseTimeout;
            }
        }

        private void Fill()
        {
            cancellation.ThrowIfCancellationRequested();
            if (offset < available) return;
            offset = available = 0;
            for (;;)
            {
                try
                {
                    available = connection.Read(inbound, 0, inbound.Length);
                    break;
                }
                catch (TimeoutException error)
                {
                    if (!awaitingFrame || wakeupSent)
                        throw new CardputerLinkException("No reply while " + phase + ".", error);
                    // Wake the device's USB transmit queue without advancing its read offset.
                    // A stalled reply can begin in the header, the payload, or the final checksum.
                    wakeupSent = true;
                    if (connection.CanTimeout) connection.ReadTimeout = responseTimeout;
                    Command("PING");
                }
                catch (Exception error)
                {
                    if (!(error is IOException || error is InvalidOperationException)) throw;
                    throw new CardputerLinkException("USB connection lost while " + phase + ".", error);
                }
            }
            if (available == 0) throw new CardputerLinkException("USB connection lost while " + phase + ".");
        }
    }
}
