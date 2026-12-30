// A stand-in for SkyTouch: takes routes, and says what is wrong with each request and route.
using System.Collections.Concurrent;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using static System.FormattableString;

namespace SkyTouch.Interfaces;

public static class Route
{
    public const string Root = "/routesync/v1", MediaType = "application/vnd.skytouch.route+json";
    public const int MaxBytes = 1024 * 1024;
    public static readonly string[] symbols = ["airport", "vor", "dme", "ndb", "waypoint", "ifr", "vfr", "user"];
}

public sealed class StandIn(string answer, int cut)
{
    sealed class Transfer(string sha, int total)
    {
        public readonly string sha = sha;
        public readonly byte[] data = new byte[total];
        public int received, asked;
        public string state = "receiving";
        public List<string> errors = [];
        public bool bCutDone;
    }
    sealed record Request(string Method, string Path, Dictionary<string, string> Headers)
    {
        public string Header(string name) => Headers.GetValueOrDefault(name, "");
    }
    /// <summary>The connection is over</summary>
    sealed class EndedException : Exception;
    /// <summary>The request is refused: the answer, then the end of the connection (its body was not read)</summary>
    sealed class RefusedException(int code, string text, JsonObject? body = null) : Exception(text)
    {
        public int Code => code;
        public JsonObject Body => body ?? new JsonObject { ["error"] = Message };
    }

    readonly RouteSchema schema = new();
    readonly ConcurrentDictionary<string, Transfer> transfers = new();
    readonly object transfersLock = new(), outputLock = new();
    int faults;

    void Say(string text, bool bFault = false, string more = "")
    {
        lock (outputLock)
        {
            if (bFault)
                faults++;
            Console.Write($"{DateTime.Now:HH\\:mm\\:ss}{(bFault ? " FAULT  " : "        ")}{text}{Environment.NewLine}{more}");
        }
    }

    public int Listen(int port, double seconds, CancellationToken end)
    {
        var listener = new TcpListener(IPAddress.Any, port);
        if (OperatingSystem.IsWindows())
            listener.Server.ExclusiveAddressUse = true;     // never beside a running SkyTouch (not listener.ExclusiveAddressUse: .NET then refuses listener.Server)
        try { listener.Start(); }
        catch (SocketException e) { throw new Exception($"TCP port {port} is taken (a SkyTouch on this computer?): {e.Message}"); }
        Console.WriteLine($"Listening on port {port}, announced on UDP 63093. Ctrl+C ends it.");

        using var announcer = new UdpClient(AddressFamily.InterNetwork);
        var said = new JsonObject
        {
            ["App"] = "Skytouch",
            ["RouteSync"] = new JsonObject { ["icd"] = "skytouch.route", ["versions"] = new JsonArray(1), ["path"] = Route.Root, ["http"] = port, ["https"] = null }
        };
        var time = Stopwatch.StartNew();
        double told = -9;
        while (!end.IsCancellationRequested && (seconds == 0 || time.Elapsed.TotalSeconds < seconds))
        {
            if (time.Elapsed.TotalSeconds - told > 5)
            {
                told = time.Elapsed.TotalSeconds;
                SkyTouchFinder.Announce(announcer, said);
            }
            if (!listener.Server.Poll(TimeSpan.FromSeconds(0.5), SelectMode.SelectRead))
                continue;
            var client = listener.AcceptTcpClient();
            new Thread(() => Serve(client)) { IsBackground = true }.Start();
        }
        listener.Stop();
        lock (transfersLock)
        {
            int good = transfers.Values.Count(t => t.state is "loaded" or "declined" or "waitingForPilot");
            Console.WriteLine($"{transfers.Count} transfers, {good} good routes, {faults} faults");
            return (faults > 0) ? 1 : 0;
        }
    }

    void Serve(TcpClient client)
    {
        using var closed = client;
        try
        {
            var output = client.GetStream();
            var stream = new BufferedStream(output, 16 * 1024);         // only read: it can not do both on a connection
            for (bool bGoOn = true; bGoOn;)
            {
                var request = new Request("", "", []);
                try
                {
                    var first = ReadLine(stream).Split(' ', StringSplitOptions.RemoveEmptyEntries);
                    if (first.Length < 3 || !first[2].StartsWith("HTTP/", StringComparison.Ordinal))
                        throw new RefusedException(400, "not an HTTP request");
                    request = new Request(first[0], first[1], new(StringComparer.OrdinalIgnoreCase));
                    for (string line; (line = ReadLine(stream)) != "";)
                        if (line.IndexOf(':') is >= 0 and var colon)
                            request.Headers.TryAdd(line[..colon], line[(colon + 1)..].Trim());
                    Handle(client, stream, output, request);
                    bGoOn = !request.Header("Connection").Equals("close", StringComparison.OrdinalIgnoreCase);
                }
                catch (RefusedException e)
                {
                    Say($"{request.Method} {request.Path} -> {e.Code}: {e.Message}", true);
                    Answer(output, e.Code, e.Body, true);
                    // closed at once, the sender would lose the answer
                    client.Client.Shutdown(SocketShutdown.Send);
                    client.ReceiveTimeout = 1000;
                    var rest = new byte[16 * 1024];
                    for (int i = 0; i < 1000 && client.Client.Receive(rest) > 0; i++) { }
                    bGoOn = false;
                }
            }
        }
        catch (Exception e) when (e is EndedException or IOException or SocketException or ObjectDisposedException) { }
        catch (Exception e) { Console.Error.WriteLine(e); }
    }

