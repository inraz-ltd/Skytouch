// Sample: sends a route to SkyTouch. https://skytouch.app/external-interfaces#route
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using SkyTouch.Interfaces;

const string usage = """
      dotnet run --project csharp -- find                                       the SkyTouch devices in this network
      dotnet run --project csharp -- send [samples/route.json] [--host 192.168.1.20] [--port 14000] [--https SHA256] [--automatic | --ask]
                                     [--break-at BYTES]                         breaks the connection there and goes on (to try it)

    Without a file it sends the route made in SampleRoute(). Without --host the device is found by its announcement.
    """;

return Arguments.Run(usage, () =>
{
    var a = new Arguments(args, ["--host", "--port", "--https", "--break-at"], ["--automatic", "--ask"]);
    if (a.Word(0) == "find")
    {
        foreach (var d in SkyTouchFinder.Find(null, false))
            Console.WriteLine($"{d.Address} {d.Said.ToJsonString()}");
        return 0;
    }
    if (a.Word(0) != "send")
        throw new UsageException("find or send");

    var route = (a.Word(1) is string file) ? JsonNode.Parse(File.ReadAllText(file))! : SampleRoute();
    if (a.Has("--automatic") || a.Has("--ask"))
        route["overwrite"] = a.Has("--ask") ? "ask" : "automatic";

    string? host = a.Text("--host"), sha256 = a.Text("--https"), path = null;
    int port = (sha256 == null) ? 14000 : 14443;
    if (host == null)
    {
        var devices = SkyTouchFinder.Find("RouteSync", false);
        var device = devices.FirstOrDefault() ?? throw new Exception("No SkyTouch that receives routes found in this network: give --host");
        var sync = device.Said["RouteSync"]!;
        host = device.Address;
        port = (int?)sync[sha256 == null ? "http" : "https"] ?? port;
        path = (string?)sync["path"];
        foreach (var d in devices.Skip(1))
            Console.WriteLine($"Also found: {d.Address} {d.Said["RouteSync"]!.ToJsonString()}");
    }
    port = a.Number("--port") ?? port;
    Console.WriteLine($"To {host}, port {port}");
    using var sender = new RouteSender(host, port, path ?? "/routesync/v1", sha256)
    {
        Tell = text => Console.WriteLine("  " + text),
        BreakAt = a.Number("--break-at")
    };
    var result = sender.SendAsync(Encoding.UTF8.GetBytes(route.ToJsonString())).GetAwaiter().GetResult();
    Console.WriteLine(result.ToJsonString(new JsonSerializerOptions { WriteIndented = true, Encoder = System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping }));
    return (string?)result["state"] == "loaded" ? 0 : 1;
});

// how your program makes a route
static JsonNode SampleRoute() => JsonSerializer.SerializeToNode(new
{
    icd = "skytouch.route",
    version = 1,
    sender = new { name = "C# sample" },
    name = "Haifa - Ben Gurion",
    overwrite = "ask",                                                                  // or "automatic"
    cruiseAltFt = 3000,
    flightRules = "V",
    waypoints = new object[]
    {
        new { name = "LLHA", altFt = (double?)null, symbol = "" },                      // null: the cruise altitude; "": SkyTouch chooses the symbol
        new { name = "GALIM", altFt = 2000, speedKt = 100, symbol = "" },
        new { name = "PHOTO 1", lat = 32.52, lng = 34.86, altFt = 2500, speedKt = 90, symbol = "user" },
        new { lat = 32.3, lng = 34.8, altFt = 3000, symbol = (string?)null },           // null: no symbol
        new { name = "LLBG", altFt = (double?)null, symbol = "" },
    }
})!;
