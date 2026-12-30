# GDL90

Position, traffic, attitude, and SkyTouch's own message for drawings on the map. https://skytouch.app/external-interfaces#gdl90

```
python sample.py fly                              an aircraft that turns, two others, a filled area
python sample.py draw samples/drawing.json        only your drawing
```

In SkyTouch choose Traffic / ADS-B traffic to see the other aircraft.

**You write a sender.** The tester listens in the place of SkyTouch and names every fault: frame, FCS, lengths, values, the parts and the text
of a drawing, and how often you send.

```
python tester.py --seconds 30 --verbose
```

SkyTouch on the same computer has port 4000 already: close it, or use `--port` here and in your sender.
GDL90 has no answers, so nothing can ask a SkyTouch whether it understood: look at its map.

The same in C++ and C# (how to build them: [README](../README.md)):

```
../build/gdl90_sample fly
../build/gdl90_tester --seconds 30 --verbose
dotnet run --project csharp -- fly
dotnet run --project csharp-tester -- --seconds 30 --verbose
```

The messages, to take into your own program: `cpp/gdl90.hpp`, `csharp/Gdl90.cs`, `gdl90.py`.
