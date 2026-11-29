using System;
using System.IO;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

namespace SignalRoute
{
    internal sealed class DuckProfileWindow : Window
    {
        private readonly StackPanel body = new StackPanel();
        private readonly ComboBox picker = new ComboBox { MinWidth = 170, Margin = new Thickness(10, 0, 0, 0) };
        private DuckProfile[] pets = new DuckProfile[0];

        internal DuckProfileWindow()
        {
            Title = "Duck Profile";
            Width = 620; Height = 650; MinWidth = 420; MinHeight = 350;
            Background = CustardTheme.Background;
            WindowStartupLocation = WindowStartupLocation.CenterOwner;
            var layout = new DockPanel { Margin = new Thickness(14) };
            var actions = new WrapPanel { Margin = new Thickness(0, 0, 0, 10) };
            actions.Children.Add(IntelligenceWidgets.Button("Import duck snapshot", Import, true));
            actions.Children.Add(picker);
            DockPanel.SetDock(actions, Dock.Top);
            layout.Children.Add(actions);
            layout.Children.Add(new ScrollViewer { Content = body, VerticalScrollBarVisibility = ScrollBarVisibility.Auto });
            Content = layout;
            picker.SelectionChanged += (sender, args) => Fill();
            LoadProfiles(0);
        }

        private void Import()
        {
            var dialog = new OpenFileDialog { Filter = "WarWaddler duck snapshot (*.wdl)|*.wdl", CheckFileExists = true };
            if (dialog.ShowDialog(this) != true) return;
            try { LoadProfiles(DuckProfile.Import(dialog.FileName).Id); }
            catch (Exception error)
            {
                if (!(error is InvalidDataException) && !UserStorage.IsFileError(error)) throw;
                MessageBox.Show(this, error.Message, Title, MessageBoxButton.OK, MessageBoxImage.Warning);
            }
        }

        private void LoadProfiles(ulong selected)
        {
            try { pets = DuckProfile.Saved(); }
            catch (Exception error)
            {
                if (!UserStorage.IsFileError(error)) throw;
                MessageBox.Show(this, error.Message, Title, MessageBoxButton.OK, MessageBoxImage.Warning);
            }
            picker.ItemsSource = pets.Select(pet => pet.Label).ToArray();
            picker.Visibility = pets.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
            picker.SelectedIndex = pets.Length == 0 ? -1 : Math.Max(0, Array.FindIndex(pets, pet => pet.Id == selected));
            Fill();
        }

        private void Fill()
        {
            body.Children.Clear();
            int selection = picker.SelectedIndex;
            if (selection < 0 || selection >= pets.Length)
            {
                IntelligenceWidgets.Heading(body, "Duck Profile");
                body.Children.Add(IntelligenceWidgets.Text("Export a snapshot from the Cardputer's Duck profile and open it from the microSD card."));
                return;
            }
            var pet = pets[selection];
            IntelligenceWidgets.Heading(body, pet.Name, "Saved snapshot • " + DuckProfile.Utc(pet.Captured) + " • Revision " + pet.Generation);
            Rows("Life", "Adoption record", DuckProfile.Utc(pet.Adoption), "Age at capture", DuckProfile.Age(pet.Adoption, pet.Captured),
                 "Mood at capture", pet.Mood, "Food at capture", pet.Food.ToString("N0"), "Times fed", pet.Fed.ToString("N0"),
                 "Powered on", Hours(pet.Powered), "Last meaningful outing", DuckProfile.Utc(pet.LastOuting));
            Rows("Survey history", "Saved / meaningful", pet.Completed + " / " + pet.Meaningful,
                "Interrupted", pet.Interrupted.ToString("N0"), "Surveying time", Hours(pet.Survey),
                "Verified distance", Kilometers(pet.Distance), "Walking / cycling", Kilometers(pet.Walking) + " / " + Kilometers(pet.Cycling),
                "Driving / resting", Kilometers(pet.Driving) + " / " + Kilometers(pet.Resting),
                "Longest by duration", Hours(pet.Longest), "Longest by distance", Kilometers(pet.LongestDistance));
            Rows("Intelligence observed", "Accepted outcomes", pet.Learned.ToString("N0"),
                "Confirmed terminal outcomes", pet.Terminal.ToString("N0"), "Exploration decisions", pet.Probes.ToString("N0"),
                "Automatic transitions", pet.Transitions.ToString("N0"));
            IntelligenceWidgets.Heading(body, "Milestones");
            var earned = pet.Achievements.ToArray();
            body.Children.Add(IntelligenceWidgets.Text(earned.Length == 0 ? "No milestones yet." : String.Join("  •  ", earned)));
            body.Children.Add(IntelligenceWidgets.Text("History is tracked from WarWaddler 1.2.7."));
        }

        private void Rows(string title, params string[] pairs)
        {
            IntelligenceWidgets.Heading(body, title);
            var panel = new StackPanel();
            for (int i = 0; i < pairs.Length; i += 2)
                panel.Children.Add(IntelligenceWidgets.Text(pairs[i] + "   " + pairs[i + 1]));
            body.Children.Add(IntelligenceWidgets.Card(panel));
        }

        private static string Hours(ulong seconds) { return (seconds / 3600.0).ToString("N2") + " h"; }
        private static string Kilometers(ulong mm) { return (mm / 1000000.0).ToString("N2") + " km"; }
    }
}
