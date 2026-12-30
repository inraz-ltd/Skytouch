// Tester of NMEA 0183 receivers: reads one as SkyTouch does and says which fixes SkyTouch gets.
// https://skytouch.app/external-interfaces#gps
using System.Diagnostics;
using System.Globalization;
using System.IO.Ports;
using System.Text;
using SkyTouch.Interfaces;
using static System.FormattableString;

const string usage = """
      dotnet run --project csharp-tester -- COM3 [--baud 9600] [--seconds 20]       a serial port (Linux: /dev/ttyUSB0)
      dotnet run --project csharp-tester -- COM3 --baud auto                        tries the baud rates SkyTouch has, one after the other
      dotnet run --project csharp-tester -- samples/gn.nmea                         a recorded text file

    SkyTouch must not be connected to the port meanwhile. Exit code 0: fixes came and no fault was found.
    """;

return Arguments.Run(usage, () =>
{
    var a = new Arguments(args, ["--baud", "--seconds"], []);
    var source = a.Word(0) ?? throw new UsageException("a serial port or a file");
    var end = Arguments.EndOfTester();
    if (File.Exists(source))
    {
        var file = new Reader();
        file.Feed(File.ReadAllBytes(source));
        return file.End();
    }
    int baud = 0;
    if (a.Text("--baud") == "auto")
    {
        foreach (int b in new[] { 9600, 4800, 38400, 115200, 19200, 57600, 230400, 460800 })
        {
            var r = ReadPort(source, b, 2.5, false);
            Console.WriteLine($"{b,6} baud: {r.Bytes} bytes, {r.Good} good sentences");
            if (r.Good > 0)
                baud = b;
            if (baud > 0 || end.IsCancellationRequested)
                break;
        }
        if (baud == 0)
        {
            Console.WriteLine("No NMEA at any baud rate");
            return 1;
        }
    }
    return ReadPort(source, (baud > 0) ? baud : a.Number("--baud") ?? 9600, a.Seconds ?? 20, true).End();

    Reader ReadPort(string name, int rate, double seconds, bool bVerbose)
    {
        using var port = new SerialPort(name, rate, Parity.None, 8, StopBits.One) { ReadTimeout = 500, DtrEnable = true, RtsEnable = true };
        port.Open();
        var reader = new Reader(bVerbose);
        var data = new byte[4096];
        bool bFirst = true;
        for (var time = Stopwatch.StartNew(); time.Elapsed.TotalSeconds < seconds && !end.IsCancellationRequested;)
        {
            int n;
            try { n = port.Read(data, 0, data.Length); }
            catch (TimeoutException) { continue; }
            int from = 0;
            if (bFirst && n > 0)            // we come in the middle of a sentence
            {
                bFirst = false;
                from = Array.IndexOf(data, (byte)'$', 0, n) is >= 0 and var dollar ? dollar : n;
            }
            reader.Feed(data.AsSpan(from, n - from));
        }
        return reader;
    }
});

sealed class Reader(bool bVerbose = true)
{
    static readonly char[] blank = [' ', '\t', '\r', '\n', '\v', '\f'];
    readonly StringBuilder line = new();
    readonly SortedDictionary<string, int> count = new(StringComparer.Ordinal);
    readonly HashSet<string> faultKinds = [];
    bool bInside;
    int faults, fixes, noFix, withAltitude;
    double? ggaTime, ggaAltitude;
    (double time, double lat, double lng, double? speed, double? course, string date)? rmc;

    public long Bytes { get; private set; }
    public int Good { get; private set; }

    /// <summary>What a wrong baud rate makes is no text</summary>
    static string Shown(string s) => string.Concat(s.Select(c => c is >= ' ' and <= '~' ? c : '?'));

    void Fault(string text)
    {
        text = Shown(text);
        faults++;
        if (faultKinds.Add(text) && bVerbose)
            Console.WriteLine("FAULT  " + text);
    }

    /// <summary>Digits, a sign, one decimal point: nothing else is a number here</summary>
    static double? Number(string field)
    {
        var s = field.Trim(blank);
        var digits = s.TrimStart('+', '-');
        if (s.Length - digits.Length > 1 || digits.Any(c => c is not (>= '0' and <= '9' or '.')) || digits.Count(c => c == '.') > 1 || digits.All(c => c == '.'))
            return null;
        return double.Parse(s, NumberStyles.AllowLeadingSign | NumberStyles.AllowDecimalPoint, CultureInfo.InvariantCulture);
    }
    static double? Degrees(string field, string letter, string plus, string minus, double limit)
    {
        if (Number(field) is not (>= 0 and var v) || (letter != plus && letter != minus))
            return null;
        double minutes = v % 100, d = Math.Floor(v / 100) + minutes / 60;
        return (minutes >= 60 || d > limit) ? null : (letter == minus) ? -d : d;
    }
    static double? Seconds(string field)
    {
        if (Number(field) is not (>= 0 and var v) || field.Trim(blank).Length < 6)
            return null;
        double h = Math.Floor(v / 10000), m = Math.Floor(v / 100) % 100, s = Math.Round(v % 100, 3);
        return (h > 23 || m > 59 || s >= 61) ? null : h * 3600 + m * 60 + s;
    }

