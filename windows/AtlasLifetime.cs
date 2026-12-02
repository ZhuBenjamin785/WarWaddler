using System;

namespace SignalRoute
{
    internal struct AtlasLifetime
    {
        internal long Wifi, Bluetooth, WifiObservations, BluetoothObservations, MissingOutings;
        internal long Total { get { return Wifi + Bluetooth; } }
    }

    internal sealed partial class AtlasStore
    {
        private const string LifetimeSchema =
            "CREATE TABLE IF NOT EXISTS outing_signal_totals(outing TEXT PRIMARY KEY,wifi INTEGER NOT NULL," +
            "ble INTEGER NOT NULL,wifi_observations INTEGER NOT NULL,ble_observations INTEGER NOT NULL) WITHOUT ROWID;";

        private static void SaveLifetime(AtlasSqlite db, string id, Survey survey)
        {
            long wifi = 0, ble = 0, wifiObservations = 0, bleObservations = 0;
            foreach (var network in survey.Networks.Values)
            {
                switch (network.Radio)
                {
                    case RadioType.Wifi: ++wifi; wifiObservations += network.ObservationCount; break;
                    case RadioType.Bluetooth: ++ble; bleObservations += network.ObservationCount; break;
                }
            }
            using (var put = db.Prepare("INSERT OR IGNORE INTO outing_signal_totals VALUES(?,?,?,?,?)"))
            {
                put.Set(1, id); put.Set(2, wifi); put.Set(3, ble);
                put.Set(4, wifiObservations); put.Set(5, bleObservations);
                put.Run();
            }
        }

        internal AtlasLifetime Lifetime()
        {
            using (var db = Open())
            using (var get = db.Prepare("SELECT coalesce(sum(wifi),0),coalesce(sum(ble),0)," +
                "coalesce(sum(wifi_observations),0),coalesce(sum(ble_observations),0)," +
                "count(*)-count(s.outing) FROM outings o LEFT JOIN outing_signal_totals s ON s.outing=o.id"))
            {
                get.Read();
                return new AtlasLifetime { Wifi = get.Number(0), Bluetooth = get.Number(1), WifiObservations = get.Number(2),
                    BluetoothObservations = get.Number(3), MissingOutings = get.Number(4) };
            }
        }
    }
}