    static string ReadLine(Stream stream)
    {
        var line = new List<byte>();
        for (int b; (b = stream.ReadByte()) != '\n'; line.Add((byte)b))
            if (b < 0 || line.Count > 64 * 1024)
                throw new EndedException();
        return Encoding.UTF8.GetString([.. line]).TrimEnd('\r');
    }

    static void Answer(Stream output, int code, JsonObject body, bool bLast = false)
    {
        var text = Encoding.UTF8.GetBytes(body.ToJsonString());
        output.Write([.. Encoding.ASCII.GetBytes($"HTTP/1.1 {code} {(HttpStatusCode)code}\r\nContent-Type: application/json\r\nContent-Length: {text.Length}\r\n{(bLast ? "Connection: close\r\n" : "")}\r\n"), .. text]);
    }

    static JsonObject Status(string id, Transfer t)
    {
        var said = new JsonObject { ["transferId"] = id, ["state"] = t.state, ["receivedBytes"] = t.received, ["totalBytes"] = t.data.Length };
        if (t.errors.Count > 0)
            said["errors"] = new JsonArray([.. t.errors.Select(e => JsonValue.Create(e))]);
        return said;
    }

    void Handle(TcpClient client, Stream stream, Stream output, Request r)
    {
        if (r.Method == "GET" && r.Path == Route.Root)
        {
            Answer(output, 200, new JsonObject
            {
                ["app"] = "Route Sync tester", ["icd"] = "skytouch.route", ["versions"] = new JsonArray(1), ["mediaType"] = Route.MediaType, ["maxBytes"] = Route.MaxBytes, ["maxWaypoints"] = 500,
                ["automaticAllowed"] = true, ["symbols"] = new JsonArray([.. Route.symbols.Select(s => JsonValue.Create(s))]), ["httpsPort"] = null, ["certificateSha256"] = null
            });
            return;
        }
        if (r.Method is not ("GET" or "PUT" or "DELETE"))
            throw new RefusedException(405, "a route is sent with PUT");
        if (r.Header("Origin") != "")
            throw new RefusedException(403, "web pages may not send (Origin)");
        var host = Regex.Replace(r.Header("Host"), @":[0-9]+\z", "").Trim('[', ']');
        if (!Regex.IsMatch(host, @"\A([0-9.]+|[0-9a-fA-F:%]+|[^.]+|.+\.local)\z"))
            throw new RefusedException(403, "Host must be the device's address, not a name: " + r.Header("Host"));
        if (Regex.Match(r.Path, "\\A" + Regex.Escape(Route.Root) + @"/routes/([A-Za-z0-9_.\-]{1,64})\z") is not { Success: true } match)
            throw new RefusedException(404, $"no such address; it is {Route.Root}/routes/{{transferId}}, the id 1 to 64 of A-Z a-z 0-9 _ . -");
        var id = match.Groups[1].Value;
        if (r.Method == "PUT")
        {
            Put(client, stream, output, r, id);
            return;
        }
        lock (transfersLock)
        {
            if (!transfers.TryGetValue(id, out var t))
            {
                Answer(output, 404, new JsonObject { ["error"] = "No such transfer" });
                return;
            }
            if (r.Method == "DELETE")
            {
                if (t.state is not ("loaded" or "declined" or "failed"))
                    t.state = "cancelled";
                Say(id + ": taken back");
            }
            else if (t.state == "waitingForPilot" && ++t.asked > 2)         // "the pilot" answers after a few questions
            {
                t.state = answer;
                Say($"{id}: {t.state}");
            }
            Answer(output, 200, Status(id, t));
        }
    }

