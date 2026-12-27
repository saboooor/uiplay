using Microsoft.UI;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using System.Runtime.InteropServices;
using Windows.Graphics;
using Windows.Media;
using Windows.Storage.Streams;

namespace UiPlay.Desktop;

internal sealed partial class MainWindow : Window
{
    private readonly DispatcherQueueTimer render;
    private readonly DispatcherQueueTimer save;
    private readonly TextBox name = new() { Header = "Receiver name", HorizontalAlignment = HorizontalAlignment.Stretch };
    private readonly TextBlock heading = Text("UiPlay", 34);
    private readonly TextBlock subtitle = Text("", 17);
    private readonly TextBlock detail = Text("");
    private readonly TextBlock warning = Text("");
    private readonly TextBlock elapsed = Text("");
    private readonly Slider volume = new() { Minimum = 0, Maximum = 100, StepFrequency = 1, Header = "Local volume" };
    private readonly ProgressBar progress = new() { Maximum = 1 };
    private readonly Image artwork = new() { Width = 184, Height = 184, Stretch = Stretch.UniformToFill };
    private readonly BitmapImage logo = new(new Uri("ms-appx:///Assets/UiPlay.png"));
    private readonly Button listen = new() { Content = "Start receiver", Padding = new Thickness(24, 12, 24, 12) };
    private readonly Button previous = MediaButton(Symbol.Previous, "Previous track");
    private readonly Button toggle = MediaButton(Symbol.Play, "Play");
    private readonly Button next = MediaButton(Symbol.Next, "Next track");
    private readonly StackPanel player = new() { Spacing = 10 };
    private readonly StackPanel transport = new() { Orientation = Orientation.Horizontal, Spacing = 16 };
    private Preferences preferences = Preferences.Load(Preferences.Location);
    private ListeningSession? session;
    private MediaControls? media;
    private bool mediaUnavailable;
    private Presentation? current;
    private bool sending;
    private bool closed;

    public MainWindow()
    {
        Title = "UiPlay";
        AppWindow.Resize(new SizeInt32(560, 800));
        heading.FontWeight = Microsoft.UI.Text.FontWeights.SemiBold;
        detail.Opacity = 0.8;
        detail.MaxLines = subtitle.MaxLines = heading.MaxLines = 2;
        warning.Foreground = new SolidColorBrush(Colors.LightPink);
        transport.HorizontalAlignment = HorizontalAlignment.Center;
        transport.Children.Add(previous);
        transport.Children.Add(toggle);
        transport.Children.Add(next);
        player.Children.Add(progress);
        player.Children.Add(elapsed);
        player.Children.Add(transport);
        player.Children.Add(volume);
        listen.HorizontalAlignment = HorizontalAlignment.Center;
        if (Application.Current.Resources.TryGetValue("AccentButtonStyle", out var accent))
            listen.Style = (Style)accent;
        name.Text = preferences.Name;
        volume.Value = preferences.Volume;
        AutomationProperties.SetName(progress, "Track progress");

        var column = new StackPanel
        {
            MaxWidth = 440,
            Margin = new Thickness(26),
            Spacing = 16,
            VerticalAlignment = VerticalAlignment.Center,
            Children =
            {
                new Border { CornerRadius = new CornerRadius(20), Child = artwork, HorizontalAlignment = HorizontalAlignment.Center },
                heading, subtitle, name, detail, player, listen, warning
            }
        };
        var gradient = new LinearGradientBrush { StartPoint = new(0, 0), EndPoint = new(0.8, 1) };
        gradient.GradientStops.Add(new GradientStop { Color = ColorHelper.FromArgb(255, 49, 32, 65), Offset = 0 });
        gradient.GradientStops.Add(new GradientStop { Color = ColorHelper.FromArgb(255, 12, 12, 15), Offset = 0.8 });
        Content = new ScrollViewer
        {
            RequestedTheme = ElementTheme.Dark,
            Background = gradient,
            Content = column,
            HorizontalContentAlignment = HorizontalAlignment.Stretch,
            VerticalContentAlignment = VerticalAlignment.Center
        };

        render = DispatcherQueue.CreateTimer();
        render.Interval = TimeSpan.FromMilliseconds(125);
        render.Tick += (_, _) => Refresh();
        save = DispatcherQueue.CreateTimer();
        save.IsRepeating = false;
        save.Interval = TimeSpan.FromMilliseconds(350);
        save.Tick += (_, _) => SavePreferences();
        volume.ValueChanged += (_, args) =>
        {
            preferences = preferences with { Volume = (int)Math.Round(args.NewValue) };
            session?.SetVolume(preferences.Volume);
            save.Start();
        };
        listen.Click += (_, _) => StartOrStop();
        name.KeyDown += (_, args) =>
        {
            if (args.Key == Windows.System.VirtualKey.Enter && session is null) StartOrStop();
        };
        previous.Click += (_, _) => Send(Transport.Previous);
        next.Click += (_, _) => Send(Transport.Next);
        toggle.Click += (_, _) => Send(Transport.Toggle);
        Closed += (_, _) => Shutdown();
        ShowIdle(null);
    }

