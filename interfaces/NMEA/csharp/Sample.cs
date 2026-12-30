// Sample: an NMEA 0183 GPS receiver, made up, for SkyTouch. https://skytouch.app/external-interfaces#gps
using System.IO.Ports;
using System.Text;
using SkyTouch.Interfaces;

const string usage = """
      dotnet run --project csharp -- COM10 [--baud 9600] [--talker GN|GP] [--seconds 60]      sends to a serial port (Linux: /dev/ttyUSB0)
      dotnet run --project csharp -- - [--seconds 10]                                         writes the text here

    On one computer: a pair of virtual ports (com0com). This writes to one end, SkyTouch connects to the other
    (Settings / General / Serial GPS receiver: the same baud rate; then the GPS page, Connect).
    """;

return Arguments.Run(usage, () =>
{
    var a = new Arguments(args, ["--baud", "--talker", "--seconds"], []);
    string name = a.Word(0) ?? throw new UsageException("a serial port, or -"), talker = a.Text("--talker") ?? "GN";
    int baud = a.Number("--baud") ?? 9600, seconds = a.Number("--seconds") ?? 60;
    if (talker is not ("GN" or "GP"))
        throw new UsageException("--talker: GN or GP");

    using var port = (name == "-") ? null : new SerialPort(name, baud, Parity.None, 8, StopBits.One) { WriteTimeout = 1000, DtrEnable = true, RtsEnable = true };
    if (port != null)
    {
        port.Open();
        Console.WriteLine($"Sending on {name}, {baud} baud");
    }

    double lat = 32.45, lng = 34.75, track = 350;
    var now = DateTime.UtcNow;
    now = now.AddTicks(-(now.Ticks % TimeSpan.TicksPerSecond));
    int lost = 0;
    for (int i = 0; i < seconds; i++)
    {
        double speed = Math.Min(100, Math.Max(0, i - 3) * 10.0);        // stands, then goes, then turns
        track = (track + (i > 15 ? 3 : 0)) % 360;
        double b = track * Math.PI / 180;
        lat += speed / 3600 / 60 * Math.Cos(b);
        lng += speed / 3600 / 60 * Math.Sin(b) / Math.Cos(lat * Math.PI / 180);
        var data = Nmea.Second(talker, new Fix(now, lat, lng, 30 + 8 * Math.Max(0, i - 8), speed, track));
        now = now.AddSeconds(1);
        if (port == null)
        {
            Console.Write(data);
            continue;
        }
        try { port.Write(Encoding.ASCII.GetBytes(data), 0, data.Length); }
        catch (TimeoutException) { lost++; }
        var wait = now - DateTime.UtcNow;
        if (wait > TimeSpan.Zero)
            Thread.Sleep(wait);
    }
    if (port != null)
        Console.WriteLine("Done" + (lost > 0 ? $", {lost} seconds not taken: nobody reads the other end" : ""));
    return 0;
});
