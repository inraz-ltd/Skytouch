/*
 * fpf_plan.h - the flight plan the pilot fills in (the ICAO model form, items 7 to 19), made from SkyTouch's route
 * (getRoute), checked by the rules every State shares, and written as the ICAO FPL message (PANS-ATM Doc 4444, the
 * format in use since 2012).
 *
 * Every field is TEXT as the pilot sees it, already in its ICAO form ("N0120", "A045", "0130"). A country adapter reads the
 * fields and writes them the way its service wants them.
 */
#ifndef FPF_PLAN_H
#define FPF_PLAN_H

#include <math.h>
#include <stddef.h>
#include <time.h>
#include "fpf_text.h"

#define FPF_EXTRAS      8           /* fields of a country's own */
#define FPF_EXTRA_SIZE  200

typedef struct FpfPlan {
    /* item 7 - 10 */
    char acid[12];          /* aircraft identification, "N123AB" */
    char rules[4];          /* I V Y Z */
    char type[4];           /* S N G M X */
    char number[4];         /* number of aircraft */
    char aircraft[8];       /* type designator, "C172", ZZZZ */
    char wake[4];           /* L M H J */
    char equipment[68];     /* 10a, "SDFGR" */
    char surveillance[28];  /* 10b, "LB1" */
    /* item 13 - 16 */
    char dep[12];
    char date[12];          /* YYYY-MM-DD (UTC) */
    char time[8];           /* HHMM (UTC) */
    char speed[8];          /* N0120 K0220 M082 */
    char level[8];          /* F350 A045 S1130 M0840 VFR */
    char route[2000];
    char dest[12];
    char eet[8];            /* HHMM */
    char alt1[12], alt2[12];
    /* item 18 */
    char pbn[20];
    char reg[16];
    char other[900];        /* the other subfields as typed: "DEP/... RMK/..." */
    /* item 19 */
    char endurance[8];      /* HHMM */
    char pob[8];            /* 3, TBN */
    char radio[4];          /* the ones CARRIED, of U V E */
    char survival[8];       /* P D M J */
    char jackets[8];        /* L F U V */
    char dinghies[4], dinghyCapacity[8], dinghyColor[24];
    char dinghyCover[4];    /* "C" = covered */
    char color[80];         /* aircraft colour and markings */
    char remarks[200];
    char pilot[80];
    char phone[40];
    char extra[FPF_EXTRAS][FPF_EXTRA_SIZE];
    char detail[2000];      /* one long text of a country's own (FPF_PLAN(detail)) */
    double distanceNM;      /* of SkyTouch's route; 0 = not known */
} FpfPlan;

/* ---- what is wrong with it ---- */

enum { FPF_ERROR = 0, FPF_WARNING = 1 };
#define FPF_MAX_ISSUES 40

typedef struct FpfIssues {
    int count, errors;
    struct { int level; char field[24]; char text[260]; } item[FPF_MAX_ISSUES];
} FpfIssues;

/* field: the FpfPlan field's form name ("route"), "" = the whole plan */
static void Issue(FpfIssues* list, int level, const char* field, const char* format, ...)
{
    va_list a;
    if (level == FPF_ERROR)
        list->errors++;
    if (list->count >= FPF_MAX_ISSUES)
        return;
    list->item[list->count].level = level;
    Copy(list->item[list->count].field, sizeof(list->item[0].field), field);
    va_start(a, format);
    vsnprintf(list->item[list->count].text, sizeof(list->item[0].text), format, a);
    va_end(a);
    list->count++;
}

/* ---- time (UTC) ---- */

static long long DaysFromCivil(int y, int m, int d)
{
    long long era;
    int yoe, doy;
    y -= (m <= 2);
    era = ((y >= 0) ? y : y - 399) / 400;
    yoe = (int)(y - era * 400);
    doy = (153 * (m + ((m > 2) ? -3 : 9)) + 2) / 5 + d - 1;
    return era * 146097 + (yoe * 365 + yoe / 4 - yoe / 100 + doy) - 719468;
}

static void CivilFromDays(long long z, int* y, int* m, int* d)
{
    long long era;
    int doe, yoe, doy, mp;
    z += 719468;
    era = ((z >= 0) ? z : z - 146096) / 146097;
    doe = (int)(z - era * 146097);
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp + ((mp < 10) ? 3 : -9);
    *y = (int)(yoe + era * 400) + (*m <= 2);
}

/* seconds since 1970 of "YYYY-MM-DD" + "HHMM"; -1 = not a date / time */
static long long ParseUtc(const char* date, const char* hhmm)
{
    int y, m, d, y2, m2, d2, t;
    long long days;
    if ((strlen(date) != 10) || (sscanf(date, "%4d-%2d-%2d", &y, &m, &d) != 3) || !IsDigits(hhmm, 4, 4))
        return -1;
    if ((y < 2000) || (m < 1) || (m > 12) || (d < 1) || (d > 31))
        return -1;
    days = DaysFromCivil(y, m, d);
    CivilFromDays(days, &y2, &m2, &d2);
    t = atoi(hhmm);
    if ((y != y2) || (m != m2) || (d != d2) || (t / 100 > 23) || (t % 100 > 59))
        return -1;
    return days * 86400 + (t / 100) * 3600 + (t % 100) * 60;
}

