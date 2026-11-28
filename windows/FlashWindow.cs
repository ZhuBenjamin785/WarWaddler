using System;
using System.ComponentModel;
using System.Globalization;
using System.IO;
using System.IO.Ports;
using System.Linq;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Threading;
using Microsoft.Win32;

namespace SignalRoute
{
    internal sealed class FlashWindow : Window
    {
        private static readonly Brush Base = CustardTheme.Background, Panel = CustardTheme.Paper;
        private static readonly Brush Edge = CustardTheme.Border, TextColor = CustardTheme.Ink;
        private static readonly Brush Subtle = CustardTheme.Muted, Accent = CustardTheme.Olive;
        private static readonly Regex Percent = new Regex(@"(?<number>\d{1,3}(?:\.\d+)?)\s*%");
        private readonly ComboBox ports = new ComboBox { MinHeight = 29, VerticalContentAlignment = VerticalAlignment.Center };
        private readonly TextBlock imageName = Label("Choose a USB .bin", Subtle), toolName = Label("Choose esptool.exe", Subtle);
        private readonly TextBlock status = Label("", Subtle);
        private readonly ProgressBar progress = new ProgressBar { Height = 5, Maximum = 100, Foreground = Accent };
        private readonly TextBox log = new TextBox
        {
            Background = Panel, Foreground = TextColor, BorderBrush = Edge, FontFamily = new FontFamily("Consolas"),
            FontSize = 12, Padding = new Thickness(9), IsReadOnly = true, TextWrapping = TextWrapping.Wrap,
            VerticalScrollBarVisibility = ScrollBarVisibility.Auto, MinHeight = 115
        };
        private readonly Grid inputs;
        private readonly Button probe, flash;
        private EspTool tool;
        private string imagePath;
        private bool busy;

        public FlashWindow()
        {
            Title = "Flash Cardputer ADV";
            Width = 670; Height = 570; MinWidth = 520; MinHeight = 525;
            WindowStartupLocation = WindowStartupLocation.CenterOwner;
            Background = Base;
            Foreground = TextColor;
            FontFamily = new FontFamily("Segoe UI");
            UseLayoutRounding = true;
            Closing += (sender, args) => { if (busy) args.Cancel = true; };

            var root = new DockPanel { Margin = new Thickness(22, 17, 22, 17) };
            Content = root;
            var top = new StackPanel();
            DockPanel.SetDock(top, Dock.Top);
            root.Children.Add(top);
            var heading = Label(Title, TextColor);
            heading.FontSize = 24;
            heading.FontWeight = FontWeights.SemiBold;
            top.Children.Add(heading);
            var setup = Label("Turn the Cardputer off, hold G0 while connecting a USB data cable, then release G0. Refresh the port list and choose the Cardputer.", Subtle);
            setup.Margin = new Thickness(0, 6, 0, 12);
            top.Children.Add(setup);

            inputs = new Grid();
            inputs.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(84) });
            inputs.ColumnDefinitions.Add(new ColumnDefinition());
            inputs.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            top.Children.Add(inputs);
            AddInput("USB port", ports, ButtonFor("Refresh", RefreshPorts));
            AddInput("USB image", imageName, ButtonFor("Browse image", BrowseImage));
            AddInput("Flashing tool", toolName, ButtonFor("Browse tool", BrowseTool));
            ports.SelectionChanged += (sender, args) => UpdateControls();

            var bottom = new StackPanel { Margin = new Thickness(0, 10, 0, 0) };
            DockPanel.SetDock(bottom, Dock.Bottom);
            root.Children.Add(bottom);
            bottom.Children.Add(progress);
            status.Margin = new Thickness(0, 6, 0, 10);
            bottom.Children.Add(status);
            var actions = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
            bottom.Children.Add(actions);
            probe = ButtonFor("Check port", () => Run(false));
            flash = ButtonFor("Flash firmware", () => Run(true));
            flash.Background = CustardTheme.Gold;
            flash.Foreground = TextColor;
            actions.Children.Add(probe);
            actions.Children.Add(flash);
            root.Children.Add(log);
            System.Windows.Automation.AutomationProperties.SetName(log, "Flashing log");