    private static TextBlock Text(string text, double size = 15) => new()
    {
        Text = text,
        FontSize = size,
        TextAlignment = TextAlignment.Center,
        TextWrapping = TextWrapping.Wrap,
        TextTrimming = TextTrimming.CharacterEllipsis
    };

    private static Button MediaButton(Symbol icon, string label)
    {
        var button = new Button { Width = 54, Height = 48, Content = new SymbolIcon(icon) };
        AutomationProperties.SetName(button, label);
        ToolTipService.SetToolTip(button, label);
        return button;
    }

    private void SavePreferences()
    {
        save.Stop();
        if (!preferences.Save(Preferences.Location))
            ShowWarning("Could not save preferences. Your changes apply to this session.");
    }

    private void ShowWarning(string? message)
    {
        warning.Text = message ?? "";
        warning.Visibility = string.IsNullOrEmpty(message) ? Visibility.Collapsed : Visibility.Visible;
    }

    private void StartOrStop()
    {
        if (session != null)
        {
            session.Stop();
            listen.Content = "Stopping…";
            listen.IsEnabled = false;
            return;
        }
        if (!Receiver.ValidName(name.Text))
        {
            ShowWarning("Use 1–50 UTF-8 bytes without control characters.");
            return;
        }
        name.Text = name.Text.Trim();
        preferences = preferences with { Name = name.Text };
        try
        {
            session = new ListeningSession(preferences);
            ShowWarning(null);
            heading.Text = "Starting receiver…";
            subtitle.Text = name.Text;
            name.Visibility = detail.Visibility = Visibility.Collapsed;
            listen.Content = "Stop receiver";
            render.Start();
        }
        catch (Exception error)
        {
            ShowWarning($"Could not open the receiver. {error.Message}");
        }
    }

    private void ShowIdle(string? message)
    {
        current = null;
        sending = false;
        heading.Text = "UiPlay";
        subtitle.Text = "Receive AirPlay audio on this computer.";
        detail.Text = "Anyone on the local network can send audio. Use a trusted network.";
        artwork.Source = logo;
        name.Visibility = detail.Visibility = Visibility.Visible;
        player.Visibility = Visibility.Collapsed;
        listen.Content = "Start receiver";
        listen.IsEnabled = true;
        ShowWarning(message);
    }

    private void Refresh()
    {
        if (session is null) return;
        if (session.Completion.IsCompleted)
        {
            render.Stop();
            var finished = session;
            session = null;
            UpdateMedia(null);
            finished.Dispose();
            ShowIdle(finished.Completion.Result);
            return;
        }
        var update = session.Latest;
        if (session.Stopping || update is null || update == current) return;
        var view = update.State;
        var old = current?.State;
        UpdateMedia(view);
        current = update;
        if (old?.Error != view.Error || old?.AudioRevision != view.AudioRevision) ShowWarning(view.Error);
        if (old == null)
        {
            preferences = preferences with { DeviceId = view.DeviceId };
            SavePreferences();
        }
        if (old?.ArtworkRevision != view.ArtworkRevision) ShowArtwork(update);
        player.Visibility = view.Connected ? Visibility.Visible : Visibility.Collapsed;
        detail.Visibility = Visibility.Visible;
        if (!view.Connected)
        {
            heading.Text = "Ready for AirPlay";
            subtitle.Text = $"Select {view.Name} in AirPlay on a device on the same network.";
            detail.Text = $"Listening on port {view.Port}";
            return;
        }

        heading.Text = view.Title.Length != 0 ? view.Title :
            view.Playback == Playback.Connected ? "Connecting…" : "AirPlay audio";
        subtitle.Text = string.Join(" · ", new[] { view.Artist, view.Album }.Where(text => text.Length != 0));
        detail.Text = view.Playback == Playback.Paused ? "Paused" :
            view.CanControl ? "" : "Control playback on the sending device.";
        if (detail.Text.Length == 0) detail.Visibility = Visibility.Collapsed;
        progress.Visibility = elapsed.Visibility = view.DurationMs > 0 ? Visibility.Visible : Visibility.Collapsed;
        progress.Value = view.DurationMs == 0 ? 0 : Math.Min(1, (double)view.PositionMs / view.DurationMs);
        elapsed.Text = $"{Clock(view.PositionMs)} / {Clock(view.DurationMs)}";
        if (old?.Playback != view.Playback)
        {
            var playing = view.Playback == Playback.Playing;
            toggle.Content = new SymbolIcon(playing ? Symbol.Pause : Symbol.Play);
            AutomationProperties.SetName(toggle, playing ? "Pause" : "Play");
            ToolTipService.SetToolTip(toggle, playing ? "Pause" : "Play");
        }
        previous.IsEnabled = next.IsEnabled = toggle.IsEnabled = view.CanControl && !sending;
    }

