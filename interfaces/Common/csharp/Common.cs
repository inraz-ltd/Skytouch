// What the C# samples and testers share: the SkyTouch devices in the network, JSON read strictly, the command line. .NET 8, no packages.
using System.Diagnostics;
using System.Globalization;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SkyTouch.Interfaces;

/// <summary>A SkyTouch in the network and its announcement: "GDL90": {"port"}, "RouteSync": {"http", "https", "path"}</summary>
public sealed record Device(string Address, JsonObject Said);

public static class SkyTouchFinder
{
    /// <summary>SkyTouch says where it is every 5 seconds, on UDP 63093</summary>
    /// <param name="part">only devices that have it ("GDL90", "RouteSync"); null: all</param>
    public static List<Device> Find(string? part, bool firstOnly, double seconds = 6)
    {
        var found = new List<Device>();
        using var udp = new UdpClient();
        udp.Client.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.ReuseAddress, true);
        udp.Client.Bind(new IPEndPoint(IPAddress.Any, 63093));
        var time = Stopwatch.StartNew();
        while (seconds - time.Elapsed.TotalSeconds is > 0 and var left)
        {
            if (!udp.Client.Poll(TimeSpan.FromSeconds(left), SelectMode.SelectRead))
                break;
            IPEndPoint? from = null;
            JsonObject? said;
            try { said = JsonNode.Parse(udp.Receive(ref from)) as JsonObject; }
            catch (System.Text.Json.JsonException) { continue; }        // another program's
            if (said?["App"]?.ToString() != "Skytouch" || (part != null && said[part] is null))
                continue;
            var address = from!.Address.ToString();
            if (found.Exists(d => d.Address == address && JsonNode.DeepEquals(d.Said, said)))       // two on one computer: their ports differ
                continue;
            found.Add(new Device(address, said));
            if (firstOnly)
                break;
        }
        return found;
    }

    /// <summary>Says where a stand-in for SkyTouch is, as SkyTouch does: to the network and to this computer</summary>
    public static void Announce(UdpClient udp, JsonObject said)
    {
        udp.EnableBroadcast = true;
        foreach (var to in new[] { IPAddress.Broadcast, IPAddress.Loopback })
        {
            try { udp.Send(Encoding.UTF8.GetBytes(said.ToJsonString()), new IPEndPoint(to, 63093)); }
            catch (SocketException) { }         // no network
        }
    }
}

/// <summary>JSON for the testers: exactly JSON, in UTF-8</summary>
public static class StrictJson
{
    /// <param name="bOnce">a key that comes twice is an error (else the last one counts)</param>
    /// <exception cref="FormatException">what is wrong</exception>
    public static JsonElement Parse(byte[] utf8, bool bOnce = false)
    {
        try
        {
            using var document = JsonDocument.Parse(utf8);
            Walk(document.RootElement, bOnce);
            return document.RootElement.Clone();
        }
        catch (JsonException e) { throw new FormatException(e.Message); }
        catch (InvalidOperationException) { throw new FormatException("a text that is not UTF-8, or half a character"); }
    }

    static void Walk(JsonElement v, bool bOnce)
    {
        if (v.ValueKind == JsonValueKind.String)
            v.GetString();
        else if (v.ValueKind == JsonValueKind.Array)
            foreach (var i in v.EnumerateArray())
                Walk(i, bOnce);
        else if (v.ValueKind == JsonValueKind.Object)
        {
            var names = new HashSet<string>();
            foreach (var p in v.EnumerateObject())
            {
                if (!names.Add(p.Name) && bOnce)
                    throw new FormatException($"the key \"{p.Name}\" comes twice");
                Walk(p.Value, bOnce);
            }
        }
    }

