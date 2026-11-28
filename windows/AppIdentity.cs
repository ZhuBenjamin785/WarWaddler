using System;
using System.IO;
using System.Reflection;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Xml.Linq;

namespace SignalRoute
{
    internal static class AppIdentity
    {
        public const string Name = "WarWaddler";
        public static string Version
        {
            get
            {
                var assembly = typeof(AppIdentity).Assembly;
                var info = (AssemblyInformationalVersionAttribute)Attribute.GetCustomAttribute(
                    assembly, typeof(AssemblyInformationalVersionAttribute));
                return info == null ? assembly.GetName().Version.ToString(3) : info.InformationalVersion;
            }
        }

        public static string BundledFirmwareVersion(string applicationFolder)
        {
            string path = Path.Combine(applicationFolder, "firmware", "release.xml");
            if (!File.Exists(path) || !File.Exists(Path.Combine(applicationFolder, "firmware", FirmwareImage.FileName))) return "Not bundled";
            try
            {
                var manifest = XElement.Load(path);
                return (string)manifest.Attribute("version") ?? "Version unavailable";
            }
            catch (Exception error)
            {
                if (!UserStorage.IsFileError(error) && !(error is System.Xml.XmlException)) throw;
                return "Version unavailable";
            }
        }

        public static void ShowAbout(Window owner)
        {
            var about = new Window
            {
                Title = "About WarWaddler", Owner = owner, Icon = owner.Icon,
                WindowStartupLocation = WindowStartupLocation.CenterOwner, SizeToContent = SizeToContent.Height,
                ResizeMode = ResizeMode.NoResize, Width = 445, Background = CustardTheme.Background, FontFamily = new FontFamily("Segoe UI")
            };
            var content = new StackPanel { Margin = new Thickness(20) };
            var header = new DockPanel { Margin = new Thickness(0, 0, 0, 10) };
            var duck = new WaddleDuck { Width = 50, Height = 50, Margin = new Thickness(0, 0, 12, 0) };
            DockPanel.SetDock(duck, Dock.Left);
            header.Children.Add(duck);
            var title = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
            title.Children.Add(IntelligenceWidgets.Text(Name, 23, true));
            title.Children.Add(IntelligenceWidgets.Text("Windows app version " + Version));
            header.Children.Add(title);
            content.Children.Add(header);
            IntelligenceWidgets.Metric(content, "Bundled Cardputer ADV firmware", BundledFirmwareVersion(AppDomain.CurrentDomain.BaseDirectory));
            var data = IntelligenceWidgets.Text("User data\n" + UserStorage.Root, 12);
            data.Margin = new Thickness(0, 0, 0, 12);
            content.Children.Add(data);
            var close = IntelligenceWidgets.Button("Close", about.Close, true);
            close.IsCancel = true;
            close.HorizontalAlignment = HorizontalAlignment.Right;
            content.Children.Add(close);
            about.Content = content;
            about.ShowDialog();
        }
    }
}
