// GDL90 messages as SkyTouch reads them. .NET 8, nothing else needed: take this file into your own program.
//
// The frame, the Heartbeat, the Ownship and the Traffic Report: GDL 90 Data Interface Specification, 560-1058-00 Rev A.
// AHRS: https://www.foreflight.com/connect/spec/ . Drawing (id 0x60): https://skytouch.app/external-interfaces#drawing
using System.Buffers.Binary;
using System.Diagnostics.CodeAnalysis;
using System.Text;

namespace SkyTouch.Interfaces;

/// <summary>An aircraft; a null value is "not known"</summary>
public sealed record Aircraft
{
    /// <summary>24 bits</summary>
    public required uint Address { get; init; }
    public required double Lat { get; init; }
    public required double Lng { get; init; }
    public double? AltFt { get; init; }
    public double? SpeedKt { get; init; }
    /// <summary>true track</summary>
    public double TrackDeg { get; init; }
    public double VerticalFpm { get; init; }
    /// <summary>at most 8: A-Z, 0-9</summary>
    public string Callsign { get; init; } = "";
    /// <summary>1 = light</summary>
    public byte Emitter { get; init; } = 1;
    public bool Airborne { get; init; } = true;
}

/// <summary>An attitude; a null value is "not known"</summary>
public sealed record Attitude(double? Roll, double? Pitch, double? Heading, bool Magnetic);

/// <summary>Makes whole frames (one frame is one datagram), and reads them</summary>
public static class Gdl90
{
    public const byte HeartbeatId = 0x00, OwnshipId = 0x0A, GeoAltitudeId = 0x0B, TrafficId = 0x14, DrawingId = 0x60, ForeFlightId = 0x65;
    public const int DrawingPart = 1024;

    /// <summary>Once a second</summary>
    public static byte[] Heartbeat(TimeSpan utcTimeOfDay)
    {
        int s = (int)utcTimeOfDay.TotalSeconds;
        return Frame([HeartbeatId, 0x81, (byte)(0x01 | ((s >> 16) & 1) << 7), (byte)s, (byte)(s >> 8), 0, 0]);
    }

    /// <summary>The aircraft itself, once a second at least</summary>
    public static byte[] Ownship(Aircraft a) => Report(OwnshipId, a);

    /// <summary>Another aircraft, once a second</summary>
    public static byte[] Traffic(Aircraft a) => Report(TrafficId, a);

    static byte[] Report(byte id, Aircraft a)
    {
        int altitude = a.AltFt is double alt ? Math.Clamp(Rounded((alt + 1000) / 25), 0, 0xFFE) : 0xFFF;
        int speed = a.SpeedKt is double kt ? Math.Clamp(Rounded(kt), 0, 0xFFE) : 0xFFF;
        int climb = Math.Clamp(Rounded(a.VerticalFpm / 64), -510, 510) & 0xFFF;
        var m = new List<byte>(28) { id, 0 };
        Big(m, (int)a.Address, 3);
        Big(m, Rounded(a.Lat * 0x800000 / 180), 3);
        Big(m, Rounded(a.Lng * 0x800000 / 180), 3);
        Big(m, altitude << 4 | (a.Airborne ? 8 : 0) | 1, 2);        // 1: a true track
        m.Add(0xAA);                                                // how exact the position is: NIC 10, NACp 10
        Big(m, speed << 12 | climb, 3);
        m.Add((byte)Rounded(a.TrackDeg * 256 / 360));
        m.Add(a.Emitter);
        m.AddRange(Encoding.ASCII.GetBytes(a.Callsign.ToUpperInvariant().PadRight(8)[..8]));
        m.Add(0);
        return Frame([.. m]);
    }

    /// <summary>ForeFlight AHRS, 5 times a second; null = not known</summary>
    public static byte[] Ahrs(double? roll, double? pitch, double? headingTrue, double? iasKt = null, double? tasKt = null)
    {
        static int Tenths(double? v) => v is double d ? Rounded(d * 10) : 0x7FFF;
        static int Speed(double? v) => v is double d ? Rounded(d) : 0xFFFF;
        int heading = headingTrue is double h ? Rounded((h - 360 * Math.Floor(h / 360)) * 10) % 3600 : 0xFFFF;
        var m = new List<byte>(12) { ForeFlightId, 1 };
        foreach (int v in new[] { Tenths(roll), Tenths(pitch), heading, Speed(iasKt), Speed(tasKt) })
            Big(m, v, 2);
        return Frame([.. m]);
    }

    /// <summary>The frames of a drawing</summary>
    /// <param name="json">the "draw" command, or a list of them</param>
    /// <param name="number">the same while the text is the same</param>
    public static List<byte[]> Drawing(string json, ushort number)
    {
        var text = Encoding.UTF8.GetBytes(json);
        int count = Math.Max(1, (text.Length + DrawingPart - 1) / DrawingPart);
        uint crc = Crc32(text);
        var frames = new List<byte[]>(count);
        for (int i = 0; i < count; i++)
        {
            var piece = text.AsSpan(i * DrawingPart, Math.Min(DrawingPart, text.Length - i * DrawingPart));
            var m = new byte[13 + piece.Length];
            m[0] = DrawingId;
            m[1] = m[2] = 1;
            BinaryPrimitives.WriteUInt16BigEndian(m.AsSpan(3), number);
            BinaryPrimitives.WriteUInt16BigEndian(m.AsSpan(5), (ushort)i);
            BinaryPrimitives.WriteUInt16BigEndian(m.AsSpan(7), (ushort)count);
            BinaryPrimitives.WriteUInt32BigEndian(m.AsSpan(9), crc);        // of the whole text, in each part
            piece.CopyTo(m.AsSpan(13));
            frames.Add(Frame(m));
        }
        return frames;
    }

