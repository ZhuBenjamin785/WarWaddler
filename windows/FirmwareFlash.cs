using System;
using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;
using System.Threading.Tasks;

namespace SignalRoute
{
    public static class FirmwareImage
    {
        public const string FileName = "WarWaddler-CardputerADV-usb.bin";
        public const string AppFileName = "WarWaddler-CardputerADV-app.bin";
        private const int FlashSize = 8 * 1024 * 1024;
        private const int PartitionTable = 0x8000;
        private const int SettingsStart = 0x9000;
        public const int OtaDataOffset = 0xe000;
        private const int AppOffset = 0x10000;
        private const ushort Esp32S3 = 9;

        public static string Find(string folder)
        {
            string bundled = Path.Combine(folder, "firmware", FileName);
            if (File.Exists(bundled)) return bundled;
            string adjacent = Path.Combine(folder, FileName);
            return File.Exists(adjacent) ? adjacent : null;
        }

        public static void ValidatePair(string usbPath, string appPath)
        {
            using (var usb = File.OpenRead(usbPath))
            using (var app = File.OpenRead(appPath))
            using (var reader = new BinaryReader(app))
            {
                Validate(usb);
                if (usb.Length - AppOffset != app.Length) throw Invalid();
                CheckEspImage(reader, 0, app.Length);
                app.Position = 0;
                usb.Position = AppOffset;
                int value;
                while ((value = app.ReadByte()) != -1)
                    if (value != usb.ReadByte()) throw Invalid();
            }
        }

        public static void Validate(Stream image)
        {
            if (image.Length <= AppOffset || image.Length > FlashSize) throw Invalid();
            using (var reader = new BinaryReader(image, System.Text.Encoding.UTF8, true))
            {
                CheckEspImage(reader, 0, PartitionTable);
                long appLimit = 0;
                bool expectedSettings = false;
                for (int offset = PartitionTable; offset < PartitionTable + 0xc00; offset += 32)
                {
                    image.Position = offset;
                    ushort marker = reader.ReadUInt16();
                    if (marker == 0xebeb && appLimit > 0 && expectedSettings)
                    {
                        using (var md5 = MD5.Create())
                            CheckDigest(reader, md5, PartitionTable, offset, offset + 16);
                        CheckEspImage(reader, AppOffset, appLimit);
                        return;
                    }
                    if (marker != 0x50aa) break;
                    int type = reader.ReadByte(), subtype = reader.ReadByte();
                    uint start = reader.ReadUInt32();
                    uint size = reader.ReadUInt32();
                    if (type == 1 && subtype == 2 && start == SettingsStart && size == OtaDataOffset - SettingsStart)
                        expectedSettings = true;
                    if (type != 0 || start != AppOffset) continue;
                    if (size == 0 || size > FlashSize - AppOffset) throw Invalid();
                    appLimit = Math.Min(image.Length, AppOffset + (long)size);
                }
            }
            throw Invalid();
        }

        public static void CopyUpdateSections(Stream image, Stream boot, Stream apps)
        {
            Validate(image);
            // Write the bootloader and partition table, then OTA data and the app. Keep the intervening NVS sectors.
            image.Position = 0;
            byte[] prefix = new byte[SettingsStart];
            int read = 0;
            while (read < prefix.Length)
            {
                int count = image.Read(prefix, read, prefix.Length - read);
                if (count == 0) throw Invalid();
                read += count;
            }
            boot.Write(prefix, 0, prefix.Length);
            image.Position = OtaDataOffset;
            image.CopyTo(apps);
        }

        private static void CheckEspImage(BinaryReader reader, int offset, long limit)
        {
            Stream image = reader.BaseStream;
            image.Position = offset;
            if (offset + 24 > limit || reader.ReadByte() != 0xe9) throw Invalid();
            int segments = reader.ReadByte();
            if (segments < 1 || segments > 16) throw Invalid();
            image.Position = offset + 12;
            if (reader.ReadUInt16() != Esp32S3) throw Invalid();
            image.Position = offset + 23;
            int digestFlag = reader.ReadByte();
            if (digestFlag > 1) throw Invalid();

            int checksum = 0xef;
            for (int i = 0; i < segments; ++i)
            {
                if (image.Position + 8 > limit) throw Invalid();
                reader.ReadUInt32();
                uint size = reader.ReadUInt32();
                if (size > limit - image.Position) throw Invalid();
                foreach (byte value in reader.ReadBytes((int)size)) checksum ^= value;
            }
            long paddedEnd = (image.Position + 16) & ~15L;
            if (paddedEnd > limit) throw Invalid();
            image.Position = paddedEnd - 1;
            if (reader.ReadByte() != checksum) throw Invalid();

            if (digestFlag == 1)
            {
                if (paddedEnd + 32 > limit) throw Invalid();
                using (var sha = SHA256.Create())
                    CheckDigest(reader, sha, offset, paddedEnd, paddedEnd);
            }
        }

