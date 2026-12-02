using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Threading;

namespace SignalRoute
{
    internal enum RadioType { All, Wifi, Bluetooth, Cellular }
    internal enum GpsQuality { Unlocated, Estimated, Verified }

    internal struct Coordinates
    {
        public readonly double Latitude, Longitude;
        public Coordinates(double latitude, double longitude) { Latitude = latitude; Longitude = longitude; }

        public static Coordinates Interpolate(Coordinates a, Coordinates b, double fraction)
        {
            double delta = b.Longitude - a.Longitude;
            if (delta > 180) delta -= 360;
            if (delta < -180) delta += 360;
            double longitude = a.Longitude + delta * fraction;
            if (longitude > 180) longitude -= 360;
            if (longitude < -180) longitude += 360;
            return new Coordinates(a.Latitude + (b.Latitude - a.Latitude) * fraction, longitude);
        }

        public static bool TryParse(string lat, string lon, out Coordinates result)
        {
            double latitude, longitude;
            var culture = CultureInfo.InvariantCulture;
            if (Double.TryParse(lat, NumberStyles.Float, culture, out latitude) && latitude >= -90 && latitude <= 90 &&
                Double.TryParse(lon, NumberStyles.Float, culture, out longitude) && longitude >= -180 && longitude <= 180)
            {
                result = new Coordinates(latitude, longitude);
                return true;
            }
            result = default(Coordinates);
            return false;
        }
    }

    internal sealed class Survey
    {
        public const string LegacyHeader = "elapsed_ms,latitude,longitude,network_id,channel,rssi_dbm";
        public const string Header = LegacyHeader + ",radio";
        public const string QualityHeader = Header + ",gps_quality";
        public const uint DefaultInterpolationSeconds = 15;
        public const uint MaximumRouteGapMs = 20000;
        private const uint MaximumFixAgeMs = 5000;
        internal const string AtlasScanTag = "# atlas_scan_v1=";
        private const string RouteTag = "# route_track=1";
        private const string RouteBreakTag = "# route_break_ms=";
        private const string RouteDistanceTag = "# route_distance_mm=";
        private const string MovementSpeedTag = "# movement_speed_mph=";
        private const string MovementModeTag = "# movement_mode=";
        private const string UtcTag = "# session_start_utc=";
        public readonly List<Sample> Samples = new List<Sample>();
        public readonly List<Sample> MappedSamples = new List<Sample>();
        public readonly List<Sample> RouteSamples = new List<Sample>();
        public readonly Dictionary<string, Network> Networks = new Dictionary<string, Network>(StringComparer.Ordinal);
        private readonly Dictionary<Sample, Sample> signalLocations = new Dictionary<Sample, Sample>();
        private readonly int[] peaks = new int[4];
        private readonly HashSet<uint> routeBreaks = new HashSet<uint>();
        private readonly List<string> movementSummary = new List<string>();
        internal IList<string> MovementSummary { get { return movementSummary.AsReadOnly(); } }
        private bool hasDeviceTrack, useDeviceTrack;
        private ulong? recordedDistanceMm;
        private readonly int[] mappedScansByRadio = new int[4];
        private readonly int[] savedScansByRadio = new int[4];
        private readonly int[] savedMappedByRadio = new int[4];
        private readonly Dictionary<SampleKey, int> documentedScans = new Dictionary<SampleKey, int>();
        private int extraScans;
        public int IgnoredRows;
        public int InvalidGpsRows;
        public long UnlocatedObservations { get; private set; }
        public int ReadingScans { get; private set; }
        public int MappedReadingScans { get; private set; }
        public double MappedRouteMeters { get; private set; }
        public bool HasRecordedDistance { get { return recordedDistanceMm.HasValue; } }
        internal DateTimeOffset? StartUtc;

        public bool ContinuesRoute(Sample previous, Sample following)
        {
            return following.Elapsed > previous.Elapsed && !routeBreaks.Contains(following.Elapsed) &&
                (useDeviceTrack || following.Elapsed - previous.Elapsed <= MaximumRouteGapMs);
        }