static void UtcText(long long t, char* date, int dateSize, char* hhmm, int timeSize)
{
    int y, m, d, s;
    long long days = t / 86400;
    if (t < 0) { days = 0; t = 0; }
    s = (int)(t - days * 86400);
    CivilFromDays(days, &y, &m, &d);
    snprintf(date, (size_t)dateSize, "%04d-%02d-%02d", y, m, d);
    snprintf(hhmm, (size_t)timeSize, "%02d%02d", s / 3600, s / 60 % 60);
}

static long long NowUtc(void) { return (long long)time(NULL); }

static long long PlanEtd(const FpfPlan* p) { return ParseUtc(p->date, p->time); }

/* minutes of "HHMM" (hours up to 99); -1 = not one */
static int Minutes(const char* hhmm)
{
    int t = IsDigits(hhmm, 4, 4) ? atoi(hhmm) : -1;
    return ((t < 0) || (t % 100 > 59)) ? -1 : t / 100 * 60 + t % 100;
}

/* "PT1H05M" (xs:duration, the form all the services use) */
static void Duration(const char* hhmm, char* out, int size)
{
    int m = Minutes(hhmm);
    snprintf(out, (size_t)size, "PT%dH%02dM", (m < 0) ? 0 : m / 60, (m < 0) ? 0 : m % 60);
}

/* ---- item 10: the codes of an equipment text, "SDE1FG" -> "S" "D" "E1" "F" "G" ---- */

static const char* const EQUIPMENT_CODES[] = { "N", "S", "A", "B", "C", "D", "E1", "E2", "E3", "F", "G", "H", "I", "J1", "J2", "J3", "J4",
    "J5", "J6", "J7", "K", "L", "M1", "M2", "M3", "O", "P1", "P2", "P3", "P4", "P5", "P6", "P7", "P8", "P9", "R", "T", "U", "V", "W", "X", "Y", "Z", NULL };
static const char* const SURVEILLANCE_CODES[] = { "N", "A", "C", "E", "H", "I", "L", "P", "S", "X", "B1", "B2", "U1", "U2", "V1", "V2", "D1", "G1", NULL };
static const char* const PBN_CODES[] = { "A1", "B1", "B2", "B3", "B4", "B5", "B6", "C1", "C2", "C3", "C4", "D1", "D2", "D3", "D4", "L1",
    "O1", "O2", "O3", "O4", "S1", "S2", "T1", "T2", NULL };

/* the next code of *p into out[4]: 1; 0 = the end; -1 = no such code (out = what is there) */
static int NextCode(const char** p, const char* const* codes, char* out)
{
    int k = 1, i;
    if (**p == 0)
        return 0;
    if (((*p)[1] >= '1') && ((*p)[1] <= '9'))
        k = 2;
    memcpy(out, *p, (size_t)k);
    out[k] = 0;
    *p += k;
    for (i = 0; codes[i] != NULL; i++)
        if (strcmp(codes[i], out) == 0)
            return 1;
    return -1;
}

static int HasCode(const char* text, const char* const* codes, const char* code)
{
    char c[4];
    while (NextCode(&text, codes, c) != 0)
        if (strcmp(c, code) == 0)
            return 1;
    return 0;
}

/* ---- item 18: the subfields in the order of PANS-ATM ---- */

static const char* const ITEM18_NAMES[] = { "STS", "PBN", "NAV", "COM", "DAT", "SUR", "DEP", "DEST", "DOF", "REG", "EET", "SEL", "TYP", "CODE",
    "DLE", "OPR", "ORGN", "PER", "ALTN", "RALT", "TALT", "RIF", "RMK" };
#define ITEM18_COUNT 23

typedef struct FpfItem18 {
    char v[ITEM18_COUNT][500];
    char stray[80];         /* text before the first subfield: not allowed */
} FpfItem18;

static int Item18Index(const char* word)        /* of "RMK/..."; -1 = no subfield starts there */
{
    int i;
    for (i = 0; i < ITEM18_COUNT; i++) {
        size_t n = strlen(ITEM18_NAMES[i]);
        if ((strncmp(word, ITEM18_NAMES[i], n) == 0) && (word[n] == '/'))
            return i;
    }
    return -1;
}

static const char* Item18Get(const FpfItem18* f, const char* name)
{
    int i;
    for (i = 0; i < ITEM18_COUNT; i++)
        if (strcmp(ITEM18_NAMES[i], name) == 0)
            return f->v[i];
    return "";
}

static void Item18Append(char* v, int size, const char* text)
{
    int n = (int)strlen(v);
    if (*text != 0)
        snprintf(v + n, (size_t)(size - n), "%s%s", (n > 0) ? " " : "", text);
}

/* all of item 18: the typed subfields, PBN/, REG/ and (bDof) DOF/ from their own fields */
static void Item18Read(const FpfPlan* p, int bDof, FpfItem18* f)
{
    char word[600];
    const char* s = p->other;
    int cur = -1;
    memset(f, 0, sizeof(*f));
    while (NextWord(&s, word, sizeof(word)) != 0) {
        int i = Item18Index(word);
        if (i >= 0) {
            cur = i;
            Item18Append(f->v[i], sizeof(f->v[i]), strchr(word, '/') + 1);
        }
        else if (cur >= 0)
            Item18Append(f->v[cur], sizeof(f->v[cur]), word);
        else if (f->stray[0] == 0)
            Copy(f->stray, sizeof(f->stray), word);
    }
    if (p->pbn[0] != 0)
        Copy(f->v[1], sizeof(f->v[1]), p->pbn);
    if (p->reg[0] != 0)
        Copy(f->v[9], sizeof(f->v[9]), p->reg);
    f->v[8][0] = 0;                 /* the date is the form's, never a typed one that disagrees */
    if (bDof && (strlen(p->date) == 10))
        snprintf(f->v[8], sizeof(f->v[8]), "%.2s%.2s%.2s", p->date + 2, p->date + 5, p->date + 8);
}

