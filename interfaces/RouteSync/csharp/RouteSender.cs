// Sends a route to SkyTouch: SkyTouch Route Sync, version 1. https://skytouch.app/external-interfaces#route
// .NET 8, nothing else needed: take this file into your own program.
using System.Net;
using System.Net.Http.Headers;
using System.Net.Security;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SkyTouch.Interfaces;

/// <summary>The answer is no, or there is no answer: sending it again does not help</summary>
public sealed class RouteRefusedException(string message) : Exception(message);

public sealed class RouteSender : IDisposable
{
    readonly HttpClient http;
    readonly string routes;
    bool bWrongCertificate;

    /// <summary>What happens meanwhile</summary>
    public Action<string>? Tell { get; init; }
    /// <summary>Breaks the connection there once, to try it</summary>
    public int? BreakAt { get; set; }

    /// <param name="certificateSha256">null = HTTP. HTTPS: the device's certificate is its own, known by this (Settings / General)</param>
    public RouteSender(string host, int port, string path = "/routesync/v1", string? certificateSha256 = null)
    {
        var handler = new SocketsHttpHandler { AllowAutoRedirect = false, UseProxy = false, ConnectTimeout = TimeSpan.FromSeconds(15) };
        if (certificateSha256 != null)
        {
            var expected = certificateSha256.Replace(":", "").Replace(" ", "");
            handler.SslOptions = new SslClientAuthenticationOptions
            {
                // checked here instead of by an authority
                RemoteCertificateValidationCallback = (_, certificate, _, _) =>
                {
                    bool bGood = certificate != null && certificate.GetCertHashString(HashAlgorithmName.SHA256).Equals(expected, StringComparison.OrdinalIgnoreCase);
                    bWrongCertificate |= !bGood;
                    return bGood;
                }
            };
        }
        http = new HttpClient(handler) { Timeout = TimeSpan.FromSeconds(30) };
        routes = new UriBuilder(certificateSha256 != null ? "https" : "http", host, port, path + "/routes/").Uri.ToString();
    }

    /// <summary>Sends it and goes on after broken connections; returns what became of it ("state": loaded, declined, invalid ...)</summary>
    public async Task<JsonObject> SendAsync(byte[] document, CancellationToken cancel = default)
    {
        var url = routes + Guid.NewGuid();              // a new route = a new id; the same id again = going on with this one
        var sha256 = Convert.ToHexString(SHA256.HashData(document)).ToLowerInvariant();
        int start = 0;
        JsonObject said = [];
        for (int tries = 0; ;)
        {
            try
            {
                if (tries > 0)          // how much came through?
                {
                    (var status, said) = await AskAsync(HttpMethod.Get, url, null, cancel);
                    start = (status == HttpStatusCode.OK) ? (int?)said["receivedBytes"] ?? 0 : 0;
                    Tell?.Invoke($"going on at byte {start} of {document.Length}");
                }
                if (start < document.Length)
                {
                    var body = new Part(document, start, (BreakAt > start && BreakAt < document.Length) ? BreakAt : null);
                    if (body.BreakAt != null)
                        BreakAt = null;
                    body.Headers.ContentType = new MediaTypeHeaderValue("application/vnd.skytouch.route+json");
                    body.Headers.Add("SkyTouch-SHA256", sha256);
                    if (start > 0)
                        body.Headers.ContentRange = new ContentRangeHeaderValue(start, document.Length - 1, document.Length);
                    (var status, said) = await AskAsync(HttpMethod.Put, url, body, cancel);
                    if (status == HttpStatusCode.Conflict && said["receivedBytes"] != null)
                        throw new HttpRequestException("SkyTouch has another part of it");
                    if (status is not (HttpStatusCode.OK or HttpStatusCode.UnprocessableEntity))
                        throw new RouteRefusedException($"Refused, HTTP {(int)status}: {said["error"]}");
                }
                break;
            }
            catch (Exception e) when (IsBroken(e, cancel))
            {
                if (++tries > 8)
                    throw new RouteRefusedException("No connection to SkyTouch: " + e.Message);
                Tell?.Invoke($"connection broken ({(e.InnerException ?? e).Message}), again");
                await Task.Delay(Math.Min(5000, 500 * tries), cancel);
            }
        }
        // what became of it: the pilot may be asked
        string? last = null;
        for (int lost = 0; said["state"]?.ToString() is "receiving" or "checking" or "waitingForPilot";)
        {
            if (last != said["state"]!.ToString())
                Tell?.Invoke(last = said["state"]!.ToString());
            await Task.Delay(1000, cancel);
            try
            {
                (var status, var now) = await AskAsync(HttpMethod.Get, url, null, cancel);
                if (status != HttpStatusCode.OK)
                    throw new RouteRefusedException("SkyTouch does not know the transfer any more");
                said = now;
                lost = 0;
            }
            catch (Exception e) when (IsBroken(e, cancel))
            {
                if (++lost > 30)
                    throw new RouteRefusedException("No connection to SkyTouch: " + e.Message);
            }
        }
        return said;
    }

    // the connection, or no answer in time: worth another try
    static bool IsBroken(Exception e, CancellationToken cancel) => e is HttpRequestException or IOException or TaskCanceledException && !cancel.IsCancellationRequested;

    async Task<(HttpStatusCode status, JsonObject said)> AskAsync(HttpMethod method, string url, HttpContent? body, CancellationToken cancel)
    {
        using var request = new HttpRequestMessage(method, url) { Content = body };
        try
        {
            using var answer = await http.SendAsync(request, cancel);
            var text = await answer.Content.ReadAsStringAsync(cancel);
            try { return (answer.StatusCode, JsonNode.Parse(text) as JsonObject ?? []); }
            catch (JsonException) { throw new RouteRefusedException($"HTTP {(int)answer.StatusCode}, not an answer of SkyTouch"); }
        }
        catch (HttpRequestException) when (bWrongCertificate)
        {
            throw new RouteRefusedException("Not the SkyTouch this SHA-256 belongs to: nothing sent");
        }
    }

    public void Dispose() => http.Dispose();

    // the document from a byte on, with its length: SkyTouch takes no chunked body
    sealed class Part(byte[] document, int start, int? breakAt) : HttpContent
    {
        public int? BreakAt => breakAt;
        protected override bool TryComputeLength(out long length)
        {
            length = document.Length - start;
            return true;
        }
        protected override async Task SerializeToStreamAsync(Stream stream, TransportContext? context)
        {
            await stream.WriteAsync(document.AsMemory(start, (breakAt ?? document.Length) - start));
            if (breakAt == null)
                return;
            await stream.FlushAsync();
            await Task.Delay(200);
            throw new IOException("broken on purpose");
        }
    }
}
