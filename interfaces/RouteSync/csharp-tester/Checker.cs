// Asks a receiver of routes everything the interface promises.
using System.Diagnostics;
using System.Net.Security;
using System.Net.Sockets;
using System.Security.Authentication;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SkyTouch.Interfaces;

/// <param name="certificateSha256">null = HTTP</param>
public sealed class Checker(string host, int port, string? certificateSha256, bool bLoad)
{
    /// <summary>An answer; Status 0: none, "Why"</summary>
    sealed record Said(int Status, JsonElement Value, string Why = "")
    {
        public string? State => Value.Get("state").Text();
        public double? Received => Value.Get("receivedBytes").Number();
        /// <summary>a document judged and refused</summary>
        public bool Refused => Status == 422 && State == "failed" && (Value.Get("errors").Items().Any() || !string.IsNullOrEmpty(Value.Get("text").Text()));
        public override string ToString() => (Status == 0) ? Why : $"{Status} {(Value.ValueKind == JsonValueKind.Undefined ? "null" : Value.GetRawText())}";
    }
    int ok, bad;

    void Result(string what, bool bGood, Said got)
    {
        if (bGood)
            ok++;
        else
            bad++;
        Console.WriteLine((bGood ? "  ok     " : "  FAULT  ") + what + (bGood ? "" : $"   (got {got})"));
    }

    static string NewId() => "test-" + Guid.NewGuid().ToString("N")[..16];
    static string Place(string id) => $"{Route.Root}/routes/{id}";