static void Item18Write(const FpfItem18* f, FpfBuf* out)
{
    int i, bAny = 0;
    for (i = 0; i < ITEM18_COUNT; i++)
        if (f->v[i][0] != 0) {
            BufAdd(out, "%s%s/%s", bAny ? " " : "", ITEM18_NAMES[i], f->v[i]);
            bAny = 1;
        }
    if (!bAny)
        BufPut(out, "0");
}

/* ---- item 19 and the FPL message ---- */

static void Item19Write(const FpfPlan* p, FpfBuf* out)
{
    BufAdd(out, "E/%s P/%s", p->endurance, (p->pob[0] != 0) ? p->pob : "TBN");
    if (p->radio[0] != 0) BufAdd(out, " R/%s", p->radio);
    if (p->survival[0] != 0) BufAdd(out, " S/%s", p->survival);
    if (p->jackets[0] != 0) BufAdd(out, " J/%s", p->jackets);
    if ((p->dinghies[0] != 0) && (atoi(p->dinghies) > 0))
        BufAdd(out, " D/%s %s%s %s", p->dinghies, p->dinghyCapacity, (p->dinghyCover[0] != 0) ? " C" : "", p->dinghyColor);
    if (p->color[0] != 0) BufAdd(out, " A/%s", p->color);
    if (p->remarks[0] != 0) BufAdd(out, " N/%s", p->remarks);
    if (p->pilot[0] != 0) BufAdd(out, " C/%s%s%s", p->pilot, (p->phone[0] != 0) ? " " : "", p->phone);
}

static void FplMessageWith(const FpfPlan* p, int bItem19, FpfBuf* out)     /* item 19 is sent to the filing office only */
{
    FpfItem18 f;
    BufAdd(out, "(FPL-%s-%s%s\n", p->acid, p->rules, p->type);
    BufAdd(out, "-%s%s/%s-%s/%s\n", (atoi(p->number) > 1) ? p->number : "", p->aircraft, p->wake, p->equipment, p->surveillance);
    BufAdd(out, "-%s%s\n", p->dep, p->time);
    BufAdd(out, "-%s%s %s\n", p->speed, p->level, p->route);
    BufAdd(out, "-%s%s%s%s%s%s\n-", p->dest, p->eet, (p->alt1[0] != 0) ? " " : "", p->alt1, (p->alt2[0] != 0) ? " " : "", p->alt2);
    Item18Read(p, 1, &f);
    Item18Write(&f, out);
    if (bItem19) {
        BufPut(out, "\n-");
        Item19Write(p, out);
    }
    BufPut(out, ")");
}

static void FplMessage(const FpfPlan* p, FpfBuf* out) { FplMessageWith(p, 0, out); }

/* ---- the checks every State shares ---- */

static int IsFplText(const char* s)     /* the characters of an AFTN message, without those that would end a field */
{
    for (; *s != 0; s++)
        if (!(((*s >= 'A') && (*s <= 'Z')) || ((*s >= '0') && (*s <= '9')) || (strchr(" /.,+?:'=", *s) != NULL)))
            return 0;
    return 1;
}

static int IsSpeed(const char* s)
{
    return (((s[0] == 'N') || (s[0] == 'K')) && IsDigits(s + 1, 4, 4) && (atoi(s + 1) > 0)) || ((s[0] == 'M') && IsDigits(s + 1, 3, 3) && (atoi(s + 1) > 0));
}

static int IsLevel(const char* s)
{
    return (strcmp(s, "VFR") == 0) || (((s[0] == 'F') || (s[0] == 'A')) && IsDigits(s + 1, 3, 3)) || (((s[0] == 'S') || (s[0] == 'M')) && IsDigits(s + 1, 4, 4));
}

static void CheckPlace(FpfIssues* list, const char* field, const char* name, const char* code, int bLocal, int bNeeded)
{
    if (code[0] == 0) {
        if (bNeeded)
            Issue(list, FPF_ERROR, field, "%s is missing.", name);
        return;
    }
    if (bLocal ? !IsAlnumText(code, 2, 5) : (!IsAlnumText(code, 4, 4) || (strpbrk(code, "0123456789") != NULL)))
        Issue(list, FPF_ERROR, field, "%s: %s (ZZZZ when it has none, with its place in item 18).", name,
            bLocal ? "2 to 5 letters / digits" : "a 4 letter ICAO location indicator");
}