        public IEnumerable<Sample> SignalLocations { get { return signalLocations.Values; } }
        public int PeakDetections(RadioType radio) { return peaks[(int)radio]; }
        public int SavedScans(RadioType radio, bool mappedOnly = false)
        {
            if (radio == RadioType.All) return (mappedOnly ? MappedReadingScans : ReadingScans) + extraScans;
            return (mappedOnly ? savedMappedByRadio : savedScansByRadio)[(int)radio];
        }

        internal static Survey LibrarySummary(IEnumerable<Survey> recordings)
        {
            var library = new Survey();
            int recording = 0;
            foreach (var outing in recordings)
            {
                string prefix = (++recording).ToString(CultureInfo.InvariantCulture) + "/";
                foreach (var signal in outing.Networks) library.Networks.Add(prefix + signal.Key, signal.Value);
                library.ReadingScans += outing.ReadingScans;
                library.MappedReadingScans += outing.MappedReadingScans;
                library.UnlocatedObservations += outing.UnlocatedObservations;
                library.extraScans += outing.extraScans;
                for (int radio = 1; radio < library.mappedScansByRadio.Length; ++radio)
                {
                    library.mappedScansByRadio[radio] += outing.mappedScansByRadio[radio];
                    library.savedScansByRadio[radio] += outing.savedScansByRadio[radio];
                    library.savedMappedByRadio[radio] += outing.savedMappedByRadio[radio];
                }
            }
            return library;
        }

        public int MappedScans(RadioType radio)
        {
            return radio == RadioType.All ? MappedReadingScans : mappedScansByRadio[(int)radio];
        }

        public Sample SignalLocation(Network network)
        {
            return network.BestMappedSample == null ? null : signalLocations[network.BestMappedSample];
        }

        public static string RadioName(RadioType radio)
        {
            switch (radio)
            {
                case RadioType.Wifi: return "Wi-Fi";
                case RadioType.Bluetooth: return "Bluetooth LE";
                case RadioType.Cellular: return "Cell tower";
                default: return "All radios";
            }
        }

        public static string QualityName(GpsQuality quality)
        {
            return quality == GpsQuality.Verified ? "GPS verified" :
                   quality == GpsQuality.Estimated ? "GPS estimated" : "Unlocated";
        }

        public static Survey LoadFile(string path)
        {
            using (var reader = File.OpenText(path)) return Load(reader);
        }

        public static Tuple<Survey, string> LoadLatestRecording(string folder)
        {
            var directory = new DirectoryInfo(folder);
            if (!directory.Exists) return null;
            var files = directory.EnumerateFiles("*.csv")
                .Where(file => String.Equals(file.Extension, ".csv", StringComparison.OrdinalIgnoreCase))
                .OrderByDescending(file => file.LastWriteTimeUtc)
                .ThenBy(file => file.Name, StringComparer.OrdinalIgnoreCase);
            foreach (var file in files)
            {
                try
                {
                    var data = LoadFile(file.FullName);
                    if (data.Networks.Count > 0 || data.RouteSamples.Count > 0) return Tuple.Create(data, file.Name);
                }
                catch (Exception error)
                {
                    if (!(error is IOException || error is UnauthorizedAccessException ||
                          error is InvalidDataException)) throw;
                }
            }
            return null;
        }

        public static bool IsRecordingHeader(string line)
        {
            return line == LegacyHeader || line == Header || line == QualityHeader ||
                line == Header + ",gps_age_ms" || line == QualityHeader + ",gps_age_ms";
        }