        private static void CheckDigest(BinaryReader reader, HashAlgorithm hash, int start, long end, long digestOffset)
        {
            reader.BaseStream.Position = start;
            byte[] actual = hash.ComputeHash(reader.ReadBytes((int)(end - start)));
            reader.BaseStream.Position = digestOffset;
            foreach (byte value in actual)
                if (reader.ReadByte() != value) throw Invalid();
        }

        private static InvalidDataException Invalid()
        {
            return new InvalidDataException("The image is incomplete, damaged, or uses a different flash layout. Choose the Cardputer ADV USB .bin.");
        }
    }

    internal sealed class EspTool
    {
        private readonly string executable;
        public readonly string Description;

        private EspTool(string executable)
        {
            this.executable = executable;
            Description = executable;
        }

        public static EspTool Discover(string folder)
        {
            string bundled = Path.Combine(folder, "tools", "esptool", "esptool.exe");
            if (File.Exists(bundled)) return FromExecutable(bundled);
            string adjacent = Path.Combine(folder, "esptool.exe");
            return File.Exists(adjacent) ? FromExecutable(adjacent) : null;
        }

        public static EspTool FromExecutable(string path) { return new EspTool(path); }

        public Task<int> CheckPort(string port, Action<string> report)
        {
            return Run(port, "--after no-reset flash-id", 60000, report);
        }

        public async Task<int> WriteImage(string port, string path, Action<string> report)
        {
            string prefix = Path.Combine(Path.GetTempPath(), "WarWaddler-" + Guid.NewGuid().ToString("N"));
            string boot = prefix + "-boot.bin", apps = prefix + "-apps.bin";
            try
            {
                await Task.Run(() =>
                {
                    using (var image = File.OpenRead(path))
                    using (var first = new FileStream(boot, FileMode.CreateNew))
                    using (var second = new FileStream(apps, FileMode.CreateNew))
                        FirmwareImage.CopyUpdateSections(image, first, second);
                }).ConfigureAwait(false);
                const string command = "write-flash --flash-size 8MB --no-compress";
                return await Run(port, command + " 0x0 " + Quote(boot) + " 0x" + FirmwareImage.OtaDataOffset.ToString("x") +
                    " " + Quote(apps), 900000, report).ConfigureAwait(false);
            }
            finally
            {
                RemoveTemporary(boot);
                RemoveTemporary(apps);
            }
        }

        private static void RemoveTemporary(string path)
        {
            try { File.Delete(path); }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }

        private Task<int> Run(string port, string command, int timeout, Action<string> report)
        {
            return Task.Run(() =>
            {
                var start = new ProcessStartInfo
                {
                    FileName = executable,
                    // Use the same ROM loader for the probe and the write. USB can stop replying after a stub starts.
                    Arguments = "--chip esp32s3 --port " + Quote(port) + " --baud 115200 --no-stub " + command,
                    WorkingDirectory = Path.GetDirectoryName(executable),
                    UseShellExecute = false,
                    CreateNoWindow = true,
                    RedirectStandardOutput = true,
                    RedirectStandardError = true,
                    StandardOutputEncoding = System.Text.Encoding.UTF8,
                    StandardErrorEncoding = System.Text.Encoding.UTF8
                };
                start.EnvironmentVariables["PYTHONIOENCODING"] = "utf-8";
                using (var process = new Process { StartInfo = start })
                {
                    DataReceivedEventHandler output = (sender, args) =>
                    {
                        if (!String.IsNullOrWhiteSpace(args.Data)) report(args.Data);
                    };
                    process.OutputDataReceived += output;
                    process.ErrorDataReceived += output;
                    process.Start();
                    process.BeginOutputReadLine();
                    process.BeginErrorReadLine();
                    if (!process.WaitForExit(timeout))
                    {
                        try { process.Kill(); }
                        catch (InvalidOperationException) { }
                        throw new TimeoutException("esptool timed out. Re-enter download mode and try again.");
                    }
                    process.WaitForExit();
                    return process.ExitCode;
                }
            });
        }

        // The caller supplies COM names and absolute file paths, which cannot contain quotes.
        private static string Quote(string value) { return "\"" + value + "\""; }
    }
}
