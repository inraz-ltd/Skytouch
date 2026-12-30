// Tester of GDL90 senders: listens in the place of SkyTouch and says what is wrong with what comes.
// https://skytouch.app/external-interfaces#gdl90
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using SkyTouch.Interfaces;
using static System.FormattableString;
using static SkyTouch.Interfaces.StrictJson;

const string usage = """
      dotnet run --project csharp-tester -- [--port 4000] [--seconds 30] [--verbose]

    SkyTouch on the same computer has port 4000 already: close it, or use another port here and in your sender. The tester announces
    itself on UDP 63093 as SkyTouch does. GDL90 has no answers, so a SkyTouch itself is tried with the sample and looked at.
    Exit code 0: messages came and no fault was found.
    """;

return Arguments.Run(usage, () =>
{
    var a = new Arguments(args, ["--port", "--seconds"], ["--verbose"]);
    if (a.Word(0) is string word)
        throw new UsageException("not known: " + word);
    int port = a.Number("--port") ?? 4000;
    double seconds = a.Seconds ?? 30;
    var end = Arguments.EndOfTester();
    using var s = new Socket(AddressFamily.InterNetwork, SocketType.Dgram, ProtocolType.Udp);
    try { s.Bind(new IPEndPoint(IPAddress.Any, port)); }
    catch (SocketException e) { throw new Exception($"UDP port {port} is taken (a SkyTouch on this computer?): {e.Message}"); }
    Console.WriteLine($"Listening on UDP port {port} for {Short(seconds)} seconds");

    var tester = new Tester(a.Has("--verbose"));
    using var announcer = new UdpClient(AddressFamily.InterNetwork);
    var said = new JsonObject { ["App"] = "Skytouch", ["GDL90"] = new JsonObject { ["port"] = port } };
    var time = Stopwatch.StartNew();
    double told = -9;
    var data = new byte[65536];
    while (time.Elapsed.TotalSeconds < seconds && !end.IsCancellationRequested)
    {
        if (time.Elapsed.TotalSeconds - told > 5)
        {
            told = time.Elapsed.TotalSeconds;
            SkyTouchFinder.Announce(announcer, said);
        }
        if (!s.Poll(TimeSpan.FromSeconds(0.5), SelectMode.SelectRead))
            continue;
        int n;
        try { n = s.Receive(data); }
        catch (SocketException) { continue; }
        tester.Datagram(data[..n], time.Elapsed.TotalSeconds);
    }
    return tester.End(time.Elapsed.TotalSeconds);
});

sealed class Tester(bool bVerbose)
{
    static readonly string[] symbols = ["airport", "vor", "dme", "ndb", "waypoint", "ifr", "vfr", "user"], kinds = ["polyline", "polygon", "points", "symbol"];
    static readonly Dictionary<byte, string> names = new()
    {
        [Gdl90.HeartbeatId] = "Heartbeat", [Gdl90.OwnshipId] = "Ownship Report", [Gdl90.TrafficId] = "Traffic Report",
        [Gdl90.GeoAltitudeId] = "Geometric Altitude", [Gdl90.DrawingId] = "SkyTouch Drawing", [Gdl90.ForeFlightId] = "ForeFlight"
    };
    static readonly Dictionary<byte, int> lengths = new() { [Gdl90.HeartbeatId] = 7, [Gdl90.OwnshipId] = 28, [Gdl90.TrafficId] = 28, [Gdl90.GeoAltitudeId] = 5 };

    /// <summary>A drawing's text on its way</summary>
    sealed class Text(int number, uint crc, int count)
    {
        public readonly int number = number, count = count;
        public readonly uint crc = crc;
        public readonly SortedDictionary<int, byte[]> parts = [];
        public readonly List<double> rounds = [];           // when its first part came
        public bool bJudged;
        public double last, ttl = 60;
    }
    readonly HashSet<string> faultKinds = [], hintKinds = [];
    readonly SortedDictionary<string, List<double>> times = new(StringComparer.Ordinal);
    readonly List<Text> texts = [];
    int faults, goodTexts;