    // -- one connection, one request: by hand, because HttpClient sends no wrong requests ----------------------------------
    (TcpClient client, Stream stream) Connect()
    {
        var client = new TcpClient { SendTimeout = 15000, ReceiveTimeout = 15000 };
        try
        {
            if (!client.ConnectAsync(host, port).Wait(15000))
                throw new IOException("no connection in 15 seconds");
            if (certificateSha256 == null)
                return (client, client.GetStream());
            var tls = new SslStream(client.GetStream(), false, (_, _, _, _) => true);       // compared below instead
            tls.AuthenticateAsClient(host);
            if (!tls.RemoteCertificate!.GetCertHashString(HashAlgorithmName.SHA256).Equals(certificateSha256.Replace(":", ""), StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException("The certificate has another SHA-256: nothing sent");
            return (client, tls);
        }
        catch (Exception e)
        {
            client.Dispose();
            throw e is AggregateException or AuthenticationException ? new IOException((e.InnerException ?? e).Message) : e;
        }
    }

    // a null header is left out
    Said Ask(string method, string path, byte[]? body = null, Dictionary<string, string?>? headers = null)
    {
        headers ??= [];
        headers.TryAdd("Host", $"{host}:{port}");
        var head = $"{method} {path} HTTP/1.1\r\nConnection: close\r\n" + string.Concat(headers.Where(h => h.Value != null).Select(h => $"{h.Key}: {h.Value}\r\n")) + "\r\n";
        try
        {
            var (client, stream) = Connect();
            using var _ = client;
            using var __ = stream;
            stream.Write(Encoding.ASCII.GetBytes(head));
            try
            {
                if (body?.Length > 0)           // over TLS nothing is a packet too, and may reach a connection closed already
                    stream.Write(body);
            }
            catch (IOException) { }             // refused already: its answer says why
            return Receive(stream);
        }
        catch (Exception e) when (e is IOException or SocketException) { return new Said(0, default, e.Message); }
    }

    static Said Receive(Stream stream)
    {
        var got = new List<byte>();
        var data = new byte[4096];
        int head, length = 0;
        void More()
        {
            int n = stream.Read(data);
            if (n == 0)
                throw new IOException("the connection broke before the answer");
            got.AddRange(data[..n]);
        }
        while ((head = Encoding.Latin1.GetString([.. got]).IndexOf("\r\n\r\n", StringComparison.Ordinal)) < 0)
            More();
        var lines = Encoding.Latin1.GetString([.. got[..head]]).Split("\r\n");
        if (!lines[0].StartsWith("HTTP/", StringComparison.Ordinal) || !int.TryParse(lines[0].Split(' ').ElementAtOrDefault(1), out int status))
            return new Said(0, default, "not an HTTP answer");
        foreach (var line in lines.Skip(1))
            if (line.StartsWith("Content-Length:", StringComparison.OrdinalIgnoreCase))
                _ = int.TryParse(line[15..], out length);
        while (got.Count < head + 4 + length)
            More();
        try { return new Said(status, StrictJson.Parse([.. got.GetRange(head + 4, length)])); }
        catch (FormatException) { return new Said(status, default); }
    }

    Said Put(string id, byte[] document, int first = 0, int? last = null, params (string name, string? value)[] change)
    {
        int end = last ?? document.Length - 1;
        var headers = new Dictionary<string, string?>
        {
            ["Content-Type"] = Route.MediaType, ["SkyTouch-SHA256"] = Sha256(document), ["Content-Length"] = (end + 1 - first).ToString()
        };
        if (first != 0 || end != document.Length - 1)
            headers["Content-Range"] = $"bytes {first}-{end}/{document.Length}";
        foreach (var (name, value) in change)
            headers[name] = value;
        return Ask("PUT", Place(id), document[first..(end + 1)], headers);
    }
    static string Sha256(byte[] data) => Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant();

    void Broken(byte[] document, int cut)
    {
        var id = NewId();
        try
        {
            var (client, stream) = Connect();
            using var _ = client;
            using var __ = stream;
            stream.Write(Encoding.ASCII.GetBytes($"PUT {Place(id)} HTTP/1.1\r\nHost: {host}:{port}\r\nContent-Type: {Route.MediaType}\r\nSkyTouch-SHA256: {Sha256(document)}\r\nContent-Length: {document.Length}\r\n\r\n"));
            stream.Write(document.AsSpan(0, cut));
            stream.Flush();
            Thread.Sleep(200);
        }
        catch (Exception e) when (e is IOException or SocketException) { }
        Thread.Sleep(200);
        Said kept = Ask("GET", Place(id)), a = Put(id, document, cut);
        bool bKept = kept.Status == 200 && kept.Received == cut;
        Result($"broken at byte {cut}: kept, and the rest completes it", bKept && a.Refused, bKept ? a : kept);
    }

    public int Run()
    {
        try
        {
            var (client, stream) = Connect();
            stream.Dispose();
            client.Dispose();
        }
        catch (Exception e) when (e is IOException or SocketException) { throw new Exception($"No connection to {host}: {e.Message}"); }

        static JsonObject First() => new() { ["name"] = "LLHA", ["lat"] = 32.809, ["lng"] = 35.043, ["altFt"] = null, ["symbol"] = "" };
        static JsonObject Second() => new() { ["name"] = "TEST 1", ["lat"] = 32.4, ["lng"] = 34.8, ["altFt"] = 2500, ["speedKt"] = 100 };
        static JsonObject Third() => new() { ["name"] = "LLBG", ["lat"] = 32.011, ["lng"] = 34.887, ["altFt"] = null, ["symbol"] = "" };
        static byte[] With(string? key, JsonNode? value)
        {
            var d = new JsonObject
            {
                ["icd"] = "skytouch.route", ["version"] = 1, ["sender"] = new JsonObject { ["name"] = "Route Sync tester" }, ["overwrite"] = "ask", ["waypoints"] = new JsonArray(First(), Second(), Third())
            };
            if (key != null)
                d[key] = value;
            return Encoding.UTF8.GetBytes(d.ToJsonString());
        }
        static byte[] Waypoint(JsonObject w) => With("waypoints", new JsonArray(First(), w, Third()));
        static byte[] Changed(string key, JsonNode value)
        {
            var w = Second();
            w[key] = value;
            return Waypoint(w);
        }
        byte[] good = With(null, null);
        // refused by its content (no altFt), so it can go all the way without touching the flight plan
        byte[] harmless = [.. Waypoint(new() { ["name"] = "NO ALTITUDE", ["lat"] = 32.4, ["lng"] = 34.8 }), .. Enumerable.Repeat((byte)' ', 3000)];

        Console.WriteLine("What it is");
        var a = Ask("GET", Route.Root);
        Result($"GET {Route.Root}: skytouch.route, version 1", a.Status == 200 && a.Value.Get("icd").Text() == "skytouch.route" && a.Value.Get("versions").Items().Any(v => ((JsonElement?)v).Number() == 1), a);
        Result("it says its limits and symbols", a.Value.Get("maxBytes").Number() != null && a.Value.Get("maxWaypoints").Number() != null
            && !Route.symbols.Except(a.Value.Get("symbols").Items().Select(s => ((JsonElement?)s).Text())).Any(), a);

        Console.WriteLine("Transport");
        Result("an unknown transfer: 404", (a = Ask("GET", Place(NewId()))).Status == 404, a);
        Result("a whole document arrives and is judged", (a = Put(NewId(), harmless)).Refused, a);
        var id = NewId();
        a = Put(id, harmless, 0, 399);
        Result("a piece: 200, receiving, receivedBytes 400", a.Status == 200 && a.State == "receiving" && a.Received == 400, a);
        a = Put(id, harmless, 900, 999);
        Result("a gap: 409, receivedBytes 400", a.Status == 409 && a.Received == 400, a);
        a = Put(id, harmless, 300, 1199);
        Result("bytes sent again are ignored", a.Status == 200 && a.Received == 1200, a);
        a = Put(id, harmless, 1200);
        Result("the rest: put together right", a.Refused && a.Received == harmless.Length, a);
        a = Put(id, harmless);
        Result("sent again when finished: only its status", a.State == "failed", a);
        a = Put(id, good);
        Result("another document with the same id: 409", a.Status == 409 && a.Value.Get("receivedBytes") is null, a);
        a = Put(NewId(), harmless, 500);
        Result("the end of an unknown transfer: 409, receivedBytes 0", a.Status == 409 && a.Received == 0, a);
        foreach (int cut in new[] { 1, 777, harmless.Length - 1 })
            Broken(harmless, cut);
        a = Put(NewId(), harmless, 0, null, ("SkyTouch-SHA256", new string('0', 64)));
        Result("a damaged document (another SHA-256): 422", a.Refused, a);
        id = NewId();
        Put(id, harmless, 0, 99);
        a = Ask("DELETE", Place(id));
        Result("DELETE: cancelled", a.Status == 200 && a.State == "cancelled", a);

        Console.WriteLine("Requests it must refuse");
        void Status(string what, int wanted, Said said) => Result($"{what}: {wanted}", said.Status == wanted, said);
        Status("a web page (Origin)", 403, Put(NewId(), harmless, 0, null, ("Origin", "https://example.com")));
        Status("an internet name (Host)", 403, Put(NewId(), harmless, 0, null, ("Host", "example.com")));
        Status("no SkyTouch-SHA256", 400, Put(NewId(), harmless, 0, null, ("SkyTouch-SHA256", null)));
        Status("another Content-Type", 415, Put(NewId(), harmless, 0, null, ("Content-Type", "application/json")));
        Status("POST", 405, Ask("POST", Place(NewId()), "{}"u8.ToArray(), new() { ["Content-Type"] = Route.MediaType, ["Content-Length"] = "2" }));

        Console.WriteLine("Documents it must refuse");
        foreach (var (what, document) in new (string, byte[])[]
        {
            ("not JSON", "{\"icd\":"u8.ToArray()), ("another icd", With("icd", "other")), ("version 2", With("version", 2)), ("no sender", With("sender", new JsonObject())),
            ("one waypoint", With("waypoints", new JsonArray(First()))), ("501 waypoints", With("waypoints", new JsonArray([.. Enumerable.Range(0, 501).Select(_ => Second())]))),
            ("overwrite \"yes\"", With("overwrite", "yes")), ("a local departure time", With("departureTime", "2026-12-30T08:15")),
            ("no altitude", Waypoint(new() { ["name"] = "A", ["lat"] = 32, ["lng"] = 34 })), ("neither name nor position", Waypoint(new() { ["altFt"] = 1000 })),
            ("lat without lng", Waypoint(new() { ["name"] = "A", ["lat"] = 32, ["altFt"] = 1000 })), ("lat 91", Changed("lat", 91)), ("speed 5 kt", Changed("speedKt", 5)),
            ("an unknown symbol", Changed("symbol", "tank")), ("a picture from the web", Changed("symbol", "https://example.com/a.png")), ("markup in a name", Changed("name", "<b>A</b>"))
        })
            Result(what, (a = Put(NewId(), document)).Refused, a);

        if (bLoad)
        {
            Console.WriteLine("A good route (\"ask\"): answer in SkyTouch, 60 seconds");
            id = NewId();
            a = Put(id, good);
            for (var time = Stopwatch.StartNew(); a.State is "checking" or "waitingForPilot" && time.Elapsed.TotalSeconds < 60; a = Ask("GET", Place(id)))
                Thread.Sleep(1000);
            Result("the route is loaded or declined", a.State is "loaded" or "declined", a);
            Console.WriteLine($"         state: {a.State} {a.Value.Get("warnings")}");
        }
        Console.WriteLine($"{ok} ok, {bad} faults");
        return (bad > 0) ? 1 : 0;
    }
}
