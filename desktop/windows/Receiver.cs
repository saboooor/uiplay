using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using Microsoft.Win32.SafeHandles;
using NAudio.Wave;

namespace UiPlay.Desktop;

internal enum Playback { Stopped, Listening, Connected, Playing, Paused }
internal enum Transport : uint { Previous, Toggle, Next }

internal sealed record Snapshot(
    Playback Playback, string Name, ushort Port, string DeviceId,
    string Title, string Artist, string Album, ulong PositionMs, ulong DurationMs,
    ulong ArtworkRevision, ulong AudioRevision, bool CanControl, string? Error)
{
    public bool Connected => Playback is Playback.Connected or Playback.Playing or Playback.Paused;

    private static readonly JsonSerializerOptions Options = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.SnakeCaseLower,
        Converters = { new JsonStringEnumConverter<Playback>(JsonNamingPolicy.SnakeCaseLower, false) }
    };

    public static Snapshot Parse(string json) =>
        JsonSerializer.Deserialize<Snapshot>(json, Options) ?? throw new InvalidDataException("Missing playback state.");
}

// SafeHandle keeps the native object alive during overlapping DACP, audio and
// shutdown calls. All C strings are owned by the caller. See core/include/uiplay.h.
internal sealed class Receiver : SafeHandleZeroOrMinusOneIsInvalid
{
    private const string Library = "uiplay_core";

    public Receiver() : base(true)
    {
        SetHandle(uiplay_receiver_new());
        if (IsInvalid) throw new InvalidOperationException("Cannot create the receiver.");
    }

    public void Start(string name, string deviceId)
    {
        name = name.Trim();
        if (!ValidName(name)) throw new ArgumentException("Choose a name of 1–50 UTF-8 bytes without control characters.");
        Check(uiplay_start(this, name, deviceId));
    }

    public static bool ValidName(string text)
    {
        text = text.Trim();
        return Encoding.UTF8.GetByteCount(text) is > 0 and <= 50 && !text.Any(char.IsControl);
    }

    public void Stop() => Check(uiplay_stop(this));
    public void Send(Transport command) => Check(uiplay_control(this, command));
    public Snapshot State() => Snapshot.Parse(TakeString(uiplay_snapshot(this)));

    public int Read(Span<byte> buffer) => buffer.IsEmpty ? 0 :
        checked((int)uiplay_read_pcm(this, ref MemoryMarshal.GetReference(buffer), (nuint)buffer.Length));

    public byte[] Artwork(ulong revision)
    {
        if (revision == 0) return [];
        var size = uiplay_artwork(this, revision, null, 0);
        if (size is 0 or > 4 * 1024 * 1024) return [];
        var image = new byte[(int)size];
        return uiplay_artwork(this, revision, image, size) == size ? image : [];
    }

    protected override bool ReleaseHandle()
    {
        uiplay_receiver_free(handle);
        return true;
    }

    private static void Check(nint error)
    {
        if (error != 0) throw new InvalidOperationException(TakeString(error));
    }

    private static string TakeString(nint pointer)
    {
        if (pointer == 0) throw new InvalidDataException("No response from the receiver.");
        try { return Marshal.PtrToStringUTF8(pointer)!; }
        finally { uiplay_string_free(pointer); }
    }

    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
    private static extern nint uiplay_receiver_new();

    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
    private static extern void uiplay_receiver_free(nint receiver);

    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
    private static extern void uiplay_string_free(nint value);

    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
    private static extern nint uiplay_start(Receiver receiver,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string name, [MarshalAs(UnmanagedType.LPUTF8Str)] string deviceId);

    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
    private static extern nint uiplay_stop(Receiver receiver);

    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
    private static extern nint uiplay_control(Receiver receiver, Transport command);

    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
    private static extern nint uiplay_snapshot(Receiver receiver);

    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
    private static extern nuint uiplay_read_pcm(Receiver receiver, ref byte buffer, nuint capacity);

    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
    private static extern nuint uiplay_artwork(Receiver receiver, ulong revision, [Out] byte[]? buffer, nuint capacity);
}

internal sealed class PcmSource(Receiver receiver) : IWaveProvider
{
    public WaveFormat WaveFormat { get; } = new(44100, 16, 2);
    public volatile float Gain = 1;

    public int Read(Span<byte> buffer)
    {
        // A short read is a temporary underrun, not the end of the stream.
        var count = 0;
        while (count < buffer.Length)
        {
            var read = receiver.Read(buffer[count..]);
            if (read == 0) break;
            count += read;
        }
        buffer[count..].Clear();
        var gain = Gain;
        if (gain != 1)
        {
            foreach (ref var sample in MemoryMarshal.Cast<byte, short>(buffer[..count]))
                sample = (short)(sample * gain);
        }
        return buffer.Length;
    }
}