    public void Feed(ReadOnlySpan<byte> data)
    {
        Bytes += data.Length;
        foreach (byte b in data)
        {
            char c = (char)b;
            if (c == '$')
            {
                if (bInside && line.Length > 0)
                    Fault("a sentence without its end (CR LF)");
                line.Clear();
                bInside = true;
            }
            if (!bInside)
                continue;
            if (c is '\r' or '\n')
            {
                bInside = false;
                Sentence(line.ToString());
                line.Clear();
            }
            else if (line.Length < 200)
                line.Append(c);
            else
            {
                bInside = false;
                line.Clear();
                Fault("a sentence longer than 200 characters");
            }
        }
    }

    void Sentence(string s)
    {
        if (s.LastIndexOf('*') is >= 0 and var star)
        {
            var said = s[(star + 1)..].Trim(blank).ToUpperInvariant().PadLeft(2, '0');
            s = s[..star];
            if (said != $"{s.Skip(1).Aggregate(0, (sum, c) => sum ^ c):X2}")
            {
                Fault("a wrong checksum: SkyTouch drops the sentence");
                return;
            }
        }
        var f = s.Split(',');
        if (f[0].Length != 6)
            return;
        Good++;
        count[f[0]] = count.GetValueOrDefault(f[0]) + 1;
        string talker = f[0][1..3].ToUpperInvariant(), kind = f[0][3..].ToUpperInvariant();
        if (kind is not ("RMC" or "GGA"))
            return;
        if (talker is not ("GP" or "GN")) { Fault(f[0] + ": SkyTouch reads $GP and $GN: set the receiver to one of them"); return; }
        if (f.Length < (kind == "RMC" ? 10 : 11)) { Fault($"{f[0]}: only {f.Length - 1} fields"); return; }
        string Letter(int i) => f[i].Trim(blank).ToUpperInvariant();
        var time = Seconds(f[1]);
        if (kind == "GGA")
        {
            if (time == null)
                return;
            ggaTime = time;
            ggaAltitude = (Letter(6) is not ("" or "0") && Letter(10) == "M") ? Number(f[9]) : null;
            Show(false);
            return;
        }
        Show(true);
        double? lat = Degrees(f[3], Letter(4), "N", "S", 90), lng = Degrees(f[5], Letter(6), "E", "W", 180);
        bool bValid = Letter(2) == "A";
        if (!bValid || lat == null || lng == null || time == null)
        {
            if (bValid)
                Fault($"{f[0]}: says it has a position, but the time or the position can not be read: {s}");
            noFix++;
            return;
        }
        rmc = (time.Value, lat.Value, lng.Value, Number(f[7]), Number(f[8]), f[9]);
        Show(ggaTime == null);          // no GGA so far: SkyTouch does not wait for one
    }

    /// <summary>The RMC with its GGA; bNow: another one came, it goes without</summary>
    void Show(bool bNow)
    {
        if (rmc is not { } r || !(bNow || ggaTime == r.time))
            return;
        rmc = null;
        fixes++;
        var altitude = (ggaTime == r.time) ? ggaAltitude : null;
        if (altitude != null)
            withAltitude++;
        if (!bVerbose || (fixes > 5 && fixes % 10 != 0))
            return;
        int whole = (int)r.time;
        Console.WriteLine(Invariant($"fix    {whole / 3600:00}:{whole / 60 % 60:00}:{r.time % 60:00.00}Z {(r.date.Length > 0 ? r.date : "(no date)")}  {r.lat:F6} {r.lng:F6}  ")
            + (altitude is double alt ? Invariant($"{alt / 0.3048:F0} ft") : "no altitude") + "  " + (r.speed is double kt ? Invariant($"{kt:F1} kt") : "no speed") + "  "
            + (r.course is double course ? Invariant($"{Math.Round(course):000;-00}") : "no track"));
    }

    public int End()
    {
        Show(true);
        Console.WriteLine();
        foreach (var (name, n) in count)
            Console.WriteLine($"{n,6}  {Shown(name)}{(name[1..3] is "GP" or "GN" && name[3..] is "RMC" or "GGA" ? "   used" : "")}");
        if (Bytes == 0)
            Console.WriteLine("Nothing came: the receiver, the port, the cable?");
        else if (Good == 0)
            Console.WriteLine($"{Bytes} bytes came and no NMEA sentence: another baud rate? Try --baud auto");
        else if (!count.Keys.Any(n => n[3..] == "RMC"))
            Fault("no RMC sentence: SkyTouch gets no position. Switch RMC on in the receiver");
        else if (fixes > 0 && withAltitude == 0)
            Fault("no altitude: no GGA with the same time as the RMC. Switch GGA on in the receiver");
        Console.WriteLine($"{fixes} fixes ({withAltitude} with altitude), {noFix} times no position, {faults} faults");
        return (fixes > 0 && faults == 0) ? 0 : 1;
    }
}