static void CheckPlan(const FpfPlan* p, int bLocalIdents, FpfIssues* list)
{
    FpfItem18 f;
    char c[4];
    const char* s;
    int i, r, eet = Minutes(p->eet), endurance = Minutes(p->endurance);
    long long etd = PlanEtd(p), now = NowUtc();

    if (!IsAlnumText(p->acid, 2, 7))
        Issue(list, FPF_ERROR, "acid", "Aircraft identification: 2 to 7 letters / digits, no hyphen.");
    if ((strlen(p->rules) != 1) || (strchr("IVYZ", p->rules[0]) == NULL))
        Issue(list, FPF_ERROR, "rules", "Flight rules are missing.");
    if ((strlen(p->type) != 1) || (strchr("SNGMX", p->type[0]) == NULL))
        Issue(list, FPF_ERROR, "type", "Type of flight is missing.");
    if ((p->number[0] != 0) && (!IsDigits(p->number, 1, 2) || (atoi(p->number) < 1)))
        Issue(list, FPF_ERROR, "number", "Number of aircraft: 1 to 99.");
    if (!IsAlnumText(p->aircraft, 2, 4) || !isalpha((unsigned char)p->aircraft[0]))
        Issue(list, FPF_ERROR, "aircraft", "Aircraft type: its ICAO designator, 2 to 4 characters (C172), or ZZZZ with TYP/ in item 18.");
    if ((strlen(p->wake) != 1) || (strchr("LMHJ", p->wake[0]) == NULL))
        Issue(list, FPF_ERROR, "wake", "Wake turbulence category is missing.");

    if (p->equipment[0] == 0)
        Issue(list, FPF_ERROR, "equipment", "Equipment (10a) is missing: S = the standard VHF, VOR and ILS; N = none.");
    for (s = p->equipment; (r = NextCode(&s, EQUIPMENT_CODES, c)) != 0; )
        if (r < 0) { Issue(list, FPF_ERROR, "equipment", "Equipment (10a): there is no code \"%s\".", c); break; }
    if (p->surveillance[0] == 0)
        Issue(list, FPF_ERROR, "surveillance", "Surveillance (10b) is missing: C = transponder with altitude, S = Mode S, N = none.");
    for (s = p->surveillance; (r = NextCode(&s, SURVEILLANCE_CODES, c)) != 0; )
        if (r < 0) { Issue(list, FPF_ERROR, "surveillance", "Surveillance (10b): there is no code \"%s\".", c); break; }

    CheckPlace(list, "dep", "Departure", p->dep, bLocalIdents, 1);
    CheckPlace(list, "dest", "Destination", p->dest, bLocalIdents, 1);
    CheckPlace(list, "alt1", "Alternate", p->alt1, bLocalIdents, 0);
    CheckPlace(list, "alt2", "2nd alternate", p->alt2, bLocalIdents, 0);
    if (etd < 0)
        Issue(list, FPF_ERROR, "time", "Departure date (YYYY-MM-DD) and time (HHMM), both UTC.");
    else if (etd < now)
        Issue(list, FPF_ERROR, "time", "The departure time is in the past.");
    if (!IsSpeed(p->speed))
        Issue(list, FPF_ERROR, "speed", "Cruising speed: N0120 (knots TAS), M082 (Mach) or K0220 (km/h).");
    if (!IsLevel(p->level))
        Issue(list, FPF_ERROR, "level", "Level: A045 (4,500 ft), F120 (flight level 120), S1130 / M0840 (tens of metres) or VFR.");
    else if ((strcmp(p->level, "VFR") == 0) && (p->rules[0] == 'I'))
        Issue(list, FPF_ERROR, "level", "An IFR flight needs a cruising level, not VFR.");

    if (p->route[0] == 0)
        Issue(list, FPF_ERROR, "route", "The route is missing (DCT = direct).");
    else if (!IsFplText(p->route) || (strpbrk(p->route, ".,+?:'=") != NULL))
        Issue(list, FPF_ERROR, "route", "The route: letters, digits, spaces and / only.");
    {
        int bVFR = 0, bIFR = 0;
        char word[40];
        for (s = p->route; NextWord(&s, word, sizeof(word)) != 0; ) {
            bVFR |= (strcmp(word, "VFR") == 0);
            bIFR |= (strcmp(word, "IFR") == 0);
        }
        if ((p->rules[0] == 'Y') && !bVFR)
            Issue(list, FPF_ERROR, "route", "Rules Y (IFR then VFR): write VFR after the point where IFR ends.");
        if ((p->rules[0] == 'Z') && !bIFR)
            Issue(list, FPF_ERROR, "route", "Rules Z (VFR then IFR): write IFR after the point where IFR starts.");
        if (((p->rules[0] == 'I') && bVFR) || ((p->rules[0] == 'V') && bIFR))
            Issue(list, FPF_ERROR, "route", "The route changes the flight rules: choose rules Y or Z, or take the VFR / IFR word out.");
    }
    if (eet <= 0)
        Issue(list, FPF_ERROR, "eet", "Total elapsed time: HHMM, more than 0000.");

    Item18Read(p, 1, &f);
    if (f.stray[0] != 0)
        Issue(list, FPF_ERROR, "other", "Item 18: \"%s\" is before the first subfield. Write remarks as RMK/...", f.stray);
    for (i = 0; i < ITEM18_COUNT; i++)
        if (!IsFplText(f.v[i]) || (strchr(f.v[i], '/') != NULL))
            Issue(list, FPF_ERROR, (i == 1) ? "pbn" : (i == 9) ? "reg" : "other", "Item 18, %s/: a character that is not allowed, or an unknown subfield (a / inside it).", ITEM18_NAMES[i]);
    for (s = p->pbn, i = 0; (r = NextCode(&s, PBN_CODES, c)) != 0; i++)
        if ((r < 0) || (i >= 8)) {
            Issue(list, FPF_ERROR, "pbn", (r < 0) ? "PBN/: there is no code \"%s\"." : "PBN/: at most 8 codes (\"%s\" is the 9th).", c);
            break;
        }
    if (HasCode(p->equipment, EQUIPMENT_CODES, "R") != (p->pbn[0] != 0))
        Issue(list, FPF_ERROR, "pbn", "Equipment code R and PBN/ go together: R in 10a needs PBN codes, PBN codes need R.");
    if (HasCode(p->equipment, EQUIPMENT_CODES, "Z") && (f.v[2][0] == 0) && (f.v[3][0] == 0) && (f.v[4][0] == 0))
        Issue(list, FPF_ERROR, "other", "Equipment code Z needs NAV/, COM/ or DAT/ in item 18.");
    if ((strcmp(p->aircraft, "ZZZZ") == 0) && (Item18Get(&f, "TYP")[0] == 0))
        Issue(list, FPF_ERROR, "other", "Aircraft type ZZZZ needs TYP/ in item 18.");
    if ((strcmp(p->dep, "ZZZZ") == 0) && (Item18Get(&f, "DEP")[0] == 0))
        Issue(list, FPF_ERROR, "other", "Departure ZZZZ needs DEP/ (the place) in item 18.");
    if ((strcmp(p->dest, "ZZZZ") == 0) && (Item18Get(&f, "DEST")[0] == 0))
        Issue(list, FPF_ERROR, "other", "Destination ZZZZ needs DEST/ (the place) in item 18.");
    if (((strcmp(p->alt1, "ZZZZ") == 0) || (strcmp(p->alt2, "ZZZZ") == 0)) && (Item18Get(&f, "ALTN")[0] == 0))
        Issue(list, FPF_ERROR, "other", "Alternate ZZZZ needs ALTN/ (the place) in item 18.");

    if (endurance <= 0)
        Issue(list, FPF_ERROR, "endurance", "Fuel endurance: HHMM.");
    else if ((eet > 0) && (endurance < eet))
        Issue(list, FPF_ERROR, "endurance", "The fuel endurance is shorter than the flight.");
    if ((p->pob[0] != 0) && (strcmp(p->pob, "TBN") != 0) && (!IsDigits(p->pob, 1, 3) || (atoi(p->pob) < 1)))
        Issue(list, FPF_ERROR, "pob", "Persons on board: a number, or TBN when not known yet.");
    if (p->pilot[0] == 0)
        Issue(list, FPF_ERROR, "pilot", "The pilot in command's name is missing.");
    if (p->phone[0] == 0)
        Issue(list, FPF_WARNING, "phone", "No phone number: search and rescue would first try to call the pilot.");
}