        public static Survey Load(TextReader reader, CancellationToken cancellation = default(CancellationToken))
        {
            string header = reader.ReadLine();
            bool legacy = header == LegacyHeader;
            bool hasQuality = header == QualityHeader || header == QualityHeader + ",gps_age_ms";
            bool hasAge = header == Header + ",gps_age_ms" || header == QualityHeader + ",gps_age_ms";
            if (!legacy && header != Header && !hasQuality && !hasAge)
                throw new InvalidDataException("Choose a CSV recorded by WarWaddler or Signal Route.");

            var survey = new Survey();
            var samples = new Dictionary<SampleKey, Sample>();
            int columnCount = legacy ? 6 : 7 + (hasQuality ? 1 : 0) + (hasAge ? 1 : 0);
            const NumberStyles integer = NumberStyles.AllowLeadingSign;
            var culture = CultureInfo.InvariantCulture;
            string line;
            bool conflictedUtc = false;
            while ((line = reader.ReadLine()) != null)
            {
                cancellation.ThrowIfCancellationRequested();
                if (String.IsNullOrWhiteSpace(line)) continue;
                if (line.StartsWith(UtcTag, StringComparison.Ordinal))
                {
                    DateTimeOffset time;
                    if (!conflictedUtc && DateTimeOffset.TryParseExact(line.Substring(UtcTag.Length),
                        new[] { "yyyy-MM-dd'T'HH:mm:ss'Z'", "yyyy-MM-dd'T'HH:mm:ss.FFFFFFF'Z'" },
                        culture, DateTimeStyles.AssumeUniversal | DateTimeStyles.AdjustToUniversal, out time))
                    {
                        if (survey.StartUtc.HasValue && survey.StartUtc != time)
                        {
                            survey.StartUtc = null;
                            conflictedUtc = true;
                            ++survey.IgnoredRows;
                        }
                        else survey.StartUtc = time;
                    }
                    else ++survey.IgnoredRows;
                    continue;
                }
                if (line.StartsWith(AtlasScanTag, StringComparison.Ordinal))
                {
                    survey.ReadSavedScan(line.Substring(AtlasScanTag.Length));
                    continue;
                }
                if (line == RouteTag) { survey.hasDeviceTrack = true; continue; }
                if (line.StartsWith(RouteBreakTag, StringComparison.Ordinal))
                {
                    uint routeBreak;
                    if (UInt32.TryParse(line.Substring(RouteBreakTag.Length), NumberStyles.None, culture, out routeBreak))
                        survey.routeBreaks.Add(routeBreak);
                    else ++survey.IgnoredRows;
                    continue;
                }
                if (line.StartsWith(RouteDistanceTag, StringComparison.Ordinal))
                {
                    ulong millimeters;
                    if (UInt64.TryParse(line.Substring(RouteDistanceTag.Length), NumberStyles.None, culture, out millimeters))
                        survey.recordedDistanceMm = millimeters;
                    else ++survey.IgnoredRows;
                    continue;
                }
                if (line.StartsWith(MovementSpeedTag, StringComparison.Ordinal) ||
                    line.StartsWith(MovementModeTag, StringComparison.Ordinal))
                {
                    // One speed summary and five mode summaries are enough for a recording.
                    if (survey.movementSummary.Count < 6 && line.Length <= 79)
                        survey.movementSummary.Add(line);
                    continue;
                }
                var fields = line.Split(',');
                uint elapsed;
                if (fields.Length != columnCount ||
                    !UInt32.TryParse(fields[0], NumberStyles.None, culture, out elapsed))
                {
                    survey.IgnoredRows++;
                    continue;
                }

                string id = fields[3].ToLowerInvariant();
                int channel = 0, rssi = 0;
                bool hasNetwork = id.Length > 0;
                RadioType radio = RadioType.Wifi;
                if (!legacy)
                {
                    switch (fields[6].ToLowerInvariant())
                    {
                        case "wifi": radio = RadioType.Wifi; break;
                        case "ble": radio = RadioType.Bluetooth; break;
                        case "cell": radio = RadioType.Cellular; break;
                        default: radio = RadioType.All; break;
                    }
                }
                if (hasNetwork ? id.Length != 16 || !id.All(Uri.IsHexDigit) ||
                    radio == RadioType.All ||
                    (fields[4].Length != 0 && (!Int32.TryParse(fields[4], integer, culture, out channel) || channel < 0)) ||
                    (radio == RadioType.Wifi && (channel < 1 || channel > 14)) ||
                    !Int32.TryParse(fields[5], integer, culture, out rssi) ||
                    rssi < (radio == RadioType.Cellular ? -160 : -127) || rssi > 0 :
                    fields[4].Length != 0 || fields[5].Length != 0 || (!legacy && fields[6].Length != 0))
                {
                    survey.IgnoredRows++;
                    continue;
                }

                Coordinates point;
                bool coordinatesPresent = fields[1].Length != 0 || fields[2].Length != 0;
                bool valid = Coordinates.TryParse(fields[1], fields[2], out point);
                var quality = valid ? GpsQuality.Verified : GpsQuality.Unlocated;
                bool invalidGps = coordinatesPresent && !valid;
                if (hasQuality)
                {
                    switch (fields[7].ToLowerInvariant())
                    {
                        case "verified": invalidGps |= !valid; break;
                        case "estimated":
                            if (valid) quality = GpsQuality.Estimated;
                            else invalidGps = true;
                            break;
                        case "unlocated": quality = GpsQuality.Unlocated; break;
                        default: quality = GpsQuality.Unlocated; invalidGps = true; break;
                    }
                }
                if (hasAge && quality == GpsQuality.Verified && fields[columnCount - 1].Length > 0)
                {
                    uint age;
                    if (!UInt32.TryParse(fields[columnCount - 1], NumberStyles.None, culture, out age) || age > MaximumFixAgeMs)
                    {
                        quality = GpsQuality.Unlocated;
                        invalidGps = true;
                    }
                }
                if (invalidGps) ++survey.InvalidGpsRows;
                if (quality == GpsQuality.Unlocated) point = default(Coordinates);

                var position = new SampleKey(elapsed, point, quality);
                Sample sample;
                if (!samples.TryGetValue(position, out sample))
                {
                    sample = new Sample(elapsed, point, quality);
                    samples.Add(position, sample);
                }
                if (hasNetwork) sample.AddObservation(Network.MakeKey(radio, id), new Reading(radio, channel, rssi));
            }

            survey.Samples.AddRange(samples.Values.OrderBy(sample => sample.Elapsed));
            survey.Index();
            return survey;
        }