    void Fault(string text)
    {
        faults++;
        if (faultKinds.Add(text))
            Console.WriteLine("FAULT  " + text);
    }
    void Hint(string text)
    {
        if (hintKinds.Add(text))
            Console.WriteLine("hint   " + text);
    }

    public void Datagram(byte[] data, double now)
    {
        if (!Gdl90.TryUnframe(data, out var m, out var wrong))
        {
            Fault(wrong);
            return;
        }
        byte kind = m[0];
        bool bKnown = names.TryGetValue(kind, out var name), bAttitude = kind == Gdl90.ForeFlightId && m.Length > 1 && m[1] == 1;
        name ??= $"id 0x{kind:X2}";
        if (kind == Gdl90.ForeFlightId && m.Length > 1)
            name += m[1] switch { 0 => " ID", 1 => " AHRS", _ => " sub id " + m[1] };
        if (!times.TryGetValue(name, out var came))
            times[name] = came = [];
        came.Add(now);
        if (lengths.TryGetValue(kind, out int length) && m.Length != length)
            Fault($"{name}: {m.Length} bytes, it has {length}");
        else if (kind is Gdl90.OwnshipId or Gdl90.TrafficId)
            Report(name, m, kind == Gdl90.OwnshipId);
        else if (bAttitude)
            Ahrs(m);
        else if (kind == Gdl90.DrawingId)
            Part(m, now);
        else if (!bKnown)
            Hint(name + ": SkyTouch does not use it");
    }

    void Report(string name, byte[] m, bool bOwn)
    {
        var a = Gdl90.ReadReport(m, out int trackKind);
        if (bVerbose)
        {
            static string Known(double? v) => (v == null) ? "--" : Invariant($"{v:F0}");
            Console.WriteLine(Invariant($"       {name} {a.Address:X6} {a.Callsign,-8} {a.Lat:F5} {a.Lng:F5} {Known(a.AltFt)} ft {Known(a.SpeedKt)} kt {Math.Round(a.TrackDeg):000}"));
        }
        if (Math.Abs(a.Lat) > 90)
            Fault(Invariant($"{name}: latitude {a.Lat:F3}"));
        if (a.Lat == 0 && a.Lng == 0)
            Fault(name + ": position 0 N 0 E: send no report without a position");
        if (a.AltFt == null)
            Hint($"{name}: the altitude is \"not known\" (0xFFF): {(bOwn ? "no altitude and no airspace alerts in SkyTouch" : "SkyTouch warns of this aircraft by its distance alone")}");
        if (a.SpeedKt == null)
            Hint(name + ": the speed is \"not known\": SkyTouch takes 0 kt");
        if (trackKind is 0 or 2)
            Hint(name + ": the track is not marked as a true track: SkyTouch takes it as one");
        if (!bOwn && a.Address == 0)
            Fault(name + ": address 0: aircraft are told apart by it");
    }

    void Ahrs(byte[] m)
    {
        if (m.Length != 12)
        {
            Fault($"ForeFlight AHRS: {m.Length} bytes, it has 12");
            return;
        }
        var a = Gdl90.ReadAhrs(m);
        static string Known(double? v) => (v == null) ? "--" : Invariant($"{v:F1}");
        if (bVerbose)
            Console.WriteLine($"       AHRS roll {Known(a.Roll)} pitch {Known(a.Pitch)} heading {Known(a.Heading)}");
        foreach (var (what, v, limit) in new[] { ("roll", a.Roll, 180), ("pitch", a.Pitch, 90), ("heading", a.Heading, 360) })
            if (Math.Abs(v ?? 0) > limit)
                Fault($"ForeFlight AHRS: {what} {Known(v)} (in tenths of a degree)");
        if (a.Magnetic)
            Hint("ForeFlight AHRS: a magnetic heading: SkyTouch takes it as a true one");
    }