/* ---- from SkyTouch's route (the JSON of getRoute) ---- */

typedef struct FpfRouteRules {      /* how a country writes a route */
    int transitionAltFt;            /* a cruise above it is written as a flight level */
    int bLocalIdents;               /* aerodromes without an ICAO code are written by their own ident, not ZZZZ */
    int bKeepProcedures;            /* SID / STAR names go into the route */
} FpfRouteRules;

static void LatLngIcao(double lat, double lng, char* out, int size)     /* 3230N03457E */
{
    int a = (int)floor(fabs(lat) * 60 + 0.5), o = (int)floor(fabs(lng) * 60 + 0.5);
    snprintf(out, (size_t)size, "%02d%02d%c%03d%02d%c", a / 60, a % 60, (lat < 0) ? 'S' : 'N', o / 60, o % 60, (lng < 0) ? 'W' : 'E');
}

/* the route's point of that name; NULL = none */
static const char* RoutePoint(const char* points, const char* name)
{
    char n[80];
    const char* q;
    for (q = JFirst(points); q != NULL; q = JNext(q))
        if (JStr(q, "name", n, sizeof(n)) && (strcmp(n, name) == 0))
            return q;
    return NULL;
}

/* is it an airway of the route: the "airway" of a leg, or the "procedure" of a point (the points inside an airway) */
static int IsAirway(const char* points, const char* legs, const char* name)
{
    char n[80];
    const char* q;
    if (!IsAlnumText(name, 2, 7) || (strpbrk(name, "0123456789") == NULL) || (RoutePoint(points, name) != NULL))
        return 0;
    for (q = JFirst(legs); q != NULL; q = JNext(q))
        if (JStr(q, "airway", n, sizeof(n)) && (strcmp(n, name) == 0))
            return 1;
    for (q = JFirst(points); q != NULL; q = JNext(q))
        if (JStr(q, "procedure", n, sizeof(n)) && (strcmp(n, name) == 0))
            return 1;
    return 0;
}

static int IsApproachKey(const char* first, const char* second)     /* "ILS" "03L", "VORDME" "06-Z", "RNAV" "24" */
{
    static const char* const t[] = { "ILS", "LOC", "RNAV", "RNP", "GPS", "GLS", "VOR", "NDB", "LDA", "SDF", "IGS", "TACAN", "MLS", "VISUAL" };
    int i;
    if ((second[0] == 0) || !(isdigit((unsigned char)second[0]) || (strncmp(second, "RW", 2) == 0)))
        return 0;
    for (i = 0; i < (int)(sizeof(t) / sizeof(t[0])); i++)
        if (strncmp(first, t[i], strlen(t[i])) == 0)
            return 1;
    return 0;
}

