using NAudio.Wave;

namespace UiPlay.Desktop;

internal sealed record Presentation(Snapshot State, byte[] Artwork);

// A single worker owns receiver and device transitions. The window reads just
// the latest presentation, so minimizing it never queues unbounded UI work.
internal sealed class ListeningSession : IDisposable
{
    private readonly CancellationTokenSource stop = new();
    private readonly Receiver receiver = new();
    private readonly PcmSource source;
    private volatile Presentation? latest;

    public Presentation? Latest => latest;
    public Task<string?> Completion { get; }
    public bool Stopping => stop.IsCancellationRequested;

    public ListeningSession(Preferences prefs)
    {
        source = new PcmSource(receiver) { Gain = prefs.Volume / 100f };
        Completion = Task.Run(() => Listen(prefs));
    }

    public void SetVolume(int volume) => source.Gain = volume / 100f;
    public void Stop() => stop.Cancel();
    public Task SendAsync(Transport command) => Task.Run(() => receiver.Send(command));

    private async Task<string?> Listen(Preferences prefs)
    {
        try
        {
            using (receiver)
                await Play(prefs).ConfigureAwait(false);
            return null;
        }
        catch (OperationCanceledException) when (Stopping) { return null; }
        catch (Exception error) { return $"Could not run the receiver. {error.Message}"; }
    }

    private async Task Play(Preferences prefs)
    {
        WasapiPlayer? output = null;
        try
        {
            receiver.Start(prefs.Name, prefs.DeviceId);
            while (!Stopping)
            {
                var view = receiver.State();
                var previous = latest;
                if (view.Playback != Playback.Playing || previous?.State.AudioRevision != view.AudioRevision)
                {
                    output?.Dispose();
                    output = null;
                }
                if (view.Playback == Playback.Playing && output is null)
                {
                    output = await new WasapiPlayerBuilder()
                        .WithDefaultDeviceStreamRouting()
                        .WithLatency(80)
                        .BuildAsync().ConfigureAwait(false);
                    stop.Token.ThrowIfCancellationRequested();
                    output.Init(source);
                    output.Play();
                }
                if (output?.PlaybackState == PlaybackState.Stopped)
                    throw new InvalidOperationException("Playback stopped. Check the default sound output and start again.");

                if (previous?.State != view)
                {
                    var cover = previous?.State.ArtworkRevision == view.ArtworkRevision
                        ? previous.Artwork : receiver.Artwork(view.ArtworkRevision);
                    latest = new Presentation(view, cover);
                }
                await Task.Delay(125, stop.Token).ConfigureAwait(false);
            }
        }
        finally
        {
            try { output?.Dispose(); }
            finally { receiver.Stop(); }
        }
    }

    // The worker never waits for the window. Join it when the last window
    // closes so a sound device callback cannot outlive the native handle.
    public void Dispose()
    {
        Stop();
        try { Completion.GetAwaiter().GetResult(); }
        finally { stop.Dispose(); }
    }
}