        private void ReadSavedScan(string fields)
        {
            var parts = fields.Split(',');
            uint elapsed, hits;
            Coordinates position;
            if (parts.Length != 5 || (parts[3] != "wifi" && parts[3] != "ble") ||
                !UInt32.TryParse(parts[0], NumberStyles.None, CultureInfo.InvariantCulture, out elapsed) ||
                !Coordinates.TryParse(parts[1], parts[2], out position) ||
                !UInt32.TryParse(parts[4], NumberStyles.None, CultureInfo.InvariantCulture, out hits) ||
                hits > (parts[3] == "wifi" ? 256 : 128)) return;
            RadioType radio = parts[3] == "wifi" ? RadioType.Wifi : RadioType.Bluetooth;
            var key = new SampleKey(elapsed, position, GpsQuality.Verified);
            int mask;
            documentedScans.TryGetValue(key, out mask);
            documentedScans[key] = mask | (1 << (int)radio);
        }

        public Survey WithLocations(Func<uint, Coordinates?> locate)
        {
            var result = new Survey
            {
                IgnoredRows = IgnoredRows, InvalidGpsRows = InvalidGpsRows,
                hasDeviceTrack = hasDeviceTrack, recordedDistanceMm = recordedDistanceMm, StartUtc = StartUtc
            };
            result.routeBreaks.UnionWith(routeBreaks);
            foreach (var scan in documentedScans) result.documentedScans.Add(scan.Key, scan.Value);
            result.movementSummary.AddRange(movementSummary);
            bool changed = false;
            foreach (var sample in Samples)
            {
                Coordinates? coordinates = sample.HasLocation ? null : locate(sample.Elapsed);
                result.Samples.Add(coordinates.HasValue ? sample.WithEstimate(coordinates.Value) : sample);
                changed |= coordinates.HasValue;
            }
            if (!changed) return this;
            result.Index();
            return result;
        }

