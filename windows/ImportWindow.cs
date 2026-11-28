using System;
using System.ComponentModel;
using System.IO;
using System.IO.Ports;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;

namespace SignalRoute
{
    internal sealed class ImportWindow : Window
    {
        private readonly ComboBox ports = new ComboBox { MinHeight = 29 };
        private readonly ListBox recordings = new ListBox
        {
            Background = CustardTheme.Paper, BorderBrush = CustardTheme.Border, DisplayMemberPath = "Caption"
        };
        private readonly ProgressBar progress = new ProgressBar { Height = 5, Foreground = CustardTheme.Olive };
        private readonly TextBlock status = Label("");
        private readonly CheckBox clearCard = new CheckBox
        {
            IsChecked = true, Content = "Remove originals from the SD card after verification",
            Foreground = CustardTheme.Ink, Margin = new Thickness(0, 0, 0, 8)
        };
        private readonly Button import, refresh, open, stop, check;
        private CancellationTokenSource cancellation;

        public string SelectedPath { get; private set; }

        public ImportWindow()
        {
            Title = "Import from Cardputer";
            Width = 610; Height = 462; MinWidth = 450; MinHeight = 400;
            WindowStartupLocation = WindowStartupLocation.CenterOwner;
            Background = CustardTheme.Background;
            Foreground = CustardTheme.Ink;
            FontFamily = new FontFamily("Segoe UI");
            UseLayoutRounding = true;
            Closing += (sender, args) =>
            {
                if (cancellation == null) return;
                args.Cancel = true;
                RequestStop();
            };

            var root = new DockPanel { Margin = new Thickness(22, 17, 22, 17) };
            Content = root;
            var top = new StackPanel();
            DockPanel.SetDock(top, Dock.Top);
            root.Children.Add(top);
            var heading = new TextBlock { Text = Title, FontSize = 24, FontWeight = FontWeights.SemiBold };
            top.Children.Add(heading);
            var instructions = Label("Connect with a USB data cable and boot WarWaddler normally. Stop waddling, then select its COM port.");
            instructions.Margin = new Thickness(0, 5, 0, 9);
            top.Children.Add(instructions);
            var portRow = new DockPanel { Margin = new Thickness(0, 0, 0, 8) };
            refresh = Action("Refresh ports", Refresh);
            DockPanel.SetDock(refresh, Dock.Right);
            portRow.Children.Add(refresh);
            check = Action("Check connection", CheckConnection);
            DockPanel.SetDock(check, Dock.Right);
            portRow.Children.Add(check);
            var label = Label("Cardputer port");
            label.Margin = new Thickness(0, 0, 9, 0);
            portRow.Children.Add(label);
            portRow.Children.Add(ports);
            top.Children.Add(portRow);
            var folder = Label(CardputerImport.RecordingsFolder);
            folder.TextTrimming = TextTrimming.CharacterEllipsis;
            folder.TextWrapping = TextWrapping.NoWrap;
            folder.ToolTip = folder.Text;
            folder.Margin = new Thickness(0, 0, 0, 8);
            top.Children.Add(folder);

            var bottom = new StackPanel { Margin = new Thickness(0, 10, 0, 0) };
            DockPanel.SetDock(bottom, Dock.Bottom);
            root.Children.Add(bottom);
            bottom.Children.Add(progress);
            status.Margin = new Thickness(0, 6, 0, 9);
            bottom.Children.Add(status);
            bottom.Children.Add(clearCard);
            var actions = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
            bottom.Children.Add(actions);
            stop = Action("Stop", RequestStop);
            open = Action("Open selected", OpenSelected);
            import = Action("Import & clear SD recordings", Import);
            import.Background = CustardTheme.Gold;
            actions.Children.Add(stop);
            actions.Children.Add(open);
            actions.Children.Add(import);
            root.Children.Add(recordings);

            System.Windows.Automation.AutomationProperties.SetName(ports, "Cardputer port");
            System.Windows.Automation.AutomationProperties.SetName(recordings, "Imported recordings");
            ports.SelectionChanged += (sender, args) => UpdateControls();
            recordings.SelectionChanged += (sender, args) => UpdateControls();
            recordings.MouseDoubleClick += (sender, args) => OpenSelected();
            clearCard.Checked += (sender, args) => UpdateControls();
            clearCard.Unchecked += (sender, args) => UpdateControls();
            Refresh();
            LoadSaved();
        }

        private void Refresh()
        {
            var previous = ports.SelectedItem as string;
            try
            {
                var available = SerialPort.GetPortNames().OrderBy(value => value.Length).ThenBy(value => value).ToArray();
                ports.ItemsSource = available;
                ports.SelectedItem = available.Contains(previous) ? previous : available.Length == 1
                    ? available[0] : CardputerPorts.Preferred(available);
                status.Text = available.Length == 0
                    ? "No serial ports found. Connect your Cardputer and refresh."
                    : "Recordings are removed from the SD card after Windows verifies the saved copies.";
            }
            catch (Exception error)
            {
                if (!(error is IOException || error is Win32Exception || error is UnauthorizedAccessException)) throw;
                ports.ItemsSource = null;
                status.Text = error.Message;
            }
            UpdateControls();
        }

