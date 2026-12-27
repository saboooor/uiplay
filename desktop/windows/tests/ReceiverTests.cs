using Xunit;

namespace UiPlay.Desktop;

public class ReceiverTests
{
    [Fact]
    public void StoppedReceiverDoesNotReplayAudio()
    {
        using var receiver = new Receiver();
        var state = receiver.State();
        Assert.Equal(Playback.Stopped, state.Playback);
        Assert.False(state.Connected);
        Assert.Throws<ArgumentException>(() => receiver.Start("Living\0room", ""));
        Assert.Throws<InvalidOperationException>(() => receiver.Send(Transport.Toggle));
        Assert.Empty(receiver.Artwork(999));
        var output = new PcmSource(receiver);
        Assert.Equal(44100, output.WaveFormat.SampleRate);
        Assert.Equal(2, output.WaveFormat.Channels);
        var pcm = Enumerable.Repeat((byte)0xff, 34).ToArray();
        Assert.Equal(32, output.Read(pcm.AsSpan(1, 32)));
        Assert.Equal(0xff, pcm[0]);
        Assert.Equal(0xff, pcm[^1]);
        Assert.All(pcm[1..^1], sample => Assert.Equal(0, sample));
        receiver.Stop();
        receiver.Stop();
    }

    [Fact]
    public void NativeHandleRejectsCallsAfterDisposal()
    {
        var receiver = new Receiver();
        receiver.Dispose();
        Assert.Throws<ObjectDisposedException>(() => receiver.State());
    }

    [Fact]
    public void MetadataRetainsUtf8AndFullWidthRevisions()
    {
        var state = Snapshot.Parse("""
            {"playback":"playing","title":"Montréal","can_control":true,
             "audio_revision":18446744073709551615,"artwork_revision":42,"position_ms":1200}
            """);
        Assert.Equal(Playback.Playing, state.Playback);
        Assert.True(state.Connected);
        Assert.Equal("Montréal", state.Title);
        Assert.True(state.CanControl);
        Assert.Equal(ulong.MaxValue, state.AudioRevision);
        Assert.Equal(42ul, state.ArtworkRevision);
        Assert.Equal(1200ul, state.PositionMs);
    }

    [Fact]
    public void PreferencesAreReplacedAtomicallyAndRecoverFromInvalidInput()
    {
        var temp = Directory.CreateTempSubdirectory();
        try
        {
            var path = Path.Combine(temp.FullName, "test", "receiver.json");
            var prefs = new Preferences("Desk 🎧", "020012345678", 30);
            Assert.True(prefs.Save(path));
            Assert.Equal(prefs, Preferences.Load(path));
            Assert.True((prefs with { Volume = 175, DeviceId = "bad" }).Save(path));
            Assert.Equal(prefs with { Volume = 100, DeviceId = "" }, Preferences.Load(path));
            File.WriteAllText(path, "{");
            Assert.Equal(new Preferences(), Preferences.Load(path));
            Assert.False(Receiver.ValidName(new string('é', 26)));
        }
        finally { temp.Delete(true); }
    }
}