        public Survey WithGpsInterpolation(uint maxGapMs)
        {
            if (maxGapMs == 0 || UnlocatedObservations == 0) return this;
            var fixes = MappedSamples.Where(sample => sample.Quality == GpsQuality.Verified).ToArray();
            if (fixes.Length < 2) return this;

            // Both cursors advance in timestamp order. Estimates never become anchors.
            int next = 0;
            var gaps = routeBreaks.OrderBy(elapsed => elapsed).ToArray();
            int nextGap = 0;
            return WithLocations(elapsed =>
            {
                while (next < fixes.Length && fixes[next].Elapsed <= elapsed) ++next;
                if (next == 0 || next == fixes.Length) return null;
                var before = fixes[next - 1];
                var after = fixes[next];
                uint gap = after.Elapsed - before.Elapsed;
                while (nextGap < gaps.Length && gaps[nextGap] <= before.Elapsed) ++nextGap;
                if (nextGap < gaps.Length && gaps[nextGap] <= after.Elapsed) return null;
                if (before.Elapsed == elapsed || gap > maxGapMs) return null;
                return Coordinates.Interpolate(before.Position, after.Position, (elapsed - before.Elapsed) / (double)gap);
            });
        }

        public void Write(TextWriter output, bool removeUnlocated = false)
        {
            var culture = CultureInfo.InvariantCulture;
            output.WriteLine(QualityHeader);
            if (StartUtc.HasValue)
                output.WriteLine(UtcTag + StartUtc.Value.ToString("yyyy-MM-dd'T'HH:mm:ss.fffffff'Z'", culture));
            if (hasDeviceTrack) output.WriteLine(RouteTag);
            foreach (uint routeBreak in routeBreaks.OrderBy(elapsed => elapsed))
                output.WriteLine(RouteBreakTag + routeBreak.ToString(culture));
            foreach (var sample in Samples)
            {
                if (removeUnlocated && !sample.HasLocation) continue;
                string prefix = sample.Elapsed.ToString(culture) + ",";
                prefix += sample.HasLocation ? sample.Latitude.ToString("G17", culture) + "," +
                    sample.Longitude.ToString("G17", culture) + "," : ",,";
                string quality = sample.Quality.ToString().ToLowerInvariant();
                if (sample.ObservationCount == 0) output.WriteLine(prefix + ",,,," + quality);
                foreach (var pair in sample.Observations)
                {
                    Reading reading = pair.Value;
                    string radio = reading.Radio == RadioType.Wifi ? "wifi" : reading.Radio == RadioType.Bluetooth ? "ble" : "cell";
                    output.WriteLine(prefix + Networks[pair.Key].Id + "," +
                        (reading.Channel == 0 ? "" : reading.Channel.ToString(culture)) + "," +
                        reading.Rssi.ToString(culture) + "," + radio + "," + quality);
                }
            }
            if (recordedDistanceMm.HasValue)
                output.WriteLine(RouteDistanceTag + recordedDistanceMm.Value.ToString(culture));
            foreach (string summary in movementSummary) output.WriteLine(summary);
        }

        public void SaveCopy(string destination, bool removeUnlocated)
        {
            if (File.Exists(destination)) throw new IOException("Choose a new filename to keep existing recordings intact.");
            string temporary = Path.Combine(Path.GetDirectoryName(destination), ".warwaddler-" + Guid.NewGuid().ToString("N") + ".part");
            try
            {
                using (var file = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write))
                using (var output = new StreamWriter(file)) Write(output, removeUnlocated);
                File.Move(temporary, destination);
            }
            finally
            {
                try { File.Delete(temporary); }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
            }
        }

