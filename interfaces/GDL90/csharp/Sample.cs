// Sample: a GDL90 receiver for SkyTouch, made up. https://skytouch.app/external-interfaces#gdl90
using System.Diagnostics;
using System.Net.Sockets;
using System.Text.Json.Nodes;
using SkyTouch.Interfaces;

const string usage = """
      dotnet run --project csharp -- fly [--host 192.168.1.20] [--port 4000] [--seconds 60]        an aircraft that turns, two others, attitude, a drawing
                                     [--no-altitude own|traffic]                                   its altitude, or the second other one's, is "not known"
      dotnet run --project csharp -- draw samples/drawing.json [--host ...] [--seconds 60]      only your drawing, repeated

    Without --host SkyTouch is found by its announcement. In SkyTouch choose Traffic / ADS-B traffic to see the others.
    """;

return Arguments.Run(usage, () =>
{
    var a = new Arguments(args, ["--host", "--port", "--seconds", "--no-altitude"], []);
    string? what = a.Word(0), file = a.Word(1), unknown = a.Text("--no-altitude");
    if (what is not ("fly" or "draw") || (what == "draw" && file == null))
        throw new UsageException("fly, or draw and a file");
    if (unknown is not (null or "own" or "traffic"))
        throw new UsageException("--no-altitude: own or traffic");

    var centre = (lat: 32.45, lng: 34.75);
    const double radius = 3, speed = 100;
    var content = (what == "draw") ? JsonNode.Parse(File.ReadAllText(file!))! : new JsonObject
    {
        ["command"] = "draw", ["drawing"] = "area", ["kind"] = "polygon", ["color"] = "#ff8800", ["widthPx"] = 3,
        ["filled"] = true, ["fillOpacity"] = 0.2, ["ttlSec"] = 15,
        ["points"] = new JsonArray([.. Enumerable.Range(0, 36).Select(i => Around(centre, radius, i * 10)).Select(p => new JsonArray(Math.Round(p.lat, 5), Math.Round(p.lng, 5), 2000))]),
    };

    string? host = a.Text("--host");
    int port = a.Number("--port") ?? 4000;
    if (host == null)
    {
        var device = SkyTouchFinder.Find("GDL90", true).FirstOrDefault() ?? throw new Exception("No SkyTouch found in this network: give --host");
        host = device.Address;
        port = a.Number("--port") ?? (int?)device.Said["GDL90"]!["port"] ?? 4000;
    }
    Console.WriteLine($"To {host}, UDP port {port}");

    // the same text, the same number: only repeated
    var drawing = Gdl90.Drawing(content.ToJsonString(), (ushort)DateTimeOffset.UtcNow.ToUnixTimeSeconds());
    using var udp = new UdpClient(AddressFamily.InterNetwork) { EnableBroadcast = true };
    void Send(byte[] frame) => udp.Send(frame, host, port);             // one message in each datagram

    const double turn = speed / 3600 / radius * 180 / Math.PI;          // degrees a second on the circle
    double bank = Math.Atan(speed * 0.514444 * turn * Math.PI / 180 / 9.80665) * 180 / Math.PI;
    var time = Stopwatch.StartNew();
    int ticks = (a.Number("--seconds") ?? 60) * 5;                      // 5 a second
    for (int tick = 0; tick < ticks; tick++)
    {
        double t = tick / 5.0;
        if (what == "fly")
        {
            double place = turn * t, track = (place + 90) % 360;
            Send(Gdl90.Ahrs(bank, 2.0, track));
            if (tick % 5 == 0)
            {
                Send(Gdl90.Heartbeat(DateTime.UtcNow.TimeOfDay));

                var p = Around(centre, radius, place);
                Send(Gdl90.Ownship(new Aircraft { Address = 0x738001, Lat = p.lat, Lng = p.lng, AltFt = (unknown == "own") ? null : 2000, SpeedKt = speed, TrackDeg = track, Callsign = "4XTST" }));

                p = Around(centre, 6, 360 - 2 * t);
                Send(Gdl90.Traffic(new Aircraft { Address = 0x738002, Lat = p.lat, Lng = p.lng, AltFt = 3500, SpeedKt = 140, TrackDeg = 270 - 2 * t, Callsign = "SAMPLE1" }));

                p = Around((32.62, 34.75), t * 120 / 3600, 180);
                Send(Gdl90.Traffic(new Aircraft { Address = 0xA1B2C3, Lat = p.lat, Lng = p.lng, AltFt = (unknown == "traffic") ? null : 1500, SpeedKt = 120, TrackDeg = 180, VerticalFpm = -320, Callsign = "SAMPLE2" }));
            }
        }
        if (tick % 10 == 0)
            drawing.ForEach(Send);
        var wait = TimeSpan.FromMilliseconds(200 * (tick + 1)) - time.Elapsed;
        if (wait > TimeSpan.Zero)
            Thread.Sleep(wait);
    }
    Console.WriteLine("Done");
    return 0;
});

static (double lat, double lng) Around((double lat, double lng) c, double nm, double bearing)
{
    double b = bearing * Math.PI / 180;
    return (c.lat + nm / 60 * Math.Cos(b), c.lng + nm / 60 * Math.Sin(b) / Math.Cos(c.lat * Math.PI / 180));
}
