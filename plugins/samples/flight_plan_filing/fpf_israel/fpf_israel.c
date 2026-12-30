/*
 * fpf_israel - prepares the email that files a domestic flight plan in Israel. IT DOES NOT SEND IT.
 *
 * Flight Information (Modi'in Tayis, at Ben Gurion, 24 hours) takes flight plans by phone and email; no web page and no
 * interface for programs is published. So the plugin writes the email, and the pilot copies it into the mail program.
 *
 * Source (read December 2026): the Civil Aviation Authority's domestic AIP (Pamat Pnim Artzi) at gov.il, in Hebrew:
 *   procedure A-11 (update 1/26, 6 August 2026)     who files, where, until when, the approval, its validity, the closing
 *   procedure A-12 (update 2/26, 26 November 2026)  the office's phone numbers and addresses
 *   A-11 appendix B, the area flight form           THE EDITION OF UPDATE 4/21 (November 2021): the one of update 1/23 was not
 *                                                   found on the web. Compare Labels below with your copy of the AIP
 *   A-11 appendix A, the sample of a route flight plan: not found either; the text of A-11 says it is the ICAO form
 *
 * Two kinds of flight:
 *   route flight    on the published routes: the ICAO flight plan, to ais@iaa.gov.il (or by phone)
 *   area flight     (Tisat Merhav) outside them: the form of appendix B with every point flown over, to fpl@iaa.gov.il only
 *
 * Not covered: international flights, airspace closures (appendix C), requests that deviate from the AIP, public holidays
 * (the deadlines before a holiday are those before a weekend: the page says so).
 */
#include "../engine/fpf_engine.h"

#define MAIL_ROUTE "ais@iaa.gov.il"
#define MAIL_AREA  "fpl@iaa.gov.il"
#define PHONES     "03-9756215 / 6 / 7"

enum { X_KIND, X_LICENCE, X_COMPANY, X_PURPOSE, X_MARKS, X_APPROVALS, X_COORD };
static const FpfField extraFields[] = {
    { "x.kind", "This is a", FPF_EXTRA(X_KIND), FPF_SELECT, "=Route flight (published routes)|A=Area flight (outside them)", "An area flight is filed by email only, on the form of A-11", 0 },
    { "x.licence", "Pilot licence number", FPF_EXTRA(X_LICENCE), FPF_TEXT, "", "area flight", FPF_PILOT },
    { "x.company", "Company", FPF_EXTRA(X_COMPANY), FPF_TEXT, "", "area flight; empty = private", FPF_AIRCRAFT },
    { "x.purpose", "Purpose of the flight", FPF_EXTRA(X_PURPOSE), FPF_TEXT, "", "area flight; Hebrew is fine", 0 },
    { "x.marks", "The area flight", FPF_EXTRA(X_MARKS), FPF_CHECKS, "D=deviates from the AIP|A=has a CAA approval|W=is aerial work", "", 0 },
    { "x.detail", "Points, altitudes and times of an area flight", FPF_PLAN(detail), FPF_AREA, "", "Every point flown over: place, position (WGS-84), altitude, time. From SkyTouch's route: check it, add sites and landings", FPF_WIDE | FPF_LINES },
    { "x.approvals", "Approvals attached to the email", FPF_EXTRA(X_APPROVALS), FPF_TEXT, "", "firing zone, military airfield, CAA ...", FPF_WIDE },
    { "x.coord", "Coordination already made", FPF_EXTRA(X_COORD), FPF_TEXT, "", "with whom, name", FPF_WIDE },
};

static int IsArea(const FpfPlan* p) { return p->extra[X_KIND][0] == 'A'; }

/* ---- Israel's local time: UTC+2; UTC+3 from the Friday before the last Sunday of March, 02:00, to the last Sunday of
   October, 02:00 (Time Determination Law). As seconds "since 1970" of the local clock ---- */

static int WeekDay(long long days) { return (int)(((days + 4) % 7 + 7) % 7); }      /* 0 = Sunday */

static long long LastSunday(int year, int month)        /* March, October: 31 days */
{
    long long d = DaysFromCivil(year, month, 31);
    return d - WeekDay(d);
}

