using System;
using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using Microsoft.Win32;

namespace SignalRoute
{
    internal sealed class LocationWindow : Window
    {
        private readonly TextBox latitude = new TextBox(), longitude = new TextBox(), offset = new TextBox { Text = "0" };
        private readonly TextBlock feedback = new TextBlock { TextWrapping = TextWrapping.Wrap, Foreground = CustardTheme.Muted };
        public Coordinates? FixedLocation { get; private set; }
        public string TrackFile { get; private set; }
        public double Offset { get; private set; }

        public LocationWindow()
        {
            Title = "Map missing scans";
            Width = 500; SizeToContent = SizeToContent.Height; ResizeMode = ResizeMode.NoResize;
            WindowStartupLocation = WindowStartupLocation.CenterOwner;
            Background = CustardTheme.Background; Foreground = CustardTheme.Ink; FontFamily = new FontFamily("Segoe UI");
            var column = new StackPanel { Margin = new Thickness(22, 15, 22, 20) };
            Content = column;
            column.Children.Add(new TextBlock { Text = Title, FontSize = 24, FontWeight = FontWeights.SemiBold });
            column.Children.Add(Description("Existing GPS coordinates are kept. Supply a known spot or a timestamped track from the same outing."));
            column.Children.Add(new TextBlock { Text = "One known spot", FontWeight = FontWeights.SemiBold });
            var inputs = new StackPanel { Orientation = Orientation.Horizontal };
            inputs.Children.Add(Field("Latitude", latitude, 115));
            inputs.Children.Add(Field("Longitude", longitude, 115));
            inputs.Children.Add(ButtonFor("Use coordinates", UseCoordinates));
            column.Children.Add(inputs);
            var separator = new Border { Background = CustardTheme.Border, Height = 1, Margin = new Thickness(0, 12, 0, 12) };
            column.Children.Add(separator);
            column.Children.Add(new TextBlock { Text = "GPX route", FontWeight = FontWeights.SemiBold });
            column.Children.Add(Description("Enter the seconds from the first GPX point to pressing R. Use 0 if you started both together. A negative value means you started the Cardputer first."));
            var track = new StackPanel { Orientation = Orientation.Horizontal };
            track.Children.Add(Field("Offset in seconds", offset, 125));
            track.Children.Add(ButtonFor("Choose GPX track", UseGpx));
            column.Children.Add(track);
            feedback.Margin = new Thickness(0, 9, 0, 0);
            column.Children.Add(feedback);
        }

        private void UseCoordinates()
        {
            Coordinates value;
            if (!Coordinates.TryParse(latitude.Text, longitude.Text, out value))
            {
                feedback.Text = "Enter decimal coordinates such as 40.7128 and -74.0060.";
                return;
            }
            FixedLocation = value;
            DialogResult = true;
        }

        private void UseGpx()
        {
            double seconds;
            if (!Double.TryParse(offset.Text, NumberStyles.Float, CultureInfo.InvariantCulture, out seconds) ||
                Double.IsNaN(seconds) || Double.IsInfinity(seconds))
            {
                feedback.Text = "Enter an offset in seconds.";
                return;
            }
            var choose = new OpenFileDialog { Filter = "GPS track (*.gpx)|*.gpx", CheckFileExists = true };
            if (choose.ShowDialog(this) != true) return;
            TrackFile = choose.FileName;
            Offset = seconds;
            DialogResult = true;
        }

        private static FrameworkElement Field(string name, TextBox input, double width)
        {
            input.MinHeight = 28;
            input.Padding = new Thickness(5, 4, 5, 4);
            input.BorderBrush = CustardTheme.Border;
            System.Windows.Automation.AutomationProperties.SetName(input, name);
            var panel = new StackPanel { Width = width, Margin = new Thickness(0, 3, 9, 0) };
            panel.Children.Add(new TextBlock { Text = name, Foreground = CustardTheme.Muted, Margin = new Thickness(0, 0, 0, 3) });
            panel.Children.Add(input);
            return panel;
        }

        private static TextBlock Description(string text)
        {
            return new TextBlock { Text = text, Foreground = CustardTheme.Muted, TextWrapping = TextWrapping.Wrap,
                Margin = new Thickness(0, 5, 0, 8) };
        }

        private static Button ButtonFor(string label, Action action)
        {
            var button = new Button { Content = label, VerticalAlignment = VerticalAlignment.Bottom,
                Background = CustardTheme.Paper, BorderBrush = CustardTheme.Border,
                Template = CustardTheme.Button, Padding = new Thickness(9, 6, 9, 6) };
            button.Click += (sender, args) => action();
            return button;
        }
    }
}
