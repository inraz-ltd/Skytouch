# NMEA 0183

GPS receivers on a serial port. https://skytouch.app/external-interfaces#gps

**Does SkyTouch read this receiver?** Not while SkyTouch is connected to it:

```
python tester.py COM3
python tester.py COM3 --baud auto                 finds the baud rate to set in SkyTouch
python tester.py samples/gn.nmea                  a recorded file
```

**No receiver at hand.** The sample is one. With a pair of virtual serial ports (com0com) it writes to one end, and SkyTouch connects to the other:

```
python sample.py COM10 --baud 38400
python sample.py COM10 --talker GP
```

A virtual pair passes everything on whatever the baud rates are: a wrong rate shows only with a real port.

The same in C++ and C# (how to build them: [README](../README.md)):

```
../build/nmea_sample COM10 --baud 38400
../build/nmea_tester COM3 --baud auto
dotnet run --project csharp -- COM10 --baud 38400
dotnet run --project csharp-tester -- COM3 --baud auto
```

The sentences: `cpp/nmea.hpp`, `csharp/Nmea.cs`. The serial port in C++: `cpp/serialport.hpp`.