        private void Index()
        {
            var documented = new Dictionary<SampleKey, int>(documentedScans);
            foreach (var sample in Samples)
            {
                if (sample.Readings.Count > 0)
                {
                    ++ReadingScans;
                    if (sample.HasLocation) ++MappedReadingScans;
                }
                if (sample.HasLocation) MappedSamples.Add(sample);
                if (!sample.HasLocation) UnlocatedObservations += sample.ObservationCount;
                int radiosAtSample = 0;
                foreach (var entry in sample.Observations)
                {
                    var reading = entry.Value;
                    radiosAtSample |= 1 << (int)reading.Radio;
                    Network network;
                    if (!Networks.TryGetValue(entry.Key, out network))
                    {
                        network = new Network(entry.Key, reading.Radio);
                        Networks.Add(entry.Key, network);
                    }
                    ++network.ObservationCount;
                    if (sample.HasLocation) ++network.LocatedObservationCount;
                    if (sample.Quality == GpsQuality.Verified) ++network.VerifiedObservationCount;
                    if (network.BestSample == null || entry.Value.Rssi > network.Best.Rssi)
                    {
                        network.BestSample = sample;
                        network.Best = entry.Value;
                    }
                    if (sample.HasLocation && (network.BestMappedSample == null ||
                        sample.Quality > network.BestMappedSample.Quality ||
                        (sample.Quality == network.BestMappedSample.Quality &&
                         reading.Rssi > network.BestMappedSample.Readings[entry.Key].Rssi)))
                        network.BestMappedSample = sample;
                }
                int listed = 0;
                if (sample.HasLocation && radiosAtSample != 0)
                {
                    var key = new SampleKey(sample.Elapsed, sample.Position, GpsQuality.Verified);
                    if (documented.TryGetValue(key, out listed)) documented.Remove(key);
                }
                for (int radio = 1; radio < mappedScansByRadio.Length; ++radio)
                {
                    if (((radiosAtSample | listed) & (1 << radio)) != 0)
                    {
                        ++savedScansByRadio[radio];
                        if (sample.HasLocation) ++savedMappedByRadio[radio];
                    }
                    if ((radiosAtSample & (1 << radio)) != 0 && sample.HasLocation) ++mappedScansByRadio[radio];
                }
            }
            extraScans = documented.Count;
            foreach (int mask in documented.Values)
                for (int radio = 1; radio < savedScansByRadio.Length; ++radio)
                    if ((mask & (1 << radio)) != 0)
                    {
                        ++savedScansByRadio[radio];
                        ++savedMappedByRadio[radio];
                    }

            if (hasDeviceTrack)
                RouteSamples.AddRange(MappedSamples.Where(sample => sample.ObservationCount == 0 && sample.Quality == GpsQuality.Verified));
            useDeviceTrack = RouteSamples.Count > 0;
            if (!useDeviceTrack) RouteSamples.AddRange(MappedSamples);
            if (recordedDistanceMm.HasValue) MappedRouteMeters = recordedDistanceMm.Value / 1000.0;
            else
                for (int i = 1; i < RouteSamples.Count; ++i)
                    if (ContinuesRoute(RouteSamples[i - 1], RouteSamples[i]))
                        MappedRouteMeters += DistanceMeters(RouteSamples[i - 1], RouteSamples[i]);

            foreach (var network in Networks.Values)
            {
                var best = network.BestMappedSample;
                if (best == null) continue;
                Sample location;
                if (!signalLocations.TryGetValue(best, out location))
                {
                    location = new Sample(best.Elapsed, best.Position, best.Quality);
                    signalLocations.Add(best, location);
                }
                location.Readings.Add(network.Key, best.Readings[network.Key]);
            }
            foreach (var location in SignalLocations)
                for (int i = 0; i < peaks.Length; ++i)
                    peaks[i] = Math.Max(peaks[i], location.CountOf((RadioType)i));
        }

        internal static double DistanceMeters(Sample a, Sample b)
        {
            const double radians = Math.PI / 180.0;
            double lat = Math.Sin((b.Latitude - a.Latitude) * radians / 2);
            double lon = Math.Sin((b.Longitude - a.Longitude) * radians / 2);
            double h = lat * lat + lon * lon * Math.Cos(a.Latitude * radians) * Math.Cos(b.Latitude * radians);
            return 12742000 * Math.Asin(Math.Sqrt(Math.Min(1, Math.Max(0, h))));
        }