/* a point the route may be joined to a SID / STAR at: not a runway or its end (RW24, DER06), not a terminal DME fix (D038E) */
static int IsJoinPoint(const char* n)
{
    if (!IsAlnumText(n, 2, 5) || !isalpha((unsigned char)n[0]))
        return 0;
    if ((n[0] == 'R') && (n[1] == 'W') && isdigit((unsigned char)n[2]))
        return 0;
    if ((strncmp(n, "DER", 3) == 0) && isdigit((unsigned char)n[3]))
        return 0;
    return !((n[0] == 'D') && (strlen(n) == 5) && isdigit((unsigned char)n[1]) && isdigit((unsigned char)n[2]) && isdigit((unsigned char)n[3]));
}

/* is the point part of that procedure (a name of one word can come with a space behind it) */
static int IsInProcedure(const char* point, const char* key)
{
    char n[100], k[100];
    if (!JStr(point, "procedure", n, sizeof(n)))
        return 0;
    Copy(k, sizeof(k), key);
    Squeeze(n);
    Squeeze(k);
    return (n[0] != 0) && (strcmp(n, k) == 0);
}

/* where the SID "SRN5H OSB5Q" ends: its last point in the route (OSBUL). Its second word is often that point, but it can
 * be the name of the SID's second part, a runway, or ALL */
static int SidEnd(const char* points, const char* key, const char* second, char* out, int size)
{
    char n[80];
    const char* q;
    const char* last = NULL;
    out[0] = 0;
    for (q = JFirst(points); q != NULL; q = JNext(q))
        if (IsInProcedure(q, key))
            last = q;
    if (last != NULL) JStr(last, "name", n, sizeof(n));
    else if (RoutePoint(points, second) != NULL) Copy(n, sizeof(n), second);
    else return 0;
    if (!IsJoinPoint(n))
        return 0;
    Copy(out, size, n);
    return 1;
}

/* where a STAR starts: its second word when that is a point, else its first point. SkyTouch lists a point that ends the
 * route and starts the STAR once, as the route's: then the STAR's own first point is already inside it. So behind a point of
 * the route 0 = not known, the pilot is told */
static int StarStart(const char* points, const char* key, const char* second, const char* last, char* out, int size)
{
    char n[80];
    const char* q;
    out[0] = 0;
    n[0] = 0;
    if ((second[0] != 0) && (RoutePoint(points, second) != NULL))
        Copy(n, sizeof(n), second);
    else if (last[0] == 0)
        for (q = JFirst(points); (q != NULL) && (n[0] == 0); q = JNext(q))
            if (IsInProcedure(q, key)) JStr(q, "name", n, sizeof(n));
    if (!IsJoinPoint(n))
        return 0;
    Copy(out, size, n);
    return 1;
}

typedef struct FpfRouteText {
    FpfBuf text;
    char last[40];          /* the last point written */
    int bNeedLink;          /* a point is the last word: DCT before the next point */
} FpfRouteText;

static void RouteWord(FpfRouteText* r, const char* word)
{
    BufAdd(&r->text, "%s%s", (r->text.n > 0) ? " " : "", word);
}

static void RoutePut(FpfRouteText* r, const char* point)
{
    if (strcmp(r->last, point) == 0)
        return;             /* a procedure ends where the route goes on: the point once */
    if (r->bNeedLink)
        RouteWord(r, "DCT");
    RouteWord(r, point);
    Copy(r->last, sizeof(r->last), point);
    r->bNeedLink = 1;
}

static void RouteLink(FpfRouteText* r, const char* name)     /* an airway, a SID, a STAR */
{
    RouteWord(r, name);
    r->bNeedLink = 0;
}

