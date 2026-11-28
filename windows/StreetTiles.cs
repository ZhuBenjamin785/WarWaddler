using System;
using System.Collections.Generic;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SignalRoute
{
    internal sealed class StreetTiles
    {
        private const int MaxConcurrent = 5;
        private readonly Dictionary<string, BitmapSource> images = new Dictionary<string, BitmapSource>();
        private readonly Queue<string> evictionOrder = new Queue<string>();
        private readonly HashSet<string> loading = new HashSet<string>();
        private readonly Dictionary<string, DateTime> retries = new Dictionary<string, DateTime>();
        private readonly HttpClient client;
        private readonly string cache, legacyCache;
        private readonly DispatcherTimer retryTimer = new DispatcherTimer();
        private DateTime nextRetry;
        private DateTime networkResume;
        public event Action Changed;
        public event Action<String> Status;

        public StreetTiles() : this(new HttpClient { Timeout = TimeSpan.FromSeconds(8) },
            UserStorage.TileCache, UserStorage.LegacyTiles) { }

        internal StreetTiles(HttpClient client, string cache, string legacyCache = null)
        {
            this.client = client;
            this.cache = cache;
            this.legacyCache = legacyCache;
            client.DefaultRequestHeaders.UserAgent.ParseAdd("WarWaddler-Windows/" + AppIdentity.Version);
            retryTimer.Tick += (sender, args) =>
            {
                retryTimer.Stop();
                if (Changed != null) Changed();
            };
        }

        public BitmapSource Get(int z, int x, int y)
        {
            string key = TileKey(z, x, y);
            BitmapSource image;
            if (images.TryGetValue(key, out image)) return image;
            DateTime retryAfter;
            if (retries.TryGetValue(key, out retryAfter) && retryAfter > DateTime.UtcNow)
                ScheduleRetry(retryAfter);
            else if (loading.Count < MaxConcurrent && !loading.Contains(key))
                Load(key, z, x, y);
            return null;
        }

        private static string TileKey(int z, int x, int y) { return z + "-" + x + "-" + y; }

        public BitmapSource FindParent(int z, int x, int y)
        {
            for (int levels = 1; levels <= Math.Min(z, 3); ++levels)
            {
                BitmapSource parent;
                if (!images.TryGetValue(TileKey(z - levels, x >> levels, y >> levels), out parent)) continue;
                int factor = 1 << levels, width = parent.PixelWidth / factor, height = parent.PixelHeight / factor;
                var crop = new Int32Rect((x % factor) * width, (y % factor) * height, width, height);
                return new CroppedBitmap(parent, crop);
            }
            return null;
        }

        private async void Load(string key, int z, int x, int y)
        {
            loading.Add(key);
            await Task.Yield();
            string path = Path.Combine(cache, key + ".png");
            try
            {
                BitmapSource tile = LoadCache(path, null);
                if (tile == null && legacyCache != null)
                {
                    string old = Path.Combine(legacyCache, key + ".png");
                    tile = LoadCache(old, path);
                }

                if (tile == null)
                {
                    if (networkResume > DateTime.UtcNow)
                    {
                        RetryAt(key, networkResume);
                        return;
                    }
                    string url = String.Format("https://tile.openstreetmap.org/{0}/{1}/{2}.png", z, x, y);
                    using (var response = await client.GetAsync(url))
                    {
                        if (response.StatusCode == HttpStatusCode.Forbidden || (int)response.StatusCode == 429)
                        {
                            var retry = response.Headers.RetryAfter;
                            DateTime now = DateTime.UtcNow;
                            DateTime until = retry == null ? now.AddMinutes(5) :
                                retry.Date.GetValueOrDefault(now.Add(retry.Delta.GetValueOrDefault(TimeSpan.FromMinutes(5)))).UtcDateTime;
                            if (until > networkResume) networkResume = until;
                        }
                        response.EnsureSuccessStatusCode();
                        byte[] bytes = await response.Content.ReadAsByteArrayAsync();
                        tile = Decode(bytes);
                        var policy = response.Headers.CacheControl;
                        if (policy == null || (!policy.NoStore && !policy.NoCache))
                        {
                            DateTime now = DateTime.UtcNow;
                            DateTime expires = response.Content.Headers.Expires.GetValueOrDefault(now.AddDays(7)).UtcDateTime;
                            if (policy != null && policy.MaxAge.HasValue)
                                expires = now.Add(policy.MaxAge.Value - response.Headers.Age.GetValueOrDefault());
                            SaveCache(path, bytes, expires);
                        }
                    }
                    SetStatus("OpenStreetMap");
                }

                images[key] = tile;
                evictionOrder.Enqueue(key);
                if (evictionOrder.Count > 192) images.Remove(evictionOrder.Dequeue());
                retries.Remove(key);
            }
            catch (Exception ex)
            {
                if (!(ex is HttpRequestException || ex is TaskCanceledException || ex is IOException ||
                      ex is NotSupportedException || ex is InvalidOperationException || ex is FileFormatException ||
                      ex is InvalidDataException)) throw;
                DateTime retryAt = DateTime.UtcNow.AddSeconds(30);
                RetryAt(key, networkResume > retryAt ? networkResume : retryAt);
                SetStatus("Map tiles unavailable");
            }
            finally
            {
                loading.Remove(key);
                if (Changed != null) Changed();
            }
        }

        internal static BitmapSource LoadCache(string path, string migrateTo)
        {
            try
            {
                if (!File.Exists(path)) return null;
                DateTime expires = File.GetLastWriteTimeUtc(path);
                if (expires <= DateTime.UtcNow) return null;
                byte[] bytes = File.ReadAllBytes(path);
                var tile = Decode(bytes);
                if (migrateTo != null) SaveCache(migrateTo, bytes, expires);
                return tile;
            }
            catch (Exception error)
            {
                if (!UserStorage.IsFileError(error) && !(error is NotSupportedException) &&
                    !(error is InvalidDataException) && !(error is FileFormatException)) throw;
                return null;
            }
        }

        private static void SaveCache(string path, byte[] bytes, DateTime expires)
        {
            string temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(path));
                File.WriteAllBytes(temporary, bytes);
                File.SetLastWriteTimeUtc(temporary, expires);
                if (File.Exists(path)) File.Replace(temporary, path, null);
                else File.Move(temporary, path);
            }
            catch (Exception error) { if (!UserStorage.IsFileError(error)) throw; }
            finally
            {
                try { File.Delete(temporary); }
                catch (Exception error) { if (!UserStorage.IsFileError(error)) throw; }
            }
        }

        private static BitmapSource Decode(byte[] bytes)
        {
            using (var stream = new MemoryStream(bytes, false))
            {
                var tile = new BitmapImage();
                tile.BeginInit();
                tile.StreamSource = stream;
                tile.CacheOption = BitmapCacheOption.OnLoad;
                tile.EndInit();
                if (tile.PixelWidth != 256 || tile.PixelHeight != 256)
                    throw new InvalidDataException("Unexpected map tile size.");
                tile.Freeze();
                return tile;
            }
        }

        private void RetryAt(string key, DateTime when)
        {
            if (retries.Count >= 512) retries.Clear();
            retries[key] = when;
            ScheduleRetry(when);
        }

        private void ScheduleRetry(DateTime when)
        {
            if (retryTimer.IsEnabled && nextRetry <= when) return;
            retryTimer.Stop();
            nextRetry = when;
            retryTimer.Interval = TimeSpan.FromMilliseconds(Math.Max(1, (when - DateTime.UtcNow).TotalMilliseconds));
            retryTimer.Start();
        }

        private void SetStatus(string value) { if (Status != null) Status(value); }
    }
}
