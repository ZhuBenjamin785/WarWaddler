using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Threading;

namespace SignalRoute
{
    internal static class CardputerImportTests
    {
        private const string Name = "R0000001.CSV";
        private static readonly byte[] Recording = Enumerable.Range(0, 640).Select(i => (byte)(i % 251)).ToArray();

        internal static void Run(string sandbox, Action<bool, string> check)
        {
            string folder = Path.Combine(sandbox, "usb-recovery");
            var delayed = new DeviceStream(new[] { 7, 0, 0, 40, 12 });
            int connections = 0;
            int count = CardputerImport.ImportCore(import =>
            {
                ++connections;
                return import(new CardputerImport(delayed, CancellationToken.None));
            }, folder, false, path => { }, status => { }, CancellationToken.None);
            check(count == 1 && connections == 1 && delayed.Pings == 5 && delayed.Commits == 0 &&
                  File.ReadAllBytes(Path.Combine(folder, Name)).SequenceEqual(Recording),
                  "USB wakeup recovers a stalled list, open header, chunk header, payload and checksum in one connection");

            folder = Path.Combine(sandbox, "usb-header-fragment");
            var fragmented = new DeviceStream(new[] { -1, -1, 3 });
            count = CardputerImport.ImportCore(import => import(new CardputerImport(fragmented, CancellationToken.None)),
                folder, false, path => { }, status => { }, CancellationToken.None);
            check(count == 1 && fragmented.Pings == 1 && File.ReadAllBytes(Path.Combine(folder, Name)).SequenceEqual(Recording),
                "USB wakeup preserves a partially received chunk header");

            folder = Path.Combine(sandbox, "usb-reconnect");
            var dropped = new DeviceStream(new[] { -1, -1, 0 }, true);
            var clean = new DeviceStream(new int[0]);
            connections = 0;
            count = CardputerImport.ImportCore(import =>
            {
                var device = (++connections == 1) ? dropped : clean;
                return import(new CardputerImport(device, CancellationToken.None));
            }, folder, true, path => check(File.ReadAllBytes(path).SequenceEqual(Recording),
                "SD cleanup callback sees a verified Windows copy"), status => { }, CancellationToken.None);
            check(count == 1 && connections == 2 && dropped.Pings == 1 && dropped.Commits == 0 &&
                  clean.Commits == 1 && Directory.GetFiles(folder).Length == 1,
                  "USB reconnect recovers a lost frame and cleans the SD only after verified copy");
        }

        private sealed class DeviceStream : Stream
        {
            private readonly Queue<byte> ready = new Queue<byte>();
            private readonly int[] delays;
            private readonly bool discard;
            private byte[] held;
            private int replyNumber, position;
            public int Pings { get; private set; }
            public int Commits { get; private set; }
            public override bool CanRead { get { return true; } }
            public override bool CanWrite { get { return true; } }
            public override bool CanSeek { get { return false; } }
            public override bool CanTimeout { get { return true; } }
            public override int ReadTimeout { get; set; }
            public override long Length { get { throw new NotSupportedException(); } }
            public override long Position { get { throw new NotSupportedException(); } set { throw new NotSupportedException(); } }

            public DeviceStream(int[] delays, bool discard = false)
            {
                this.delays = delays;
                this.discard = discard;
                ReadTimeout = 3500;
            }

            public override int Read(byte[] buffer, int offset, int count)
            {
                if (ready.Count == 0) throw new TimeoutException();
                int received = Math.Min(count, ready.Count);
                for (int i = 0; i < received; ++i) buffer[offset + i] = ready.Dequeue();
                return received;
            }

            public override void Write(byte[] buffer, int offset, int count)
            {
                string command = Encoding.ASCII.GetString(buffer, offset, count).Trim();
                if (command.StartsWith("WW1 HELLO ", StringComparison.Ordinal))
                    QueueText("\nWW1 READY " + command.Substring(10) + "\n");
                else if (command == "WW1 LIST") Send("FILE " + Name + " 640\nEND\n");
                else if (command == "WW1 OPEN " + Name) Send("DATA 640\n");
                else if (command == "WW1 NEXT")
                {
                    if (position == Recording.Length) Send("SHA " + Digest() + "\n");
                    else
                    {
                        int length = Math.Min(512, Recording.Length - position);
                        var header = Encoding.ASCII.GetBytes("CHUNK " + length + "\n");
                        var reply = new byte[header.Length + length];
                        Buffer.BlockCopy(header, 0, reply, 0, header.Length);
                        Buffer.BlockCopy(Recording, position, reply, header.Length, length);
                        position += length;
                        Send(reply);
                    }
                }
                else if (command == "WW1 PING")
                {
                    ++Pings;
                    if (held == null) throw new InvalidDataException("Unexpected wakeup in USB test.");
                    if (!discard) foreach (byte value in held) ready.Enqueue(value);
                    held = null;
                    QueueText("PONG\n");
                }
                else if (command == "WW1 COMMIT " + Name + " " + Digest())
                {
                    ++Commits;
                    QueueText("REMOVED\n");
                }
                else throw new InvalidDataException("Unexpected command in USB test.");
            }

            private static string Digest()
            {
                using (var hash = SHA256.Create())
                    return BitConverter.ToString(hash.ComputeHash(Recording)).Replace("-", "").ToLowerInvariant();
            }

            private void QueueText(string text)
            {
                foreach (byte value in Encoding.ASCII.GetBytes(text)) ready.Enqueue(value);
            }

            private void Send(string text) { Send(Encoding.ASCII.GetBytes(text)); }

            private void Send(byte[] reply)
            {
                int index = replyNumber++;
                int length = index < delays.Length && delays[index] >= 0 ? delays[index] : reply.Length;
                for (int i = 0; i < length; ++i) ready.Enqueue(reply[i]);
                if (length < reply.Length) held = reply.Skip(length).ToArray();
            }

            public override void Flush() { }
            public override long Seek(long offset, SeekOrigin origin) { throw new NotSupportedException(); }
            public override void SetLength(long value) { throw new NotSupportedException(); }
        }
    }
}
