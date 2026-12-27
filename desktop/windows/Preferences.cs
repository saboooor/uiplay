using System.Text.Json;

namespace UiPlay.Desktop;

internal sealed record Preferences(string Name = "UiPlay", string DeviceId = "", int Volume = 100)
{
    public static readonly string Location = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "UiPlay", "receiver.json");

    public static Preferences Load(string path)
    {
        try
        {
            var value = JsonSerializer.Deserialize<Preferences>(File.ReadAllText(path)) ?? new();
            return value with
            {
                Name = value.Name is not null && Receiver.ValidName(value.Name) ? value.Name.Trim() : "UiPlay",
                DeviceId = value.DeviceId is { Length: 12 } && value.DeviceId.All(char.IsAsciiHexDigit) ? value.DeviceId : "",
                Volume = Math.Clamp(value.Volume, 0, 100)
            };
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        {
            return new();
        }
    }

    public bool Save(string path)
    {
        try
        {
            var directory = Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            var temporary = Path.Combine(directory.FullName, Path.GetRandomFileName());
            try
            {
                File.WriteAllText(temporary, JsonSerializer.Serialize(this));
                File.Move(temporary, path, true);
            }
            finally { File.Delete(temporary); }
            return true;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return false;
        }
    }
}