    void Part(byte[] m, double now)
    {
        int Big2(int at) => m[at] << 8 | m[at + 1];
        if (m.Length < 14) { Fault("Drawing: shorter than its 13 byte head and one byte of text"); return; }
        int number = Big2(3), index = Big2(5), count = Big2(7);
        uint crc = (uint)Big2(9) << 16 | (uint)Big2(11);
        if (m[1] != 1 || m[2] != 1) { Fault($"Drawing: sub id {m[1]} version {m[2]}, they are 1 and 1"); return; }
        if (count is < 1 or > 512 || index >= count) { Fault($"Drawing: part {index} of {count}"); return; }
        if (m.Length - 13 > Gdl90.DrawingPart) { Fault($"Drawing: a part of {m.Length - 13} bytes, at most 1024"); return; }
        int at = texts.FindIndex(o => o.number == number);
        if (at < 0 || texts[at].crc != crc || texts[at].count != count)
        {
            if (at >= 0 && now - texts[at].last < 30)
                Fault($"Drawing: text number {number} used for another text: a new text needs a new number");
            if (texts.Exists(o => o.crc == crc && o.number != number))
                Hint("Drawing: the same text comes with a new number: keep the number, then lost parts complete each other");
            var one = new Text(number, crc, count);
            if (at >= 0)
                texts[at] = one;
            else
            {
                at = texts.Count;
                texts.Add(one);
            }
        }
        var t = texts[at];
        t.last = now;
        if (index == 0)
            t.rounds.Add(now);
        t.parts[index] = m[13..];
        if (t.parts.Count < count || t.bJudged)
            return;
        t.bJudged = true;
        byte[] all = [.. t.parts.Values.SelectMany(p => p)];
        uint right = Gdl90.Crc32(all);
        if (right != crc)
            Fault($"Drawing: CRC-32 0x{crc:X8}, the text has 0x{right:X8}");
        else
            Judge(all, t);
    }

    void Judge(byte[] all, Text t)
    {
        JsonElement v;
        try { v = Parse(all); }
        catch (FormatException e)
        {
            Fault("Drawing: not JSON in UTF-8: " + e.Message);
            return;
        }
        int before = faults;
        foreach (var c in (v.ValueKind == JsonValueKind.Array) ? v.EnumerateArray().ToArray() : [v])
            Command(c, t);
        if (faults > before)
            return;
        goodTexts++;
        Console.WriteLine($"       a good drawing text: {all.Length} bytes, {t.count} part(s)");
    }