/* SkyTouch's route words as ICAO item 15c. notes: what was left out or changed, for the pilot */
static void RouteToIcao(const char* route, const char* dep, const char* dest, const FpfRouteRules* rules, char* out, int size, FpfBuf* notes)
{
    const char* words = JGet(route, "words");
    const char* points = JGet(route, "points");
    const char* legs = JGet(route, "legs");
    const char* w;
    FpfRouteText r;
    char word[160], text[80];
    int i = 0, bStarted = 0;            /* bStarted: linked to the departure (a SID), else "DCT" goes first */
    memset(&r, 0, sizeof(r));
    for (w = JFirst(words); w != NULL; w = JNext(w), i++) {
        char* dot;
        const char* q;
        JText(w, word, sizeof(word));
        if ((word[0] == 0) || ((i == 0) && (strcmp(word, dep) == 0)) || ((JNext(w) == NULL) && (strcmp(word, dest) == 0)))
            continue;
        if ((strcmp(word, "VFR") == 0) || (strcmp(word, "IFR") == 0)) {
            if (r.last[0] != 0) RouteWord(&r, word);        /* "AKINA VFR": from that point on */
            else BufAdd(notes, "%s changes before the first point: write it after the point where it applies.\n", word);
            continue;
        }
        if (strstr(word, "/HOLD") != NULL) {
            BufAdd(notes, "The holding %s is not in the route: a planned delay is DLE/ in item 18.\n", word);
            continue;
        }
        q = RoutePoint(points, word);
        if ((q == NULL) && ((dot = strchr(word, '.')) != NULL)) {       /* AIRPORT.PROCEDURE */
            char key[100], a[40], b[40], join[8];
            const char* k = key;
            *dot = 0;
            Copy(key, sizeof(key), dot + 1);
            NextWord(&k, a, sizeof(a));
            NextWord(&k, b, sizeof(b));
            if (IsApproachKey(a, b)) {                                  /* "LLBG.ILS 12", or from a transition: "BGN.ILS 12" */
                if (strcmp(word, dest) == 0) BufAdd(notes, "The approach %s is not filed: ATC gives it on arrival.\n", key);
                else BufAdd(notes, "The approach %s from %s is not filed: ATC gives it on arrival.\n", key, word);
                continue;
            }
            if ((strncmp(a, "RW", 2) == 0) && isdigit((unsigned char)a[2])) {
                BufAdd(notes, "%s %s is not part of the filed route.\n", word, key);
                continue;
            }
            if ((strcmp(word, dep) == 0) && (r.text.n == 0)) {          /* a SID: its name, then the point it ends at */
                if (rules->bKeepProcedures && IsAlnumText(a, 2, 7)) { RouteLink(&r, a); bStarted = 1; }
                else BufAdd(notes, "The SID %s is left out: it is added when the flight plan is processed, or by ATC.\n", key);
                if (SidEnd(points, key, b, join, sizeof(join))) {
                    if (!rules->bKeepProcedures) BufAdd(notes, "The route starts at %s, where the SID ends.\n", join);
                    RoutePut(&r, join);
                }
                else BufAdd(notes, "The point where the SID %s ends is not known: check the first point of the route.\n", key);
                continue;
            }
            if (strcmp(word, dest) == 0) {                              /* a STAR: the point it starts at, then its name */
                int bJoin = StarStart(points, key, b, r.last, join, sizeof(join));
                if (bJoin) RoutePut(&r, join);
                if (rules->bKeepProcedures && IsAlnumText(a, 2, 7)) RouteLink(&r, a);
                else BufAdd(notes, "The STAR %s is left out: it is added when the flight plan is processed, or by ATC.\n", key);
                if (!bJoin) BufAdd(notes, "Check the last point of the route: it must be where the STAR %s starts.\n", key);
                else if (!rules->bKeepProcedures) BufAdd(notes, "The route ends at %s, where the STAR starts.\n", join);
                continue;
            }
            BufAdd(notes, "%s.%s was left out of the route.\n", word, key);
            continue;
        }
        if ((q == NULL) && IsAirway(points, legs, word) && r.bNeedLink) {
            RouteLink(&r, word);
            continue;
        }
        if (IsAlnumText(word, 2, 5) && isalpha((unsigned char)word[0])) {      /* a published point */
            RoutePut(&r, word);
            continue;
        }
        {                                                               /* NAVAID/RADIAL/DISTANCE: "BGN/270/10" = BGN270010 */
            char* s1 = strchr(word, '/');
            char* s2 = (s1 != NULL) ? strchr(s1 + 1, '/') : NULL;
            if ((s2 != NULL) && (s1 > word)) {
                int radial = atoi(s1 + 1), dist = (int)floor(atof(s2 + 1) + 0.5);
                char base[8];
                *s1 = 0;
                Copy(base, sizeof(base), word);
                *s1 = '/';
                if (IsAlnumText(base, 2, 5) && ((int)strlen(base) == (int)(s1 - word)) && (radial >= 0) && (radial <= 360) && (dist >= 1) && (dist <= 999)) {
                    snprintf(text, sizeof(text), "%s%03d%03d", base, radial, dist);
                    RoutePut(&r, text);
                    continue;
                }
            }
        }
        if (q != NULL) {                                                /* a map point, a place with no ident: by its position */
            LatLngIcao(JNum(q, "lat", 0), JNum(q, "lng", 0), text, sizeof(text));
            RoutePut(&r, text);
            continue;
        }
        BufAdd(notes, "\"%s\" is not known by its position and was left out of the route: check it.\n", word);
    }
    if (!bStarted && (r.last[0] != 0)) {
        snprintf(out, (size_t)size, "DCT %s%s", BufText(&r.text), r.bNeedLink ? " DCT" : "");
    }
    else
        snprintf(out, (size_t)size, "%s%s", (r.text.n > 0) ? BufText(&r.text) : "DCT", ((r.text.n > 0) && r.bNeedLink) ? " DCT" : "");
    if (r.text.n > size - 12)
        BufPut(notes, "The route is too long and was cut: check it.\n");
    BufFree(&r.text);
}

/* an aerodrome of the route as item 13 / 16 writes it; without an ICAO code ZZZZ and "DEP/3245N03502E NAME" into other */
static void PlaceToIcao(const char* route, const char* name, const char* subfield, int bLocal, char* out, int size, char* other, int otherSize)
{
    const char* q = RoutePoint(JGet(route, "points"), name);
    out[0] = 0;
    if (name[0] == 0)
        return;
    if ((IsAlnumText(name, 4, 4) && (strpbrk(name, "0123456789") == NULL)) || (bLocal && IsAlnumText(name, 2, 5))) {
        Copy(out, size, name);
        return;
    }
    Copy(out, size, "ZZZZ");
    if (q != NULL) {
        char pos[16], clean[40], text[80];
        int n = 0;
        LatLngIcao(JNum(q, "lat", 0), JNum(q, "lng", 0), pos, sizeof(pos));
        for (; (*name != 0) && (n < 30); name++)
            clean[n++] = isalnum((unsigned char)*name) ? (char)toupper((unsigned char)*name) : ' ';
        clean[n] = 0;
        Squeeze(clean);
        snprintf(text, sizeof(text), "%s/%s %s", subfield, pos, clean);
        Item18Append(other, otherSize, text);
    }
}