        private struct SampleKey : IEquatable<SampleKey>
        {
            private readonly uint elapsed;
            private readonly Coordinates point;
            private readonly GpsQuality quality;

            public SampleKey(uint elapsed, Coordinates point, GpsQuality quality)
            {
                this.elapsed = elapsed;
                this.point = point;
                this.quality = quality;
            }

            public bool Equals(SampleKey other)
            {
                return elapsed == other.elapsed && quality == other.quality &&
                       point.Latitude == other.point.Latitude && point.Longitude == other.point.Longitude;
            }

            public override bool Equals(object other) { return other is SampleKey && Equals((SampleKey)other); }
            public override int GetHashCode()
            {
                unchecked
                {
                    return (((int)elapsed * 397 ^ (int)quality) * 397 ^
                           point.Latitude.GetHashCode()) * 397 ^ point.Longitude.GetHashCode();
                }
            }
        }
    }

    internal sealed class Sample
    {
        public readonly uint Elapsed;
        public readonly Coordinates Position;
        public readonly GpsQuality Quality;
        public readonly Dictionary<string, Reading> Readings;
        private readonly List<KeyValuePair<string, Reading>> observations;
        public bool HasLocation { get { return Quality != GpsQuality.Unlocated; } }
        public double Latitude { get { return Position.Latitude; } }
        public double Longitude { get { return Position.Longitude; } }
        public int ObservationCount { get { return observations.Count; } }
        public IEnumerable<KeyValuePair<string, Reading>> Observations { get { return observations; } }
        public int CountOf(RadioType radio)
        {
            if (radio == RadioType.All) return Readings.Count;
            int count = 0;
            foreach (var reading in Readings.Values)
                if (reading.Radio == radio) ++count;
            return count;
        }

        public int Strongest(RadioType radio)
        {
            int best = Int32.MinValue;
            foreach (var reading in Readings.Values)
                if (radio == RadioType.All || reading.Radio == radio) best = Math.Max(best, reading.Rssi);
            return best;
        }

        public Sample(uint elapsed, Coordinates position, GpsQuality quality)
            : this(elapsed, position, quality, new Dictionary<string, Reading>(StringComparer.Ordinal),
                   new List<KeyValuePair<string, Reading>>()) { }

        private Sample(uint elapsed, Coordinates position, GpsQuality quality,
                       Dictionary<string, Reading> readings, List<KeyValuePair<string, Reading>> observations)
        {
            Elapsed = elapsed;
            Position = position;
            Quality = quality;
            Readings = readings;
            this.observations = observations;
        }

        public void AddObservation(string key, Reading reading)
        {
            observations.Add(new KeyValuePair<string, Reading>(key, reading));
            Reading previous;
            if (!Readings.TryGetValue(key, out previous) || reading.Rssi > previous.Rssi) Readings[key] = reading;
        }

        public Sample WithEstimate(Coordinates coordinates)
        {
            return new Sample(Elapsed, coordinates, GpsQuality.Estimated, Readings, observations);
        }
    }

    internal struct Reading
    {
        public readonly int Channel, Rssi;
        public readonly RadioType Radio;
        public Reading(RadioType radio, int channel, int rssi) { Radio = radio; Channel = channel; Rssi = rssi; }
    }

    internal sealed class Network
    {
        public readonly string Id, Key;
        public readonly RadioType Radio;
        public long ObservationCount, LocatedObservationCount, VerifiedObservationCount;
        public Sample BestSample, BestMappedSample;
        public Reading Best;
        public GpsQuality Quality { get { return BestMappedSample == null ? GpsQuality.Unlocated : BestMappedSample.Quality; } }
        public Network(string key, RadioType radio) { Key = key; Radio = radio; Id = key.Substring(2); }
        public static string MakeKey(RadioType radio, string id) { return (int)radio + ":" + id; }
    }
}