    void Command(JsonElement c, Text t)
    {
        if (c.ValueKind != JsonValueKind.Object) { Fault("Drawing: a command is a JSON object"); return; }
        var what = c.Get("command");
        if (what.Text() == "removeAll")
            return;
        if (what.Text() != "draw") { Fault($"Drawing: command {Show(what)}: only draw and removeAll are taken here"); return; }
        string? name = c.Get("drawing") is null ? "button" : c.Get("drawing").Text(), kind = c.Get("kind") is null ? "polyline" : c.Get("kind").Text();
        if (name == null || !Regex.IsMatch(name, @"\A[A-Za-z0-9_.\-]{1,40}\z"))
            Fault($"Drawing: the name {Show(c.Get("drawing"))}: 1 to 40 of A-Z a-z 0-9 _ . -");
        string of = $"Drawing \"{name ?? Show(c.Get("drawing"))}\": ";
        if (!kinds.Contains(kind))
            Fault($"{of}kind {Show(c.Get("kind"))}: one of {string.Join(", ", kinds)}");
        if (c.Get("color") is JsonElement color && !Regex.IsMatch(c.Get("color").Text() ?? "", @"\A#[0-9a-fA-F]{6}\z"))
            Fault($"{of}color {Show(color)}: \"#rrggbb\"");
        foreach (var (key, low, high) in new[] { ("widthPx", 1, 20), ("fillOpacity", 0.05, 1), ("sizePx", 8, 128), ("ttlSec", 5, 3600) })
            if (!c.Get(key).IsNull() && !(c.Get(key).Number() is double v && v >= low && v <= high))
                Fault($"{of}{key} {Show(c.Get(key))}: {Short(low)} to {Short(high)}");
        t.ttl = Math.Min(t.ttl, c.Get("ttlSec").Number() ?? t.ttl);
        if (kind != "polygon" && IsSaid(c.Get("filled")))
            Hint(of + "filled is for a polygon only");
        var image = c.Get("image").Text() ?? "";
        if (kind == "symbol" && !symbols.Contains(image) && !Regex.IsMatch(image, @"\Adata:image/[a-z+.-]+;base64,"))
            Fault($"{of}image: one of {string.Join(", ", symbols)}, or a base64 data:image URL");
        if (c.Get("points") is not { ValueKind: JsonValueKind.Array } points || points.GetArrayLength() > 10000) { Fault(of + "points: a list of at most 10,000"); return; }
        int i = -1;
        foreach (var p in points.EnumerateArray())
        {
            i++;
            if (p.ValueKind == JsonValueKind.Null)          // the line ends here, another one begins
                continue;
            var q = ((JsonElement?)p).Items().Select(x => (JsonElement?)x).ToArray();
            if (q.Length is < 2 or > 4 || !(Math.Abs(q[0].Number() ?? 999) <= 90) || !(Math.Abs(q[1].Number() ?? 999) <= 180)
                || (q.Length > 2 && !q[2].IsNull() && q[2].Number() == null) || (q.Length > 3 && q[3].Text() == null))
            {
                Fault($"{of}point {i}: [lat, lng, altitude in feet or null, \"label\"]");
                return;
            }
        }
    }

    // anything but false, null, 0 and nothing
    static bool IsSaid(JsonElement? v) => v?.ValueKind switch
    {
        JsonValueKind.True => true,
        JsonValueKind.Number => v.Number() != 0,
        JsonValueKind.String => v.Text() != "",
        JsonValueKind.Array => v.Value.GetArrayLength() > 0,
        JsonValueKind.Object => v.Value.EnumerateObject().Any(),
        _ => false
    };

    double? Rate(string name) => times.TryGetValue(name, out var t) && t.Count > 2 && t[^1] > t[0] ? (t.Count - 1) / (t[^1] - t[0]) : null;

    public int End(double seconds)
    {
        if (Rate("Ownship Report") is < 0.8 and var own)
            Hint(Invariant($"Ownship Report: {own:F1} a second: 1 or more look better"));
        if (Rate("ForeFlight AHRS") is < 4 and var attitude)
            Hint(Invariant($"ForeFlight AHRS: {attitude:F1} a second: 5 to 10 look smooth"));
        foreach (var t in texts)
        {
            if (!t.bJudged)
                Fault($"Drawing: text number {t.number}: {t.parts.Count} of {t.count} parts came");
            double gap = t.rounds.Zip(t.rounds.Skip(1), (one, next) => next - one).DefaultIfEmpty(0).Max();
            if (t.rounds.Count < 2)
            {
                if (seconds > 10)
                    Hint($"Drawing: text number {t.number} came once: repeat it every 1 to 5 seconds");
            }
            else if (gap > t.ttl)
                Fault(Invariant($"Drawing: repeated after {gap:F0} s, its ttlSec is {Short(t.ttl)}: it disappears meanwhile"));
        }
        Console.WriteLine();
        foreach (var (name, came) in times)
            Console.WriteLine($"{came.Count,6}  {name}{(Rate(name) is double r ? Invariant($"   {r:F1} a second") : "")}");
        if (times.Count == 0)
            Console.WriteLine("Nothing came.");
        Console.WriteLine($"{faults} faults of {faultKinds.Count} kinds, {goodTexts} good drawing texts");
        return (times.Count > 0 && faults == 0) ? 0 : 1;
    }
}