/* fills the flight's own fields (not the aircraft's and the pilot's, nor what only SkyTouch's flight plan form has: the
 * engine's FormRead). notes: what the pilot should look at */
static void PlanFromRoute(const char* route, const FpfRouteRules* rules, FpfPlan* p, FpfBuf* notes)
{
    char dep[80], dest[80], t[64];
    const char* legs = JGet(route, "legs");
    const char* form = JGet(route, "form");
    const char* q;
    double cruiseFt = JNum(route, "cruiseAltFt", 0), minutes = JNum(route, "timeMin", 0), tas = 0, longest = -1, anyTas = 0;
    int bValid = JTrue(route, "bValid"), n;

    p->distanceNM = JNum(route, "distanceNM", 0);
    p->other[0] = p->alt1[0] = p->alt2[0] = p->eet[0] = p->speed[0] = p->level[0] = 0;
    JStr(route, "departure", dep, sizeof(dep));
    JStr(route, "arrival", dest, sizeof(dest));
    PlaceToIcao(route, dep, "DEP", rules->bLocalIdents, p->dep, sizeof(p->dep), p->other, sizeof(p->other));
    PlaceToIcao(route, dest, "DEST", rules->bLocalIdents, p->dest, sizeof(p->dest), p->other, sizeof(p->other));
    RouteToIcao(route, dep, dest, rules, p->route, sizeof(p->route), notes);

    JStr(route, "flightRules", t, sizeof(t));
    Copy(p->rules, sizeof(p->rules), (strcmp(t, "VFR") == 0) ? "V" : (strcmp(t, "IFR then VFR") == 0) ? "Y" : (strcmp(t, "VFR then IFR") == 0) ? "Z" : "I");
    if (JStr(route, "departureTime", t, sizeof(t)) && (strlen(t) >= 16)) {      /* 2026-12-07T14:00:00Z */
        snprintf(p->date, sizeof(p->date), "%.10s", t);
        snprintf(p->time, sizeof(p->time), "%.2s%.2s", t + 11, t + 14);
    }
    /* the true airspeed of the longest level leg */
    for (q = JFirst(legs); q != NULL; q = JNext(q)) {
        double v = JNum(q, "TAS", 0), d = JNum(q, "distNM", 0);
        if (v > anyTas) anyTas = v;
        if ((JNum(q, "climbFpm", 0) == 0) && (d > longest) && (v > 0)) { longest = d; tas = v; }
    }
    if (tas <= 0) tas = anyTas;
    if ((tas > 0) && (tas < 3700)) snprintf(p->speed, sizeof(p->speed), "N%04d", (int)floor(tas + 0.5));
    if ((cruiseFt > 0) && (cruiseFt < 99900)) {
        int h = (int)floor(cruiseFt / 100 + 0.5);
        if (p->rules[0] == 'Z') Copy(p->level, sizeof(p->level), "VFR");       /* it starts VFR */
        else snprintf(p->level, sizeof(p->level), "%c%03d", (cruiseFt > rules->transitionAltFt) ? 'F' : 'A', h);
    }
    if (minutes > 0) {
        n = (int)ceil(minutes - 1e-6);
        snprintf(p->eet, sizeof(p->eet), "%02d%02d", (n / 60) % 100, n % 60);
    }
    n = 0;
    if (form != NULL) {             /* the form knows the destination's alternates; the take-off ones are its TALT/ */
        JStr(form, "alternate1", t, sizeof(t));
        PlaceToIcao(route, t, "ALTN", rules->bLocalIdents, p->alt1, sizeof(p->alt1), p->other, sizeof(p->other));
        JStr(form, "alternate2", t, sizeof(t));
        PlaceToIcao(route, t, "ALTN", rules->bLocalIdents, p->alt2, sizeof(p->alt2), p->other, sizeof(p->other));
    }
    /* SkyTouch lists the take-off alternates first, then the destination's: the last two that are not the departure */
    else for (q = JFirst(JGet(route, "alternates")); q != NULL; q = JNext(q)) {
        JText(q, t, sizeof(t));
        if (strcmp(t, dep) == 0)
            continue;
        if (n > 1) Copy(p->alt1, sizeof(p->alt1), p->alt2);
        PlaceToIcao(route, t, "ALTN", rules->bLocalIdents, (n == 0) ? p->alt1 : p->alt2, sizeof(p->alt1), p->other, sizeof(p->other));
        n++;
    }
    if (n > 0)
        BufPut(notes, "Alternates come from SkyTouch's list, which may include a take-off alternate: only destination alternates belong here.\n");
    if (!bValid) {
        JStr(route, "error", t, sizeof(t));
        BufAdd(notes, "SkyTouch has no nav log for this route%s%s%s: type the speed, the elapsed time and anything else that is empty.\n",
            (t[0] != 0) ? " (" : "", t, (t[0] != 0) ? ")" : "");
    }
}

#endif