    private static string Clock(ulong ms) => ms >= 3_600_000
        ? $"{ms / 3_600_000}:{ms / 60_000 % 60:00}:{ms / 1000 % 60:00}"
        : $"{ms / 60_000}:{ms / 1000 % 60:00}";

    private async void ShowArtwork(Presentation update)
    {
        artwork.Source = logo;
        if (update.Artwork.Length == 0) return;
        try
        {
            using var stream = new InMemoryRandomAccessStream();
            using var writer = new DataWriter(stream);
            writer.WriteBytes(update.Artwork);
            await writer.StoreAsync();
            writer.DetachStream();
            stream.Seek(0);
            var bitmap = new BitmapImage { DecodePixelWidth = 480 };
            await bitmap.SetSourceAsync(stream);
            if (!closed && current?.Artwork == update.Artwork) artwork.Source = bitmap;
        }
        catch (Exception) { /* Keep the logo if a sender supplied invalid artwork. */ }
    }

    private void UpdateMedia(Snapshot? view)
    {
        if (mediaUnavailable) return;
        try
        {
            if (view?.Connected == true)
            {
                media ??= new MediaControls(WinRT.Interop.WindowNative.GetWindowHandle(this),
                    button => DispatcherQueue.TryEnqueue(() => OnMediaKey(button)));
            }
            media?.Update(current?.State, view);
        }
        catch (Exception error) when (error is COMException or NotSupportedException or InvalidOperationException)
        {
            // A Windows edition without media controls can still play audio.
            mediaUnavailable = true;
            media?.Dispose();
            media = null;
        }
    }

    private void OnMediaKey(SystemMediaTransportControlsButton button)
    {
        if (closed || session == null || session.Stopping) return;
        var playing = current?.State.Playback == Playback.Playing;
        switch (button)
        {
            case SystemMediaTransportControlsButton.Stop: StartOrStop(); break;
            case SystemMediaTransportControlsButton.Previous: Send(Transport.Previous); break;
            case SystemMediaTransportControlsButton.Next: Send(Transport.Next); break;
            case SystemMediaTransportControlsButton.Play when !playing:
            case SystemMediaTransportControlsButton.Pause when playing: Send(Transport.Toggle); break;
        }
    }

    private async void Send(Transport action)
    {
        if (sending || session == null || session.Stopping || current?.State.CanControl != true) return;
        var active = session;
        var revision = current.State.AudioRevision;
        sending = true;
        previous.IsEnabled = next.IsEnabled = toggle.IsEnabled = false;
        ShowWarning(null);
        try { await active.SendAsync(action); }
        catch (Exception error)
        {
            if (!closed && active == session && revision == current?.State.AudioRevision)
                ShowWarning(error.Message);
        }
        finally
        {
            if (!closed && active == session)
            {
                sending = false;
                previous.IsEnabled = next.IsEnabled = toggle.IsEnabled = current?.State.CanControl == true;
            }
        }
    }

    private void Shutdown()
    {
        closed = true;
        render.Stop();
        if (save.IsRunning) SavePreferences();
        try { media?.Dispose(); }
        finally { session?.Dispose(); }
    }
}
