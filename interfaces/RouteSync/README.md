# Route Sync

Another app sends a route to SkyTouch. https://skytouch.app/external-interfaces#route

```
python sample.py find
python sample.py send samples/route.json
python sample.py send samples/route.json --break-at 400
```

**You write a sender.** Run the tester instead of SkyTouch. It is announced in the network like SkyTouch and names every fault:

```
python tester.py listen
python tester.py listen --cut 300        breaks your connection once: you must go on from there
python tester.py listen --answer declined
```

**You have a SkyTouch, or write a receiver.** 37 questions. The flight plan stays as it is; `--load` sends a good route at the end:

```
python tester.py check 192.168.1.20
python tester.py check 192.168.1.20 --https <SHA-256 from SkyTouch's settings>
```

The same in C++ and C# (how to build them: [README](../README.md)):

```
../build/route_sample send samples/route.json
../build/route_tester listen
dotnet run --project csharp -- send samples/route.json
dotnet run --project csharp-tester -- check 192.168.1.20
```

Without a file these samples send the route made in their code. The sender, to take into your own program: `cpp/route_sync.hpp` (with
`../Common/cpp/skytouch.hpp`), `csharp/RouteSender.cs`.

Two SkyTouch on one computer have different ports: `find` lists both, choose with `--host` and `--port`.