    void Put(TcpClient client, Stream stream, Stream output, Request r, string id)
    {
        var length = r.Header("Content-Length");
        if (r.Header("Transfer-Encoding") != "" || !Regex.IsMatch(length, @"\A[0-9]+\z"))
            throw new RefusedException(411, "Content-Length is missing (chunked bodies are not supported)");
        if (!r.Header("Content-Type").Split(';')[0].Trim().Equals(Route.MediaType, StringComparison.OrdinalIgnoreCase))
            throw new RefusedException(415, "Content-Type must be " + Route.MediaType);
        var sha = r.Header("SkyTouch-SHA256").ToLowerInvariant();
        if (!Regex.IsMatch(sha, @"\A[0-9a-f]{64}\z"))
            throw new RefusedException(400, "SkyTouch-SHA256 must be the SHA-256 of the whole document, 64 hexadecimal digits");
        static long Size(string s) => s.Length > 15 ? long.MaxValue / 4 : long.Parse(s);
        long body = Size(length), start = 0, total = body;
        if (r.Header("Content-Range") != "")
        {
            var m = Regex.Match(r.Header("Content-Range"), @"\Abytes ([0-9]+)-([0-9]+)/([0-9]+)\z");
            if (!m.Success || Size(m.Groups[2].Value) + 1 != Size(m.Groups[1].Value) + body || Size(m.Groups[2].Value) >= Size(m.Groups[3].Value))
                throw new RefusedException(400, "Content-Range does not fit Content-Length: bytes first-last/total");
            (start, total) = (Size(m.Groups[1].Value), Size(m.Groups[3].Value));
        }
        if (total > Route.MaxBytes)
            throw new RefusedException(413, $"larger than {Route.MaxBytes} bytes");

        Transfer? t;
        lock (transfersLock)
        {
            if (!transfers.TryGetValue(id, out t))
            {
                if (start > 0)
                    throw new RefusedException(409, "an unknown transfer begins at byte 0", new JsonObject { ["transferId"] = id, ["state"] = "receiving", ["receivedBytes"] = 0, ["totalBytes"] = total });
                transfers[id] = t = new Transfer(sha, (int)total);
                Say($"{id}: a new transfer, {total} bytes");
            }
            else if (t.sha != sha || t.data.Length != total)
                throw new RefusedException(409, "this transfer id was used for another document: take a new one");
            else if (start > t.received)
                throw new RefusedException(409, $"a gap: go on at byte {t.received}", Status(id, t));
            else if (start > 0)
                Say($"{id}: goes on at byte {start}");
        }
        if (r.Header("Expect").Equals("100-continue", StringComparison.OrdinalIgnoreCase))
        {
            output.Write("HTTP/1.1 100 Continue\r\n\r\n"u8);
        }

        var piece = new byte[4096];
        for (int at = (int)start, end = (int)(start + body); at < end;)
        {
            int limit = Math.Min(end - at, piece.Length);
            if (cut > 0 && !t.bCutDone)
            {
                if (at >= cut)
                {
                    t.bCutDone = true;
                    Say($"{id}: connection broken on purpose at byte {at}");
                    client.Client.Shutdown(SocketShutdown.Both);
                    throw new EndedException();
                }
                limit = Math.Min(limit, cut - at);
            }
            int n;
            try { n = stream.Read(piece, 0, limit); }
            catch (IOException) { n = 0; }
            if (n == 0)
            {
                Say($"{id}: the connection broke at byte {at} of {total}");
                throw new EndedException();
            }
            lock (transfersLock)
            {
                if (at + n > t.received)            // bytes sent again are ignored
                {
                    piece.AsSpan(t.received - at, at + n - t.received).CopyTo(t.data.AsSpan(t.received));
                    t.received = at + n;
                }
            }
            at += n;
        }
        lock (transfersLock)
        {
            if (t.state == "receiving" && t.received == total)
                Whole(id, t);
            Answer(output, (t.state == "failed") ? 422 : 200, Status(id, t));
        }
    }

    void Whole(string id, Transfer t)
    {
        if (Convert.ToHexString(SHA256.HashData(t.data)).ToLowerInvariant() != t.sha)
        {
            (t.state, t.errors) = ("failed", ["The SHA-256 is another one"]);
            Say(id + ": the bytes do not have the SHA-256 of the header", true);
            return;
        }
        t.errors = schema.DocumentFaults(t.data, out var v);
        if (t.errors.Count > 0)
        {
            t.state = "failed";
            t.errors.ForEach(e => Say($"{id}: {e}", true));
            return;
        }
        var overwrite = v.Get("overwrite").Text() ?? "ask";
        t.state = (overwrite == "automatic") ? answer : "waitingForPilot";
        var list = new StringBuilder();
        int n = 0;
        foreach (var w in v.Get("waypoints").Items())
        {
            string? name = w.Get("name").Text(), symbol = w.Get("symbol").Text();
            double? lat = w.Get("lat").Number(), lng = w.Get("lng").Number();
            list.Append($"                 {++n,3} {(string.IsNullOrEmpty(name) ? "(no name)" : name)}");
            if (lat != null)
                list.Append(Invariant($" at {lat:F5} {lng:F5}"));
            list.Append(w.Get("altFt").Number() is double alt ? $", {StrictJson.Short(alt)} ft" : ", cruise altitude");
            if (w.Get("speedKt").Number() is double speed)
                list.Append($", {StrictJson.Short(speed)} kt");
            list.AppendLine(symbol switch { null => ", no symbol", "" => ", symbol by its kind", _ => ", symbol " + symbol[..Math.Min(22, symbol.Length)] });
            if (!string.IsNullOrEmpty(name) && lat == null)
                list.AppendLine("                     (a hint: names repeat across the world, send lat and lng too)");
        }
        Say($"{id}: a good route from {v.Get("sender").Get("name").Text()}, {n} points, overwrite {overwrite}", false, list.ToString());
    }
}
