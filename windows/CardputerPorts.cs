using System;
using System.Collections.Generic;
using System.Linq;
using Microsoft.Win32;

namespace SignalRoute
{
    internal static class CardputerPorts
    {
        public static string Preferred(IEnumerable<string> available)
        {
            try
            {
                var matches = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                using (var usb = Registry.LocalMachine.OpenSubKey(@"SYSTEM\CurrentControlSet\Enum\USB"))
                {
                    if (usb == null) return null;
                    foreach (string name in usb.GetSubKeyNames().Where(name =>
                        name.StartsWith("VID_303A&PID_1001", StringComparison.OrdinalIgnoreCase)))
                    {
                        using (var device = usb.OpenSubKey(name))
                        {
                            if (device == null) continue;
                            foreach (string instance in device.GetSubKeyNames())
                            {
                                using (var parameters = device.OpenSubKey(instance + @"\Device Parameters"))
                                {
                                    string port = parameters == null ? null : parameters.GetValue("PortName") as string;
                                    if (port != null && available.Contains(port, StringComparer.OrdinalIgnoreCase)) matches.Add(port);
                                }
                            }
                        }
                    }
                }
                return matches.Count == 1 ? matches.Single() : null;
            }
            catch (System.Security.SecurityException) { return null; }
            catch (UnauthorizedAccessException) { return null; }
            catch (System.IO.IOException) { return null; }
        }
    }
}
