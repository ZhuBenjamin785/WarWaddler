using System;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SignalRoute
{
    internal static class CustardTheme
    {
        public static readonly Brush Background = SurveyMap.Paint("#FFF4D3"), Paper = SurveyMap.Paint("#FFFBEC");
        public static readonly Brush Border = SurveyMap.Paint("#D9C698"), Ink = SurveyMap.Paint("#292F26");
        public static readonly Brush Muted = SurveyMap.Paint("#615B46"), Olive = SurveyMap.Paint("#38604A");
        public static readonly Brush Gold = SurveyMap.Paint("#F1C96B"), Hover = SurveyMap.Paint("#F7DE9C");
        public static readonly ControlTemplate Button = MakeButton();

        private static ControlTemplate MakeButton()
        {
            var surface = new FrameworkElementFactory(typeof(Border), "Surface");
            surface.SetValue(System.Windows.Controls.Border.BackgroundProperty, new TemplateBindingExtension(Control.BackgroundProperty));
            surface.SetValue(System.Windows.Controls.Border.BorderBrushProperty, new TemplateBindingExtension(Control.BorderBrushProperty));
            surface.SetValue(System.Windows.Controls.Border.BorderThicknessProperty, new Thickness(1));
            surface.SetValue(System.Windows.Controls.Border.PaddingProperty, new TemplateBindingExtension(Control.PaddingProperty));
            surface.SetValue(System.Windows.Controls.Border.CornerRadiusProperty, new CornerRadius(5));
            var label = new FrameworkElementFactory(typeof(ContentPresenter));
            label.SetValue(FrameworkElement.HorizontalAlignmentProperty, HorizontalAlignment.Center);
            label.SetValue(FrameworkElement.VerticalAlignmentProperty, VerticalAlignment.Center);
            surface.AppendChild(label);
            var template = new ControlTemplate(typeof(Button)) { VisualTree = surface };
            var hover = new Trigger { Property = UIElement.IsMouseOverProperty, Value = true };
            hover.Setters.Add(new Setter(System.Windows.Controls.Border.BackgroundProperty, Hover, "Surface"));
            template.Triggers.Add(hover);
            var disabled = new Trigger { Property = UIElement.IsEnabledProperty, Value = false };
            disabled.Setters.Add(new Setter(UIElement.OpacityProperty, 0.53, "Surface"));
            template.Triggers.Add(disabled);
            return template;
        }
    }

    internal sealed class WaddleDuck : Image
    {
        private const int Size = 40;
        private const int PoseCount = 11;
        private const int WalkPoses = 8;
        private static readonly int[] IdlePoses = { 0, 9, 10, 9 };
        private const int FaceCount = 5;
        private const int FaceWidth = 52;
        public const int DetectionsPerFood = 100;
        private static readonly uint[] Palette = { 0, 0x292923, 0xfffdf4, 0xc9c8b8, 0xffc94c,
                                                       0xd98a2d, 0xf59a36, 0xc56828, 0xffeb92, 0x70acb9 };
        private static readonly BitmapSource[,] Frames = ReadFrames();
        private int pose;
        private int breathTick, walking;
        private int expression = 2;

        public WaddleDuck()
        {
            Width = Height = 56;
            Source = Frames[expression, 0];
            Stretch = Stretch.Uniform;
            RenderOptions.SetBitmapScalingMode(this, BitmapScalingMode.NearestNeighbor);
            var clock = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(80) };
            clock.Tick += (sender, args) =>
            {
                if (walking > 0)
                {
                    pose = 1 + (WalkPoses * 2 - walking) % WalkPoses;
                    --walking;
                }
                else
                {
                    breathTick = (breathTick + 1) % 16;
                    pose = IdlePoses[breathTick / 4];
                }
                Source = Frames[expression, pose];
            };
            Loaded += (sender, args) => clock.Start();
            Unloaded += (sender, args) => clock.Stop();
        }

        public void SetFood(long points)
        {
            expression = points <= -6 ? 0 : points < 0 ? 1 : points < 6 ? 2 : points < 10 ? 3 : 4;
            walking = WalkPoses * 2;
            breathTick = 0;
            Source = Frames[expression, pose];
        }

        private static BitmapSource[,] ReadFrames()
        {
            using (var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("SignalRoute.DuckSprite"))
            using (var reader = new StreamReader(stream))
            {
                string[] sheet = reader.ReadToEnd().Split(new[] { '\r', '\n' }, StringSplitOptions.RemoveEmptyEntries);
                var rows = sheet.Where(row => row.Length == Size).ToArray();
                var masks = sheet.Where(row => row.Length == FaceWidth).ToArray();
                if (rows.Length != Size * PoseCount || masks.Length != FaceCount)
                    throw new InvalidDataException("Unexpected duck sprite dimensions.");

                var frames = new BitmapSource[FaceCount, PoseCount];
                for (int face = 0; face < FaceCount; ++face)
                {
                    for (int frame = 0; frame < PoseCount; ++frame)
                    {
                        var pixels = new byte[Size * Size * 4];
                        for (int y = 0; y < Size; ++y)
                        {
                            for (int x = 0; x < Size; ++x)
                            {
                                char pixel = rows[frame * Size + y][x];
                                if (pixel < '0' || pixel > '9')
                                    pixel = masks[face][pixel >= 'a' ? pixel - 'a' : 26 + pixel - 'A'];
                                if (pixel == '0') continue;
                                uint rgb = Palette[pixel - '0'];
                                int at = 4 * (y * Size + x);
                                pixels[at] = (byte)rgb;
                                pixels[at + 1] = (byte)(rgb >> 8);
                                pixels[at + 2] = (byte)(rgb >> 16);
                                pixels[at + 3] = 255;
                            }
                        }
                        frames[face, frame] = BitmapSource.Create(Size, Size, 96, 96, PixelFormats.Bgra32, null, pixels, Size * 4);
                        frames[face, frame].Freeze();
                    }
                }
                return frames;
            }
        }
    }
}