        private async void Import()
        {
            string port = ports.SelectedItem as string;
            if (port == null || cancellation != null) return;
            bool remove = clearCard.IsChecked == true;
            if (remove && MessageBox.Show(this,
                "Move all WarWaddler recordings from the Cardputer to Windows? Each verified CSV will be removed from the SD card.",
                Title, MessageBoxButton.YesNo, MessageBoxImage.Question, MessageBoxResult.No) != MessageBoxResult.Yes) return;

            cancellation = new CancellationTokenSource();
            var token = cancellation.Token;
            int verified = 0;
            var saved = new Progress<string>(path =>
            {
                AddSaved(new FileInfo(path));
                ++verified;
            });
            var activity = new Progress<string>(message => status.Text = message);
            status.Text = "Connecting to " + port + "…";
            UpdateControls();
            try
            {
                int count = await Task.Run(() => CardputerImport.Import(port, remove,
                    ((IProgress<string>)saved).Report, ((IProgress<string>)activity).Report, token));
                status.Text = count == 0 ? "The SD card has no WarWaddler recordings."
                    : count + (count == 1 ? " recording " : " recordings ") +
                      (remove ? "imported and cleared from the SD card." : "copied. Originals are still on the SD card.");
            }
            catch (OperationCanceledException) { status.Text = "Import stopped. You can safely run it again."; }
            catch (CardputerLinkException error)
            {
                status.Text = error.Message + (verified == 0 ? " Try again with the Cardputer idle."
                    : " Verified Windows copies are ready to open. Run import again to finish.");
            }
            catch (TimeoutException)
            {
                status.Text = "The Cardputer stopped replying. Check the cable and port, then try again.";
            }
            catch (Exception error)
            {
                if (!(error is IOException || error is UnauthorizedAccessException || error is InvalidDataException ||
                      error is InvalidOperationException || error is Win32Exception)) throw;
                status.Text = error.Message;
            }
            finally
            {
                cancellation.Dispose();
                cancellation = null;
                UpdateControls();
            }
        }

        private async void CheckConnection()
        {
            string port = ports.SelectedItem as string;
            if (port == null || cancellation != null) return;
            cancellation = new CancellationTokenSource();
            var token = cancellation.Token;
            status.Text = "Checking " + port + "…";
            UpdateControls();
            try
            {
                var activity = new Progress<string>(message => status.Text = message);
                int count = await Task.Run(() => CardputerImport.CountOnDevice(port, ((IProgress<string>)activity).Report, token));
                status.Text = "Cardputer ready. " + count + (count == 1 ? " recording" : " recordings") + " on the SD card.";
            }
            catch (OperationCanceledException) { status.Text = "Connection check stopped."; }
            catch (TimeoutException) { status.Text = "No reply. Boot WarWaddler normally and close any serial monitor."; }
            catch (Exception error)
            {
                if (!(error is IOException || error is UnauthorizedAccessException || error is InvalidDataException ||
                      error is InvalidOperationException || error is Win32Exception)) throw;
                status.Text = error.Message;
            }
            finally
            {
                cancellation.Dispose();
                cancellation = null;
                UpdateControls();
            }
        }

        private void LoadSaved()
        {
            try
            {
                if (!Directory.Exists(CardputerImport.RecordingsFolder)) return;
                foreach (var file in new DirectoryInfo(CardputerImport.RecordingsFolder).EnumerateFiles("*.csv")
                    .OrderBy(file => file.LastWriteTimeUtc))
                    AddSaved(file);
            }
            catch (IOException) { status.Text = "Could not list the saved Windows recordings."; }
            catch (UnauthorizedAccessException) { status.Text = "Could not access the saved Windows recordings."; }
        }

        private void AddSaved(FileInfo file)
        {
            var item = recordings.Items.Cast<SavedRecording>().FirstOrDefault(value =>
                String.Equals(value.Path, file.FullName, StringComparison.OrdinalIgnoreCase));
            if (item == null)
            {
                item = new SavedRecording(file);
                recordings.Items.Insert(0, item);
            }
            var previous = recordings.SelectedItem as SavedRecording;
            if (item.HasRows || previous == null || !previous.HasRows) recordings.SelectedItem = item;
        }

        private void RequestStop()
        {
            if (cancellation == null) return;
            cancellation.Cancel();
            status.Text = "Stopping import…";
            UpdateControls();
        }

        private void OpenSelected()
        {
            var file = recordings.SelectedItem as SavedRecording;
            if (cancellation != null || file == null) return;
            SelectedPath = file.Path;
            DialogResult = true;
        }

        private void UpdateControls()
        {
            bool busy = cancellation != null;
            ports.IsEnabled = refresh.IsEnabled = !busy;
            clearCard.IsEnabled = !busy;
            import.Content = clearCard.IsChecked == true ? "Import & clear SD recordings" : "Copy recordings";
            import.IsEnabled = !busy && ports.SelectedItem != null;
            check.IsEnabled = import.IsEnabled;
            open.IsEnabled = !busy && recordings.SelectedItem != null;
            stop.IsEnabled = busy && !cancellation.IsCancellationRequested;
            progress.IsIndeterminate = busy;
        }

        private sealed class SavedRecording
        {
            public string Path { get; private set; }
            public string Caption { get; private set; }
            public bool HasRows { get; private set; }

            public SavedRecording(FileInfo file)
            {
                Path = file.FullName;
                HasRows = file.Length > Survey.Header.Length + 2;
                Caption = file.Name + (HasRows ? "" : "   ·   Empty recording");
            }
        }

        private static TextBlock Label(string text)
        {
            return new TextBlock { Text = text, Foreground = CustardTheme.Muted, FontSize = 13,
                                   TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center };
        }

        private static Button Action(string title, Action run)
        {
            var button = new Button { Content = title, Foreground = CustardTheme.Ink, Background = CustardTheme.Paper,
                                      BorderBrush = CustardTheme.Border, Template = CustardTheme.Button,
                                      Padding = new Thickness(9, 4, 9, 4), Margin = new Thickness(7, 0, 0, 0) };
            button.Click += (sender, args) => run();
            return button;
        }
    }
}
