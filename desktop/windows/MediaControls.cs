using Windows.Media;

namespace UiPlay.Desktop;

internal sealed class MediaControls : IDisposable
{
    private readonly SystemMediaTransportControls controls;
    private readonly Action<SystemMediaTransportControlsButton> pressed;

    public MediaControls(nint window, Action<SystemMediaTransportControlsButton> pressed)
    {
        this.pressed = pressed;
        controls = SystemMediaTransportControlsInterop.GetForWindow(window);
        controls.ButtonPressed += OnButton;
    }

    private void OnButton(SystemMediaTransportControls sender, SystemMediaTransportControlsButtonPressedEventArgs args)
        => pressed(args.Button);

    public void Update(Snapshot? old, Snapshot? view)
    {
        if (view?.Connected != true)
        {
            controls.IsEnabled = false;
            controls.PlaybackStatus = MediaPlaybackStatus.Closed;
            controls.DisplayUpdater.ClearAll();
            controls.DisplayUpdater.Update();
            return;
        }
        var playing = view.Playback == Playback.Playing;
        if (old?.Playback != view.Playback || old.CanControl != view.CanControl)
        {
            controls.IsEnabled = true;
            controls.IsStopEnabled = true;
            controls.IsPreviousEnabled = controls.IsNextEnabled = view.CanControl;
            controls.IsPlayEnabled = view.CanControl && !playing;
            controls.IsPauseEnabled = view.CanControl && playing;
            controls.PlaybackStatus = playing ? MediaPlaybackStatus.Playing : MediaPlaybackStatus.Paused;
        }
        if (old?.Connected != true || old.Title != view.Title || old.Artist != view.Artist || old.Album != view.Album)
        {
            var info = controls.DisplayUpdater;
            info.Type = MediaPlaybackType.Music;
            info.MusicProperties.Title = view.Title.Length == 0 ? "AirPlay audio" : view.Title;
            info.MusicProperties.Artist = view.Artist;
            info.MusicProperties.AlbumTitle = view.Album;
            info.Update();
        }
        if (old?.DurationMs != view.DurationMs || old.PositionMs / 1000 != view.PositionMs / 1000)
        {
            var duration = TimeSpan.FromMilliseconds((double)view.DurationMs);
            controls.UpdateTimelineProperties(new SystemMediaTransportControlsTimelineProperties
            {
                EndTime = duration,
                MaxSeekTime = duration,
                Position = TimeSpan.FromMilliseconds((double)Math.Min(view.PositionMs, view.DurationMs))
            });
        }
    }

    public void Dispose()
    {
        try
        {
            controls.ButtonPressed -= OnButton;
            controls.IsEnabled = false;
        }
        catch (System.Runtime.InteropServices.COMException) { /* Session already disconnected. */ }
    }
}
