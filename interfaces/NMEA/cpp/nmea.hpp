// The NMEA 0183 sentences SkyTouch reads. C++17, nothing else needed.
#pragma once
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>

namespace nmea {

inline std::string sentence(const std::string& body) {
    unsigned checksum = 0;
    for (unsigned char c : body) checksum ^= c;
    char end[8];
    std::snprintf(end, sizeof end, "*%02X\r\n", checksum);
    return "$" + body + end;
}

// a number with so many decimals; never a decimal comma, whatever the user's language
inline std::string fixed(double value, int decimals, int width = 0) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::fixed << std::setprecision(decimals) << std::setfill('0') << std::setw(width) << value;
    return out.str();
}

// degrees -> ddmm.mmmmm,N (latitude: 2 digits, longitude: 3)
inline std::string angle(double value, char plus, char minus, int digits) {
    const long long n = std::llround(std::fabs(value) * 60 * 100000);        // rounded first: never 60.00000 minutes
    return fixed(static_cast<double>(n / 6000000), 0, digits) + fixed(static_cast<double>(n % 6000000) / 100000, 5, 8) + "," + (value >= 0 ? plus : minus);
}

struct Fix {
    std::chrono::system_clock::time_point utc;
    double lat = 0, lng = 0, altM = 0, speedKt = 0, trackDeg = 0;
};

// What a receiver says once a second. SkyTouch uses RMC, and the GGA of the same time for the altitude.
// talker: "GP" = GPS only, "GN" = several satellite systems
inline std::string second(const std::string& talker, const Fix& f) {
    using namespace std::chrono;
    const long long ms = duration_cast<milliseconds>(f.utc.time_since_epoch()).count();
    const long long days = ms / 86400000, s = ms % 86400000 / 1000;
    // the date of a day number (Howard Hinnant, "chrono-compatible low-level date algorithms")
    const long long z = days + 719468, era = z / 146097, doe = z % 146097;
    const long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    const int day = static_cast<int>(doy - (153 * mp + 2) / 5 + 1), month = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
    const int year = static_cast<int>(yoe + era * 400 + (month <= 2 ? 1 : 0));
    char time[16], date[16];
    std::snprintf(time, sizeof time, "%02d%02d%02d.%02d", static_cast<int>(s / 3600), static_cast<int>(s / 60 % 60), static_cast<int>(s % 60), static_cast<int>(ms % 1000 / 10));
    std::snprintf(date, sizeof date, "%02d%02d%02d", day, month, year % 100);

    const std::string place = angle(f.lat, 'N', 'S', 2) + "," + angle(f.lng, 'E', 'W', 3), speed = fixed(f.speedKt, 1);
    const std::string track = f.speedKt > 0.5 ? fixed(f.trackDeg, 1) : "";          // standing: receivers leave it empty
    return sentence(talker + "RMC," + time + ",A," + place + "," + speed + "," + track + "," + date + ",,,A")
         + sentence(talker + "VTG," + track + ",T,,M," + speed + ",N," + fixed(f.speedKt * 1.852, 1) + ",K,A")
         + sentence(talker + "GGA," + time + "," + place + ",1,12,0.80," + fixed(f.altM, 1) + ",M,18.0,M,,")
         + sentence(talker + "GSA,A,3,02,05,07,09,13,15,,,,,,,1.50,0.80,1.30")
         + sentence("GPGSV,1,1,02,02,45,213,40,05,30,120,38");
}

}  // namespace nmea