    /// <param name="message">its id and data</param>
    static byte[] Frame(byte[] message)
    {
        ushort fcs = Fcs(message);
        var frame = new List<byte>(message.Length + 8) { 0x7E };
        foreach (byte b in message.Append((byte)fcs).Append((byte)(fcs >> 8)))      // low byte first
        {
            if (b is 0x7D or 0x7E)
            {
                frame.Add(0x7D);
                frame.Add((byte)(b ^ 0x20));
            }
            else
                frame.Add(b);
        }
        frame.Add(0x7E);
        return [.. frame];
    }

    static ushort Fcs(ReadOnlySpan<byte> message)
    {
        ushort fcs = 0;
        foreach (byte b in message)
        {
            int t = fcs & 0xFF00;
            for (int i = 0; i < 8; i++)
                t = (t << 1) ^ ((t & 0x8000) != 0 ? 0x1021 : 0);
            fcs = (ushort)(t ^ (fcs << 8) ^ b);
        }
        return fcs;
    }

    static int Rounded(double v) => (int)Math.Round(v);

    static void Big(List<byte> to, int value, int bytes)
    {
        for (int i = bytes - 1; i >= 0; i--)
            to.Add((byte)(value >> (8 * i)));
    }

    public static uint Crc32(byte[] data)              // as in zip and PNG
    {
        uint crc = 0xFFFFFFFF;
        foreach (byte b in data)
        {
            crc ^= b;
            for (int i = 0; i < 8; i++)
                crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320 : 0);
        }
        return ~crc;
    }

    // -- reading ------------------------------------------------------------------------------------------------------------
    /// <summary>The message in a datagram, without its FCS; false: "wrong" says why</summary>
    public static bool TryUnframe(byte[] datagram, [NotNullWhen(true)] out byte[]? message, [NotNullWhen(false)] out string? wrong)
    {
        message = null;
        wrong = null;
        if (datagram.Length < 5 || datagram[0] != 0x7E || datagram[^1] != 0x7E)
            wrong = "a datagram is one message between two flag bytes 0x7E";
        else if (datagram.AsSpan(1, datagram.Length - 2).Contains((byte)0x7E))
            wrong = "more than one message in the datagram: SkyTouch reads one message in each";
        if (wrong != null)
            return false;
        var all = new List<byte>(datagram.Length);
        for (int i = 1; i < datagram.Length - 1; i++)
        {
            if (datagram[i] != 0x7D)
                all.Add(datagram[i]);
            else if (datagram[++i] is 0x5D or 0x5E)
                all.Add((byte)(datagram[i] ^ 0x20));
            else
            {
                wrong = "byte stuffing: after 0x7D only 0x5D or 0x5E";
                return false;
            }
        }
        if (all.Count < 3)
        {
            wrong = "an empty message";
            return false;
        }
        byte[] bare = [.. all[..^2]];
        int said = all[^2] | all[^1] << 8, right = Fcs(bare);
        if (said != right)
        {
            wrong = $"FCS 0x{said:X4}, it must be 0x{right:X4} (low byte first)";
            return false;
        }
        message = bare;
        return true;
    }

    /// <summary>An Ownship or Traffic Report: 28 bytes</summary>
    /// <param name="trackKind">1 = true track, 2 magnetic heading, 3 true heading, 0 none</param>
    public static Aircraft ReadReport(byte[] m, out int trackKind)
    {
        int Big3(int at) => m[at] << 16 | m[at + 1] << 8 | m[at + 2];
        double Angle(int at) => (Big3(at) << 8 >> 8) * 180.0 / 0x800000;            // 24 bits with a sign
        int altitude = m[11] << 4 | m[12] >> 4, speed = m[14] << 4 | m[15] >> 4, climb = ((m[15] & 0xF) << 8 | m[16]) << 20 >> 20;
        trackKind = m[12] & 3;
        return new Aircraft
        {
            Address = (uint)Big3(2), Lat = Angle(5), Lng = Angle(8),
            AltFt = (altitude == 0xFFF) ? null : altitude * 25 - 1000, SpeedKt = (speed == 0xFFF) ? null : speed,
            TrackDeg = m[17] * 360 / 256.0, VerticalFpm = (climb == -2048) ? 0 : climb * 64, Airborne = (m[12] & 8) != 0, Emitter = m[18],
            Callsign = string.Concat(m[19..27].Select(b => b is >= 32 and < 127 ? (char)b : '?')).Trim()
        };
    }

    /// <summary>ForeFlight AHRS: 12 bytes</summary>
    public static Attitude ReadAhrs(byte[] m)
    {
        double? Tenths(int at) => BinaryPrimitives.ReadInt16BigEndian(m.AsSpan(at)) is var v && v == 0x7FFF ? null : v / 10.0;
        int heading = BinaryPrimitives.ReadUInt16BigEndian(m.AsSpan(6));
        return new Attitude(Tenths(2), Tenths(4), (heading == 0xFFFF) ? null : (heading & 0x7FFF) / 10.0, heading != 0xFFFF && (heading & 0x8000) != 0);
    }
}
