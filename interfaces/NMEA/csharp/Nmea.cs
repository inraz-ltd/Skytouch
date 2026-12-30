// The NMEA 0183 sentences SkyTouch reads. .NET 8, nothing else needed.
using static System.FormattableString;

namespace SkyTouch.Interfaces;

public sealed record Fix(DateTime Utc, double Lat, double Lng, double AltM, double SpeedKt, double TrackDeg);

public static class Nmea
{
    public static string Sentence(string body)
    {
        int checksum = 0;
        foreach (char c in body)
            checksum ^= c;
        return $"${body}*{checksum:X2}\r\n";
    }

    /// <summary>What a receiver says once a second. SkyTouch uses RMC, and the GGA of the same time for the altitude</summary>
    /// <param name="talker">"GP" = GPS only, "GN" = several satellite systems</param>
    public static string Second(string talker, Fix f)
    {
        // Invariant: never a decimal comma, whatever the user's language
        string time = Invariant($"{f.Utc:HHmmss.ff}"), place = Angle(f.Lat, 'N', 'S', 2) + "," + Angle(f.Lng, 'E', 'W', 3);
        string track = f.SpeedKt > 0.5 ? Invariant($"{f.TrackDeg:F1}") : "";            // standing: receivers leave it empty
        return Sentence(Invariant($"{talker}RMC,{time},A,{place},{f.SpeedKt:F1},{track},{f.Utc:ddMMyy},,,A"))
             + Sentence(Invariant($"{talker}VTG,{track},T,,M,{f.SpeedKt:F1},N,{f.SpeedKt * 1.852:F1},K,A"))
             + Sentence(Invariant($"{talker}GGA,{time},{place},1,12,0.80,{f.AltM:F1},M,18.0,M,,"))
             + Sentence($"{talker}GSA,A,3,02,05,07,09,13,15,,,,,,,1.50,0.80,1.30")
             + Sentence("GPGSV,1,1,02,02,45,213,40,05,30,120,38");
    }

    /// <summary>degrees -> ddmm.mmmmm,N</summary>
    static string Angle(double value, char plus, char minus, int digits)
    {
        long n = (long)Math.Round(Math.Abs(value) * 60 * 100000);           // rounded first: never 60.00000 minutes
        return (n / 6000000).ToString("D" + digits) + Invariant($"{n % 6000000 / 100000.0:00.00000},") + (value >= 0 ? plus : minus);
    }
}