static long long LocalTime(long long utc)
{
    int y, m, d;
    CivilFromDays(utc / 86400, &y, &m, &d);
    return utc + (((utc >= (LastSunday(y, 3) - 2) * 86400) && (utc < LastSunday(y, 10) * 86400 - 3600)) ? 3 : 2) * 3600;
}

static void LocalText(long long local, char* out, int size)     /* "Thu 24/12/2026 15:00" */
{
    static const char* const days[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    int y, m, d, s = (int)(local % 86400);
    CivilFromDays(local / 86400, &y, &m, &d);
    snprintf(out, (size_t)size, "%s %02d/%02d/%04d %02d:%02d", days[WeekDay(local / 86400)], d, m, y, s / 3600, s / 60 % 60);
}

/* from when to when the flight plan may be handed in (local time), A-11 section 3.d. bLate: the last chance after `to` */
static void Window(const FpfPlan* p, long long* from, long long* to, long long* late)
{
    long long etd = LocalTime(PlanEtd(p)), day = etd / 86400;
    int s = (int)(etd % 86400), w = WeekDay(day);
    *late = 0;
    if (!IsArea(p)) {           /* 60 minutes before; a take-off until 17:00 from 18:00 the day before, else the same day */
        *to = etd - 3600;
        *from = (s <= 17 * 3600) ? day * 86400 - 6 * 3600 : day * 86400;
        return;
    }
    *from = etd - 7 * 86400;
    if (((w == 5) && (s >= 14 * 3600)) || (w == 6) || ((w == 0) && (s < 5 * 3600)))
        *to = etd - 3600;                               /* weekend: Friday 14:00 to Sunday 05:00 */
    else if (w == 0) {
        *to = (day - 3) * 86400 + 15 * 3600;            /* Sunday: Thursday 15:00, else from 09:00 on the day, not promised */
        *late = day * 86400 + 9 * 3600;
    }
    else
        *to = (day - 1) * 86400 + 15 * 3600;
}

/* ---- */

static int IsLatin(const char* s)
{
    for (; *s != 0; s++)
        if ((unsigned char)*s >= 0x80)
            return 0;
    return 1;
}

static int IsIsraeli(const char* icao) { return (strncmp(icao, "LL", 2) == 0) || (strcmp(icao, "ZZZZ") == 0); }

/* a landing there is reported by the tower; elsewhere the pilot reports the end of the flight (A-11 section 3.h) */
static int IsClosedByTower(const char* icao)
{
    return (strcmp(icao, "LLBG") == 0) || (strcmp(icao, "LLER") == 0) || (strcmp(icao, "LLIB") == 0) || (strcmp(icao, "LLHZ") == 0) || (strcmp(icao, "LLHA") == 0);
}

static void Check(const FpfPlan* p, FpfIssues* issues)
{
    long long etd = PlanEtd(p), now, from, to, late;
    char a[40];
    if (!IsIsraeli(p->dep) || !IsIsraeli(p->dest))
        Issue(issues, FPF_ERROR, "dep", "This plugin files flights inside Israel only: ask Flight Information (%s) how to file an international one.", PHONES);
    if (etd >= NowUtc()) {
        now = LocalTime(NowUtc());
        Window(p, &from, &to, &late);
        if (now < from) {
            LocalText(from, a, sizeof(a));
            Issue(issues, FPF_WARNING, "time", "Too early to send: not before %s, Israel time.", a);
        }
        else if (now > to) {
            LocalText(to, a, sizeof(a));
            if (late > 0) Issue(issues, FPF_WARNING, "time", "Too late: a Sunday's area flight is filed until %s (Israel time). It can still be sent on the day itself from 09:00, but its approval is not promised.", a);
            else Issue(issues, FPF_WARNING, "time", "Too late: it had to be filed until %s, Israel time. Call Flight Information: %s.", a, PHONES);
        }
    }
    if (p->phone[0] == 0)
        Issue(issues, FPF_ERROR, "phone", "A phone number is needed: Flight Information calls about the flight plan.");
    if ((strcmp(p->dep, "LLER") == 0) || (strcmp(p->dest, "LLER") == 0))
        Issue(issues, FPF_WARNING, "dep", "Eilat-Ramon: coordinate the flight with the airport's operations department before you file (scheduled airlines excepted).");
    if (IsArea(p)) {
        if (p->detail[0] == 0)
            Issue(issues, FPF_ERROR, "x.detail", "An area flight needs every point flown over, with its altitude and time.");
        if (p->extra[X_LICENCE][0] == 0)
            Issue(issues, FPF_ERROR, "x.licence", "The form asks for the pilot's licence number.");
        if (p->extra[X_PURPOSE][0] == 0)
            Issue(issues, FPF_ERROR, "x.purpose", "The form asks for the purpose of the flight.");
        if ((strchr(p->extra[X_MARKS], 'D') != NULL) && (strchr(p->extra[X_MARKS], 'A') == NULL))
            Issue(issues, FPF_WARNING, "x.marks", "A flight that deviates from the AIP needs the CAA's approval first (form ANS 4.7.004).");
        if (strchr(p->extra[X_MARKS], 'W') != NULL)
            Issue(issues, FPF_WARNING, "x.marks", "Aerial work other than spraying and photography is requested from the NOTAM office at least 7 working days ahead (A-11 section 3.d.4).");
    }
    else {
        if (!IsLatin(p->pilot) || !IsLatin(p->color) || !IsLatin(p->remarks))
            Issue(issues, FPF_ERROR, "pilot", "The ICAO flight plan is in Latin letters: the pilot's name, the colour and the remarks too.");
        if ((p->extra[X_MARKS][0] != 0) || (p->extra[X_PURPOSE][0] != 0))
            Issue(issues, FPF_WARNING, "x.kind", "The purpose and the marks are of the area flight form: they are not in a route flight's flight plan.");
    }
}

/* the area form's table: a line a point, "0815 HADERA 322600N0345500E 1200 FT" (UTC and local are said in the email) */
static void Position(double lat, double lng, char* out, int size)       /* degrees, minutes, seconds */
{
    long a = (long)floor(fabs(lat) * 3600 + 0.5), o = (long)floor(fabs(lng) * 3600 + 0.5);
    snprintf(out, (size_t)size, "%02ld%02ld%02ld%c%03ld%02ld%02ld%c", a / 3600, a / 60 % 60, a % 60, (lat < 0) ? 'S' : 'N', o / 3600, o / 60 % 60, o % 60, (lng < 0) ? 'W' : 'E');
}

static void FromRoute(const char* route, FpfPlan* p, FpfBuf* notes)
{
    const char* q;
    const char* leg = JFirst(JGet(route, "legs"));
    FpfBuf t = { 0 };
    double cruise = JNum(route, "cruiseAltFt", 0);
    int i = 0;
    p->detail[0] = 0;
    for (q = JFirst(JGet(route, "points")); q != NULL; q = JNext(q), i++) {
        char name[80], to[80], eta[40], pos[24];
        double alt = JNum(q, "altFt", cruise);
        const char* l;
        JStr(q, "name", name, sizeof(name));
        eta[0] = 0;
        if (i == 0) {
            JStr(route, "departureTime", eta, sizeof(eta));
            if (leg != NULL) alt = JNum(leg, "altFromFt", alt);
        }
        else
            for (l = leg; l != NULL; l = JNext(l))          /* the leg that ends at the point: its time and altitude */
                if (JStr(l, "to", to, sizeof(to)) && (strcmp(to, name) == 0)) {
                    JStr(l, "eta", eta, sizeof(eta));
                    alt = JNum(l, "altToFt", alt);
                    leg = JNext(l);
                    break;
                }
        Position(JNum(q, "lat", 0), JNum(q, "lng", 0), pos, sizeof(pos));
        if (strlen(eta) >= 16) {
            char date[12], hhmm[8];
            long long u;
            int s;
            snprintf(date, sizeof(date), "%.10s", eta);
            snprintf(hhmm, sizeof(hhmm), "%.2s%.2s", eta + 11, eta + 14);
            u = ParseUtc(date, hhmm);
            s = (u >= 0) ? (int)(LocalTime(u) % 86400) : 0;
            BufAdd(&t, "%02d:%02d ", s / 3600, s / 60 % 60);
        }
        BufAdd(&t, "%s %s %d FT\n", name, pos, (int)floor(alt + 0.5));
    }
    if (t.n >= (int)sizeof(p->detail))
        BufPut(notes, "The list of points of an area flight is too long and was cut: check it.\n");
    Copy(p->detail, sizeof(p->detail), BufText(&t));
    BufFree(&t);
}

/* ---- the email ---- */

static void Line(FpfBuf* b, const char* label, const char* value)
{
    BufAdd(b, "%s: %s\n", label, (value[0] != 0) ? value : "-");
}

static void AreaMail(const FpfPlan* p, FpfBuf* b)           /* the form of A-11 appendix B, field by field, its own words */
{
    long long etd = PlanEtd(p), dep = LocalTime(etd), arr = LocalTime(etd + Minutes(p->eet) * 60LL);
    char t[120], date[16], hhmm[8];
    const char* m = p->extra[X_MARKS];
    int d = (int)(dep % 86400), a = (int)(arr % 86400), y, mo, da;
    CivilFromDays(dep / 86400, &y, &mo, &da);
    BufPut(b, "תוכנית טיסה - תוכנית לטיסת מרחב (פמ\"ת פנים ארצי, א-11 נספח ב')\n\n");
    snprintf(t, sizeof(t), "%02d/%02d/%04d", da, mo, y); Line(b, "לתאריך", t);
    Line(b, "אות קריאה", p->acid);
    Line(b, "רישום המטוס", p->reg);
    Line(b, "סוג המטוס", p->aircraft);
    Line(b, "שם הטייס", p->pilot);
    Line(b, "מס' הרשיון", p->extra[X_LICENCE]);
    Line(b, "שם החברה", (p->extra[X_COMPANY][0] != 0) ? p->extra[X_COMPANY] : "פרטי");
    Line(b, "מטרת הטיסה", p->extra[X_PURPOSE]);
    Line(b, "יש חריגה מהפמ\"ת", (strchr(m, 'D') != NULL) ? "כן" : "לא");
    Line(b, "יש אישור רת\"א", (strchr(m, 'A') != NULL) ? "כן" : "לא");
    Line(b, "עבודות אוויר", (strchr(m, 'W') != NULL) ? "כן" : "לא");
    UtcText(etd, date, sizeof(date), hhmm, sizeof(hhmm));
    snprintf(t, sizeof(t), "%02d:%02d שעון ישראל (%sZ)", d / 3600, d / 60 % 60, hhmm); Line(b, "זמן המראה משוער", t);
    UtcText(etd + Minutes(p->eet) * 60LL, date, sizeof(date), hhmm, sizeof(hhmm));
    snprintf(t, sizeof(t), "%02d:%02d שעון ישראל (%sZ)", a / 3600, a / 60 % 60, hhmm); Line(b, "זמן נחיתה משוער", t);
    snprintf(t, sizeof(t), "%.2s:%.2s", p->endurance, p->endurance + 2); Line(b, "זמן דלק", t);
    if (p->speed[0] == 'N') { snprintf(t, sizeof(t), "%d kt", atoi(p->speed + 1)); Line(b, "מהירות ב-TAS", t); }
    else Line(b, "מהירות ב-TAS", p->speed);
    Line(b, "מס' נפשות במטוס", p->pob);
    Line(b, "טלפון נייד", p->phone);
    Line(b, "שדה המראה", p->dep);
    Line(b, "שדה משנה", p->alt1);
    Line(b, "שדה יעד סופי", p->dest);
    Line(b, "כללי טיסה", (p->rules[0] == 'I') ? "IFR" : (p->rules[0] == 'V') ? "CVFR" : (p->rules[0] == 'Y') ? "IFR, CVFR" : "CVFR, IFR");
    if (p->other[0] != 0) Line(b, "מידע נוסף", p->other);
    BufPut(b, "\nפירוט הנתיבים והגבהים (שעון ישראל, נ.צ. WGS-84 במעלות דקות שניות):\n");
    BufPut(b, p->detail);
    if ((b->n > 0) && (BufText(b)[b->n - 1] != '\n')) BufPut(b, "\n");
    BufPut(b, "\n");
    Line(b, "אישורים מצורפים", p->extra[X_APPROVALS]);
    Line(b, "תיאומים שבוצעו ע\"י המפעיל", p->extra[X_COORD]);
    Line(b, "הוגש ע\"י", p->pilot);
}

static void RouteMail(const FpfPlan* p, FpfBuf* b)
{
    FplMessage(p, b);
    BufPut(b, "\n\n");
    Item19Write(p, b);
    if (p->extra[X_APPROVALS][0] != 0) BufAdd(b, "\n\nאישורים מצורפים: %s", p->extra[X_APPROVALS]);
    if (p->extra[X_COORD][0] != 0) BufAdd(b, "\n\nתיאומים שבוצעו: %s", p->extra[X_COORD]);
    BufPut(b, "\n");
}

static int ShowsFpl(const FpfPlan* p) { (void)p; return 0; }       /* it is inside the email */

static void Review(const FpfPlan* p, FpfBuf* html)
{
    FpfBuf mail = { 0 };
    char subject[200], a[40], b[40];
    long long from, to, late;
    int y, m, d;
    CivilFromDays(LocalTime(PlanEtd(p)) / 86400, &y, &m, &d);
    Window(p, &from, &to, &late);
    LocalText(from, a, sizeof(a));
    LocalText(to, b, sizeof(b));
    BufPut(html, "<h4>1. Send this email yourself</h4><p>");
    if (IsArea(p)) BufPut(html, "<b>Area flight</b>, by email only. ");
    else BufPut(html, "<b>Route flight</b>, by email or by phone (" PHONES "). ");
    BufAdd(html, "Send it between <b>%s</b> and <b>%s</b>, Israel time.", a, b);
    if (IsArea(p)) BufPut(html, " Before a holiday the days change as before a weekend: ask Flight Information.");
    BufPut(html, "</p><p>To:</p>");
    CopyBox(html, IsArea(p) ? MAIL_AREA : MAIL_ROUTE, 1);
    BufPut(html, "<p>Subject:</p>");
    snprintf(subject, sizeof(subject), "%s %s %s-%s %02d/%02d/%04d", IsArea(p) ? "תוכנית טיסת מרחב" : "FPL", p->acid, p->dep, p->dest, d, m, y);
    CopyBox(html, subject, 2);
    BufPut(html, "<p>Text:</p>");
    if (IsArea(p)) AreaMail(p, &mail); else RouteMail(p, &mail);
    CopyBox(html, BufText(&mail), IsArea(p) ? 16 : 10);
    BufFree(&mail);
    if (p->extra[X_APPROVALS][0] != 0) BufPut(html, "<div class=\"box warn\">Attach the approvals to the email.</div>");
    BufPut(html, "<h4>2. Get the approval</h4><p>The flight plan is <b>not</b> a clearance: Flight Information (" PHONES ", 24 hours) must approve it before you fly.");
    if (IsArea(p)) BufPut(html, " Call them from 18:00 on the evening before the flight, for the approval and its restrictions.");
    BufAdd(html, "</p><h4>3. Fly in time</h4><p>Take off between 30 minutes before the approved time and %s after it, else file again. "
        "A change of any detail: by phone, with a new approval at least one hour before take-off.</p>", (p->rules[0] == 'V') ? "60 minutes (domestic VFR)" : "30 minutes");
    if (!IsClosedByTower(p->dest))
        BufPut(html, "<div class=\"box warn\">Report the end of the flight to Flight Information after landing: only at Ben Gurion, Eilat-Ramon, Rosh Pina, Herzliya and Haifa you do not have to.</div>");
    BufPut(html, "<small>By the domestic AIP, procedures A-11 (August 2026) and A-12 (November 2026). A military airfield: 7 working days ahead.");
    if (IsArea(p)) BufPut(html, " The form is the edition of November 2021; the current one is of May 2023: compare it with your AIP.");
    BufPut(html, "</small>");
}

static const FpfAdapter fpfAdapter = {
    .title = "Prepare flight plan: Israel",
    .menuLabel = "FPL Israel",
    .version = "1.0.1",
    .service = "Flight Information, Israel",
    .color = "#0038b8",
    .intro = "",
    .route = { .transitionAltFt = 10000, .bLocalIdents = 0, .bKeepProcedures = 0 },
    .testUrl = "",
    .operationalUrl = "",
    .settings = "",
    .extra = extraFields,
    .extraCount = (int)(sizeof(extraFields) / sizeof(extraFields[0])),
    .Check = Check,
    .Review = Review,
    .BuildFile = NULL,              /* no interface for programs: the pilot sends the email */
    .ParseReply = NULL,
    .FromRoute = FromRoute,
    .ShowsFpl = ShowsFpl,
};

#include "../engine/fpf_engine.c"