            string folder = AppDomain.CurrentDomain.BaseDirectory;
            SetTool(EspTool.Discover(folder));
            RefreshPorts();
            if (SetImage(FirmwareImage.Find(folder))) ShowReadiness();
        }

        private void AddInput(string caption, FrameworkElement field, Button button)
        {
            int row = inputs.RowDefinitions.Count;
            inputs.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            var label = Label(caption, TextColor);
            label.Margin = new Thickness(0, 0, 8, 7);
            field.Margin = new Thickness(0, 0, 0, 7);
            button.Margin = new Thickness(8, 0, 0, 7);
            System.Windows.Automation.AutomationProperties.SetName(field, caption);
            Grid.SetRow(label, row);
            Grid.SetRow(field, row);
            Grid.SetRow(button, row);
            Grid.SetColumn(field, 1);
            Grid.SetColumn(button, 2);
            inputs.Children.Add(label);
            inputs.Children.Add(field);
            inputs.Children.Add(button);
        }

        private void RefreshPorts()
        {
            var previous = ports.SelectedItem as string;
            try
            {
                var found = SerialPort.GetPortNames().Distinct(StringComparer.OrdinalIgnoreCase)
                    .OrderBy(name => name.Length).ThenBy(name => name, StringComparer.OrdinalIgnoreCase).ToArray();
                ports.ItemsSource = found;
                ports.SelectedItem = found.Contains(previous) ? previous : found.Length == 1 ? found[0] : null;
                ShowReadiness();
            }
            catch (Exception error)
            {
                if (!(error is IOException || error is Win32Exception || error is UnauthorizedAccessException)) throw;
                ports.ItemsSource = null;
                status.Text = "Could not list USB ports. " + error.Message;
            }
            UpdateControls();
        }

        private void BrowseImage()
        {
            var dialog = new OpenFileDialog { Filter = "Cardputer USB image (*.bin)|*.bin", CheckFileExists = true };
            if (dialog.ShowDialog(this) == true && SetImage(dialog.FileName)) ShowReadiness();
        }

        private bool SetImage(string path)
        {
            if (path == null) return false;
            imagePath = null;
            imageName.Text = Path.GetFileName(path);
            imageName.ToolTip = path;
            try
            {
                using (var image = File.OpenRead(path)) FirmwareImage.Validate(image);
                imagePath = path;
            }
            catch (Exception error)
            {
                if (!(error is IOException || error is UnauthorizedAccessException || error is InvalidDataException)) throw;
                status.Text = error.Message;
            }
            UpdateControls();
            return imagePath != null;
        }

        private void BrowseTool()
        {
            var dialog = new OpenFileDialog { Filter = "Espressif esptool (esptool.exe)|esptool.exe", CheckFileExists = true };
            if (dialog.ShowDialog(this) != true) return;
            SetTool(EspTool.FromExecutable(dialog.FileName));
            ShowReadiness();
        }

        private void SetTool(EspTool available)
        {
            tool = available;
            if (tool != null)
            {
                toolName.Text = Path.GetFileName(tool.Description);
                toolName.ToolTip = tool.Description;
            }
            UpdateControls();
        }

        private void ShowReadiness()
        {
            if (tool == null) status.Text = "Use the full WarWaddler release or browse to Espressif’s standalone esptool v5 executable.";
            else if (ports.Items.Count == 0) status.Text = "No COM ports found. Connect in download mode and click Refresh.";
            else if (imagePath == null) status.Text = "Choose the full USB image to enable flashing.";
            else status.Text = "Select the Cardputer’s COM port and check the connection or flash the firmware.";
        }

        private void UpdateControls()
        {
            bool ready = !busy && tool != null && ports.SelectedItem != null;
            inputs.IsEnabled = !busy;
            probe.IsEnabled = ready;
            flash.IsEnabled = ready && imagePath != null;
        }

        private async void Run(bool write)
        {
            string port = ports.SelectedItem as string;
            if (busy || port == null || tool == null || (write && imagePath == null)) return;
            if (write && MessageBox.Show(this, "Write " + Path.GetFileName(imagePath) + " to " + port +
                "? This replaces the firmware and partition table and keeps the duck’s saved food.", Title,
                MessageBoxButton.YesNo, MessageBoxImage.Warning, MessageBoxResult.No) != MessageBoxResult.Yes)
                return;

            busy = true;
            UpdateControls();
            log.Clear();
            log.AppendText(Path.GetFileName(tool.Description) + " · " + port + Environment.NewLine);
            progress.Value = 0;
            progress.IsIndeterminate = true;
            status.Text = write ? "Flashing through the ROM bootloader. Keep the USB cable connected through verification."
                                : "Checking for an ESP32-S3 bootloader…";
            try
            {
                int result = write ? await tool.WriteImage(port, imagePath, Append) : await tool.CheckPort(port, Append);
                UserStorage.Log("flasher", (write ? "Firmware write" : "Connection check") +
                    " returned " + result.ToString(CultureInfo.InvariantCulture) + ".");
                progress.Value = result == 0 ? 100 : 0;
                status.Text = result == 0
                    ? (write ? "Firmware written and verified by esptool. Power-cycle the Cardputer if it stays in download mode."
                             : "ESP32-S3 detected on " + port + ".")
                    : "esptool failed. Check the log, close serial monitors, then re-enter download mode.";
            }
            catch (Exception error)
            {
                if (!(error is IOException || error is UnauthorizedAccessException || error is Win32Exception ||
                      error is InvalidOperationException || error is InvalidDataException || error is TimeoutException)) throw;
                log.AppendText(error.Message + Environment.NewLine);
                UserStorage.Log("flasher", (write ? "Firmware write" : "Connection check") + " failed (" + error.GetType().Name + ").");
                status.Text = error.Message;
            }
            finally
            {
                progress.IsIndeterminate = false;
                busy = false;
                UpdateControls();
            }
        }

        private void Append(string line)
        {
            Dispatcher.BeginInvoke(DispatcherPriority.Normal, new Action(() =>
            {
                log.AppendText(line + Environment.NewLine);
                log.ScrollToEnd();
                var match = Percent.Match(line);
                double percent;
                if (busy && match.Success && Double.TryParse(match.Groups["number"].Value,
                    NumberStyles.AllowDecimalPoint, CultureInfo.InvariantCulture, out percent))
                {
                    progress.IsIndeterminate = false;
                    progress.Value = Math.Max(progress.Value, percent);
                }
            }));
        }

        private static TextBlock Label(string text, Brush color)
        {
            return new TextBlock { Text = text, Foreground = color, FontSize = 13,
                                   TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center };
        }

        private static Button ButtonFor(string text, Action action)
        {
            var button = new Button { Content = text, Background = Panel, Foreground = TextColor, Template = CustardTheme.Button,
                                      BorderBrush = Edge, Padding = new Thickness(9, 4, 9, 4),
                                      Margin = new Thickness(7, 0, 0, 0) };
            button.Click += (sender, args) => action();
            return button;
        }
    }
}