    /// <summary>A member; null when there is none, or v is no object. A JSON null is an element of its own</summary>
    public static JsonElement? Get(this JsonElement v, string name) => (v.ValueKind == JsonValueKind.Object && v.TryGetProperty(name, out var m)) ? m : null;
    public static JsonElement? Get(this JsonElement? v, string name) => v?.Get(name);
    public static string? Text(this JsonElement? v) => (v?.ValueKind == JsonValueKind.String) ? v.Value.GetString() : null;
    public static double? Number(this JsonElement? v) => (v?.ValueKind == JsonValueKind.Number) ? v.Value.GetDouble() : null;
    public static bool IsNull(this JsonElement? v) => v is null || v.Value.ValueKind == JsonValueKind.Null;
    public static IEnumerable<JsonElement> Items(this JsonElement? v) => (v?.ValueKind == JsonValueKind.Array) ? v.Value.EnumerateArray() : [];

    /// <summary>A number with six digits, as short as it goes</summary>
    public static string Short(double v) => double.IsInfinity(v) ? (v > 0 ? "inf" : "-inf") : v.ToString("G6", CultureInfo.InvariantCulture).ToLowerInvariant();

    /// <summary>A value in a message</summary>
    public static string Show(JsonElement? v) => v?.ValueKind switch
    {
        null => "null",
        JsonValueKind.Number => Short(v.Value.GetDouble()),
        JsonValueKind.Object => "an object",
        JsonValueKind.Array => "[" + string.Join(", ", v.Items().Select(i => Show(i))) + "]",
        JsonValueKind.String => Show(v.Text()!),
        _ => v.Value.GetRawText()
    };
    public static string Show(string text) => "\"" + string.Concat(text.Select(c => c switch
    {
        '"' or '\\' => "\\" + c,
        '\b' => "\\b", '\t' => "\\t", '\n' => "\\n", '\f' => "\\f", '\r' => "\\r",
        < ' ' => $"\\u{(int)c:x4}",
        _ => c.ToString()
    })) + "\"";
}

/// <summary>Wrong use of the program: the usage is shown</summary>
public sealed class UsageException(string message) : Exception(message);

public sealed class Arguments
{
    readonly Dictionary<string, string> values = [];
    readonly List<string> words = [];

    /// <param name="with">the options that have a value</param>
    /// <param name="flags">those that have none</param>
    public Arguments(string[] args, string[] with, string[] flags)
    {
        for (int i = 0; i < args.Length; i++)
        {
            if (flags.Contains(args[i]))
                values[args[i]] = "yes";
            else if (with.Contains(args[i]))
                values[args[i]] = (i + 1 < args.Length) ? args[++i] : throw new UsageException(args[i] + ": its value is missing");
            else if (args[i].Length > 1 && args[i][0] == '-')
                throw new UsageException("not known: " + args[i]);
            else
                words.Add(args[i]);
        }
    }
    public bool Has(string name) => values.ContainsKey(name);
    public string? Text(string name) => values.GetValueOrDefault(name);
    public int? Number(string name) => Text(name) is not string text ? null
        : int.TryParse(text, NumberStyles.None, null, out int n) ? n : throw new UsageException($"{name}: a number, not {text}");
    public double? Seconds => Text("--seconds") is not string text ? null
        : double.TryParse(text, NumberStyles.AllowDecimalPoint, CultureInfo.InvariantCulture, out double n) ? n : throw new UsageException($"--seconds: a number, not {text}");
    public string? Word(int i) => i < words.Count ? words[i] : null;

    /// <summary>Ctrl+C ends a tester, with its result</summary>
    public static CancellationToken EndOfTester()
    {
        var end = new CancellationTokenSource();
        Console.CancelKeyPress += (_, e) => { e.Cancel = true; end.Cancel(); };
        Console.OutputEncoding = new UTF8Encoding(false);
        return end.Token;
    }

    /// <summary>Runs the sample: 0 good, 1 it did not work, 2 wrong use</summary>
    public static int Run(string usage, Func<int> sample)
    {
        try { return sample(); }
        catch (UsageException e) { Console.Error.WriteLine(e.Message + "\n\n" + usage); return 2; }
        catch (Exception e) { Console.Error.WriteLine(e.Message); return 1; }
    }
}
