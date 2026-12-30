# SkyTouch interfaces: samples and testers

A folder for each protocol, with the same sample and the same tester in Python, C++ and C#. The sample speaks the protocol to SkyTouch; the
tester says what is wrong with your program, or with a receiver, whatever language that is written in. The three testers judge the same.

| Folder | Protocol | Sample | Tester |
|---|---|---|---|
| [RouteSync](RouteSync/README.md) | Routes over HTTP / HTTPS | finds SkyTouch, sends a route, goes on after a break | stands in for SkyTouch, or checks a SkyTouch |
| [GDL90](GDL90/README.md) | Position, traffic, attitude and drawings over UDP | a made-up receiver in flight | listens in the place of SkyTouch |
| [NMEA](NMEA/README.md) | GPS receivers on a serial port | a made-up receiver | reads a receiver as SkyTouch does |

What each protocol says: https://skytouch.app/external-interfaces

## Python: `sample.py`, `tester.py`

Python 3.8 or later, nothing to install.

## C++: `cpp`

C++17, no libraries; Windows, Linux, macOS. Each `cpp` folder has the protocol in a header for your own program, and `sample.cpp` and `tester.cpp` that use it.

```
build-cpp.cmd                                                                       Windows, Visual Studio
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build               everywhere
```

They land in `build`: `route_sample`, `route_tester`, `gdl90_sample`, `gdl90_tester`, `nmea_sample`, `nmea_tester`. Only routes over HTTPS need a library: CMake takes OpenSSL when it finds it.

## C#: `csharp`, `csharp-tester`

.NET 8 or later; Windows, Linux, macOS. In the folder of a protocol:

```
dotnet run --project csharp -- find                     the sample
dotnet run --project csharp-tester -- listen            the tester
```

No packages, except Microsoft's `System.IO.Ports` for the serial port.

The options are the same in every language. `Common` has what the C++ and C# samples share.

Two more interfaces have their own tools: plugins (https://skytouch.app/plugin-developers) and the fleet API (https://skytouch.app/fleet-api).
