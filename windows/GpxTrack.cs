using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Xml;
using System.Xml.Linq;

namespace SignalRoute
{
    internal sealed class GpxTrack
    {
        private readonly List<TrackPoint[]> segments;
        private readonly DateTimeOffset start;

        private GpxTrack(List<TrackPoint[]> segments)
        {
            this.segments = segments;
            start = segments.Min(segment => segment[0].Time);
        }

        public static GpxTrack Open(string filename)
        {
            var segments = new List<TrackPoint[]>();
            using (var stream = File.OpenRead(filename))
            using (var reader = XmlReader.Create(stream, new XmlReaderSettings { DtdProcessing = DtdProcessing.Prohibit, XmlResolver = null }))
            {
                var root = XDocument.Load(reader).Root;
                if (root == null || root.Name.LocalName != "gpx") throw new InvalidDataException("Choose a GPX track.");
                XNamespace ns = root.Name.Namespace;
                foreach (var segment in root.Elements(ns + "trk").Elements(ns + "trkseg"))
                {
                    var points = new List<TrackPoint>();
                    foreach (var node in segment.Elements(ns + "trkpt"))
                    {
                        Coordinates point;
                        DateTimeOffset time;
                        if (!Coordinates.TryParse((string)node.Attribute("lat"), (string)node.Attribute("lon"), out point) ||
                            !DateTimeOffset.TryParse((string)node.Element(ns + "time"), CultureInfo.InvariantCulture,
                                DateTimeStyles.AssumeUniversal, out time)) continue;
                        if (points.Count > 0 && time <= points[points.Count - 1].Time) continue;
                        points.Add(new TrackPoint { Time = time, Point = point });
                    }
                    if (points.Count > 0) segments.Add(points.ToArray());
                }
            }
            if (segments.Count == 0) throw new InvalidDataException("The GPX file has no timestamped track points.");
            return new GpxTrack(segments);
        }

        public Coordinates? Locate(uint elapsed, double offset, uint maxGapMs)
        {
            double seconds = elapsed / 1000.0 + offset;
            if (!(seconds >= 0 && seconds < (DateTimeOffset.MaxValue - start).TotalSeconds)) return null;
            DateTimeOffset time = start.AddSeconds(seconds);
            foreach (var segment in segments)
            {
                if (time < segment[0].Time || time > segment[segment.Length - 1].Time) continue;
                int left = 0, right = segment.Length - 1;
                while (left < right)
                {
                    int middle = left + (right - left) / 2;
                    if (segment[middle].Time < time) left = middle + 1;
                    else right = middle;
                }
                if (segment[left].Time == time) return segment[left].Point;
                TrackPoint before = segment[left - 1], after = segment[left];
                double interval = (after.Time - before.Time).TotalMilliseconds;
                if (interval > maxGapMs) continue;
                return Coordinates.Interpolate(before.Point, after.Point, (time - before.Time).TotalMilliseconds / interval);
            }
            return null;
        }

        private struct TrackPoint { public DateTimeOffset Time; public Coordinates Point; }
    }
}
