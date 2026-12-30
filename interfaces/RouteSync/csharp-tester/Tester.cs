// Tester of the SkyTouch Route Sync interface, version 1. https://skytouch.app/external-interfaces#route
using SkyTouch.Interfaces;

const string usage = """
      dotnet run --project csharp-tester -- listen [--port 14000] [--answer loaded|declined] [--cut 400] [--seconds 60]
            You write a SENDER: this stands in for SkyTouch, is found like it, and says what is wrong with each request and route.
            --cut: breaks the first connection of each transfer after so many bytes; your sender must go on from there.
      dotnet run --project csharp-tester -- check 192.168.1.20 [--port 14000] [--https SHA256] [--load]
            You have a SkyTouch (or another receiver): asks it everything the interface promises. The flight plan is not touched:
            the documents it sends are refused on purpose. --load sends a good route at the end (with "ask").

    Exit code 0: no fault found.
    """;

return Arguments.Run(usage, () =>
{
    var a = new Arguments(args, ["--port", "--answer", "--cut", "--seconds", "--https"], ["--load"]);
    var end = Arguments.EndOfTester();
    if (a.Word(0) == "listen")
    {
        var answer = a.Text("--answer") ?? "loaded";
        if (answer is not ("loaded" or "declined"))
            throw new UsageException("--answer: loaded or declined");
        return new StandIn(answer, a.Number("--cut") ?? 0).Listen(a.Number("--port") ?? 14000, a.Seconds ?? 0, end);
    }
    if (a.Word(0) != "check" || a.Word(1) is not string host)
        throw new UsageException("listen, or check and a host");
    var sha256 = a.Text("--https");
    return new Checker(host, a.Number("--port") ?? (sha256 == null ? 14000 : 14443), sha256, a.Has("--load")).Run();
});
