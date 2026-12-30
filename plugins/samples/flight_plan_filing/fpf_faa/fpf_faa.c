/*
 * fpf_faa - files flight plans in the United States: the web services of the FAA's Flight Service (Leidos, 1800wxbrief.com),
 * ICAO format, VFR and IFR.
 *
 * Specification (read December 2026):
 *   https://www.1800wxbrief.com/Website/resources/doc/WebService.xml   the operations, every field and its pattern
 *   https://lmfswebservices.atlassian.net/wiki/spaces/WSS/             "Getting started", sample REST requests
 *   POST {base}/FP/file                 type=ICAO & the fields below, form encoded; the answer is JSON
 *   POST {base}/FP/{flightIdentifier}/cancel | activate | close
 *   HTTP Basic: the VENDOR's id and password; webUserName = the pilot's own 1800wxbrief.com account
 *
 * ACCESS: Leidos gives a vendor id to organizations with a completed product (R-FFSP-WebServicesSupport@leidos.com): first
 * for its lab (the test address below), and after its checks for the operational system. Without one nothing can be sent.
 * The operational address below is the one in the specification's example: Leidos confirms yours.
 *
 * Not done here: amend, retrieve, domestic (NAS) format, DVFR / ADIZ fields, extended VFR plans.
 */
#include "../engine/fpf_engine.h"

static void Check(const FpfPlan* p, FpfIssues* issues)
{
    FpfItem18 f;
    FpfBuf t = { 0 };
    long long etd = PlanEtd(p), now = NowUtc();
    if ((p->rules[0] == 'Y') || (p->rules[0] == 'Z'))
        Issue(issues, FPF_ERROR, "rules", "Flight Service takes IFR or VFR only: file the IFR and the VFR part as two flight plans.");
    if (etd - now > 22LL * 3600)
        Issue(issues, FPF_WARNING, "time", "More than 22 hours before departure: air traffic control may not take it yet.");
    if ((p->rules[0] == 'I') && (etd >= now) && (etd - now < 30 * 60))
        Issue(issues, FPF_WARNING, "time", "Less than 30 minutes before departure: an IFR flight plan may not be ready in time.");
    if (strlen(p->equipment) > 64)
        Issue(issues, FPF_ERROR, "equipment", "Equipment (10a): at most 64 characters.");
    if (strlen(p->surveillance) > 25)
        Issue(issues, FPF_ERROR, "surveillance", "Surveillance (10b): at most 25 characters.");
    if (strlen(p->route) > 558)
        Issue(issues, FPF_ERROR, "route", "The route is longer than Flight Service takes (558 characters).");
    if (((p->level[0] == 'S') || (p->level[0] == 'M')))
        Issue(issues, FPF_WARNING, "level", "A metric level: use A or F in the United States.");
    if ((p->level[0] == 'F') && (atoi(p->level + 1) < 180))
        Issue(issues, FPF_ERROR, "level", "Below 18,000 ft write an altitude: A%s.", p->level + 1);
    if ((p->level[0] == 'A') && (atoi(p->level + 1) >= 180))
        Issue(issues, FPF_ERROR, "level", "At and above 18,000 ft write a flight level: F%s.", p->level + 1);
    if ((p->speed[0] == 'K'))
        Issue(issues, FPF_ERROR, "speed", "The speed in knots (N0120) or Mach (M082).");
    if (p->type[0] == 0)
        Issue(issues, FPF_ERROR, "type", "Type of flight is missing.");
    Item18Read(p, 0, &f);
    Item18Write(&f, &t);
    if (t.n > 600)
        Issue(issues, FPF_ERROR, "other", "Item 18 is longer than Flight Service takes (600 characters).");
    else if (t.n > 325)
        Issue(issues, FPF_WARNING, "other", "Item 18 is longer than 325 characters: Flight Service may refuse it.");
    if (strpbrk(BufText(&t), ",+?:'=") != NULL)
        Issue(issues, FPF_ERROR, "other", "Item 18: letters, digits, spaces and full stops only.");
    BufFree(&t);
}

static void Review(const FpfPlan* p, FpfBuf* html)
{
    if (p->rules[0] == 'V')
        BufPut(html, "<div class=\"box warn\"><b>VFR</b>: a filed plan protects nobody until it is ACTIVATED (at departure) and must be CLOSED within 30 minutes of the "
            "arrival time, else search and rescue starts. Do both under Last filed, or by radio / phone with Flight Service (1-800-WX-BRIEF).</div>");
}

static void Param(FpfBuf* b, const char* name, const char* value)
{
    if (value[0] == 0)
        return;
    BufAdd(b, "%s%s=", (b->n > 0) ? "&" : "", name);
    BufUrl(b, value);
}

static void Header(const FpfAccount* a, FpfRequest* out)
{
    FpfBuf pair = { 0 };
    BufPut(&out->headers, "Content-Type: application/x-www-form-urlencoded\r\nAccept: application/json\r\nAuthorization: Basic ");
    BufAdd(&pair, "%s:%s", a->user, a->password);
    BufBase64(&out->headers, BufText(&pair));
    BufPut(&out->headers, "\r\n");
    if (pair.p != NULL) Wipe(pair.p, pair.cap);
    BufFree(&pair);
}

static void BuildFile(const FpfPlan* p, const FpfAccount* a, const char* baseUrl, FpfFiling* filing, FpfRequest* out)
{
    FpfBuf* b = &out->body;
    FpfBuf other = { 0 };
    FpfItem18 f;
    char t[260];
    int bVFR = (p->rules[0] == 'V');
    (void)filing;
    snprintf(out->url, sizeof(out->url), "%s/FP/file", baseUrl);
    Header(a, out);
    Param(b, "type", "ICAO");
    Param(b, "webUserName", a->user2);
    Param(b, "includeCodedMessages", "true");
    Param(b, "flightRules", bVFR ? "VFR" : "IFR");
    Param(b, "aircraftIdentifier", p->acid);
    Param(b, "departure", p->dep);
    Param(b, "destination", p->dest);
    snprintf(t, sizeof(t), "%sT%.2s:%.2s:00.0", p->date, p->time, p->time + 2);
    Param(b, "departureInstant", t);
    Duration(p->eet, t, sizeof(t));
    Param(b, "flightDuration", t);
    Param(b, "route", p->route);
    Param(b, "altDestination1", p->alt1);
    Param(b, "altDestination2", p->alt2);
    Item18Read(p, 0, &f);                       /* without DOF/: departureInstant has the date */
    Item18Write(&f, &other);
    if (strcmp(BufText(&other), "0") != 0)
        Param(b, "otherInfo", BufText(&other));
    BufFree(&other);
    Param(b, "aircraftType", p->aircraft);
    Param(b, "aircraftEquipment", p->equipment);
    Param(b, "surveillanceEquipment", p->surveillance);
    Param(b, "numberOfAircraft", (p->number[0] != 0) ? p->number : "1");
    /* it has no "super": left out, Flight Service takes the type's own */
    Param(b, "wakeTurbulence", (p->wake[0] == 'L') ? "LIGHT" : (p->wake[0] == 'M') ? "MEDIUM" : (p->wake[0] == 'H') ? "HEAVY" : "");
    if (p->speed[0] == 'M') { snprintf(t, sizeof(t), "%d.%02d", atoi(p->speed + 1) / 100, atoi(p->speed + 1) % 100); Param(b, "speedMach", t); }
    else { snprintf(t, sizeof(t), "%d", atoi(p->speed + 1)); Param(b, "speedKnots", t); }
    if (strcmp(p->level, "VFR") == 0) BufPut(b, "&altitudeVFR=true");
    else Param(b, (p->level[0] == 'F') ? "altitudeTypeF" : (p->level[0] == 'S') ? "altitudeTypeS" : (p->level[0] == 'M') ? "altitudeTypeM" :
        bVFR ? "altitudeVFRFL" : "altitudeTypeA", p->level + 1);
    Duration(p->endurance, t, sizeof(t));
    Param(b, "fuelOnBoard", t);
    Param(b, "peopleOnBoardExtended", (p->pob[0] != 0) ? p->pob : "TBN");
    CleanText(p->color, ":", t, sizeof(t));
    Param(b, "aircraftColorExtended", t);
    snprintf(t, sizeof(t), "%s%s%s", p->pilot, (p->phone[0] != 0) ? " " : "", p->phone);
    t[200] = 0;
    Param(b, "pilotData", t);
    Param(b, "typeOfFlight", p->type);
    Param(b, "radios", p->radio);
    Param(b, "survival", p->survival);
    {   /* its letters: L light, U UHF, V VHF, F fluorescein */
        Param(b, "jackets", p->jackets);
    }
    if (atoi(p->dinghies) > 0) {
        snprintf(t, sizeof(t), "%d", atoi(p->dinghies));
        Param(b, "numberOfDinghies", t);
        snprintf(t, sizeof(t), "%d", atoi(p->dinghyCapacity));
        Param(b, "capacityOfDinghies", t);
        CleanText(p->dinghyColor, "", t, 21);
        Param(b, "colorOfDinghies", t);
        Param(b, "coveredDinghies", (p->dinghyCover[0] != 0) ? "true" : "false");
    }
    CleanText(p->remarks, ":", t, sizeof(t));
    Param(b, "suppRemarksExtended", t);
    CleanText(p->pilot, "", t, sizeof(t));
    Param(b, "pilotInCommandExtended", t);
}

/* {"returnStatus":true,"returnMessage":[],"returnCodedMessage":[],"versionStamp":"...","flightIdentifier":"...", ...} */
static int ParseReply(int action, int httpStatus, const char* reply, FpfFiling* filing)
{
    const char* q;
    char m[600];
    (void)httpStatus;
    if (JGet(reply, "returnStatus") == NULL)
        return 0;
    if (JTrue(reply, "returnStatus")) {
        if (action < 0) {
            /* without its number it could not be activated, closed or cancelled: not a clear yes */
            if (!JStr(reply, "flightIdentifier", filing->id, sizeof(filing->id)) || (filing->id[0] == 0))
                return 0;
        }
        if (JGet(reply, "versionStamp") != NULL)
            JStr(reply, "versionStamp", filing->stamp, sizeof(filing->stamp));
        filing->status = FPF_ACCEPTED;
        if (JStr(reply, "beaconCode", m, sizeof(m)) && (m[0] != 0))
            snprintf(filing->text, sizeof(filing->text), "Beacon code %s", m);
        if (JTrue(reply, "isAdizPenetrated"))
            Copy(filing->text, sizeof(filing->text), "The route goes through an ADIZ: its own rules apply.");
        return 1;
    }
    filing->status = FPF_REJECTED;
    for (q = JFirst(JGet(reply, "returnMessage")); q != NULL; q = JNext(q))
        if (JText(q, m, sizeof(m)) && (strlen(filing->text) + strlen(m) + 2 < sizeof(filing->text)))
            snprintf(filing->text + strlen(filing->text), sizeof(filing->text) - strlen(filing->text), "%s\n", m);
    for (q = JFirst(JGet(reply, "returnCodedMessage")); q != NULL; q = JNext(q))
        if (JStr(q, "message", m, sizeof(m)) && (strlen(filing->text) + strlen(m) + 2 < sizeof(filing->text)))
            snprintf(filing->text + strlen(filing->text), sizeof(filing->text) - strlen(filing->text), "%s\n", m);
    return 1;
}

static void Act(const char* what, const FpfAccount* a, const char* baseUrl, FpfFiling* filing, FpfRequest* out)
{
    const char* s;
    for (s = filing->id; *s != 0; s++)          /* 218354344_717225_11803: it goes into the address */
        if (((*s < '0') || (*s > '9')) && (*s != '_')) {
            Copy(out->error, sizeof(out->error), "The flight plan's number is not one of Flight Service.");
            return;
        }
    snprintf(out->url, sizeof(out->url), "%s/FP/%s/%s", baseUrl, filing->id, what);
    Header(a, out);
    Param(&out->body, "includeCodedMessages", "true");
}

static void BuildCancel(const FpfPlan* p, const FpfAccount* a, const char* baseUrl, FpfFiling* filing, FpfRequest* out)
{
    (void)p;
    Act("cancel", a, baseUrl, filing, out);
}

static void BuildClose(const FpfPlan* p, const FpfAccount* a, const char* baseUrl, FpfFiling* filing, FpfRequest* out)
{
    (void)p;
    Act("close", a, baseUrl, filing, out);
}

static void BuildActivate(const FpfPlan* p, const FpfAccount* a, const char* baseUrl, FpfFiling* filing, FpfRequest* out)
{
    char date[16], hhmm[8], t[40];
    (void)p;
    Act("activate", a, baseUrl, filing, out);
    Param(&out->body, "versionStamp", filing->stamp);
    UtcText(NowUtc(), date, sizeof(date), hhmm, sizeof(hhmm));
    snprintf(t, sizeof(t), "%sT%.2s:%.2s:00.0", date, hhmm, hhmm + 2);
    Param(&out->body, "actualDepartureInstant", t);
}

enum { A_CANCEL, A_ACTIVATE, A_CLOSE };
static int CanCancel(const FpfPlan* p, const FpfFiling* f) { (void)p; return f->action < 0; }                                   /* filed, not activated */
static int CanActivate(const FpfPlan* p, const FpfFiling* f) { return (p->rules[0] == 'V') && (f->action < 0); }        /* VFR only */
static int CanCloseIt(const FpfPlan* p, const FpfFiling* f) { return (p->rules[0] == 'V') && (f->action == A_ACTIVATE); }

static const FpfAction actions[] = {
    { "cancel", "Cancel flight plan", "Cancel this flight plan? An IFR plan can not be cancelled this way shortly before departure: call Flight Service then.", CanCancel, BuildCancel, 1 },
    { "activate", "Activate (VFR)", "Activate it now, with the time now as the departure time? Search and rescue starts when it is not closed after the arrival time.", CanActivate, BuildActivate, 0 },
    { "close", "Close (VFR)", "Close it: you have arrived safely?", CanCloseIt, BuildClose, 1 },
};

static const FpfAdapter fpfAdapter = {
    .title = "File flight plan: FAA",
    .menuLabel = "FPL FAA",
    .version = "1.0.1",
    .service = "Flight Service (FAA / Leidos)",
    .color = "#1e88e5",
    .intro = "",
    .route = { .transitionAltFt = 17500, .bLocalIdents = 1, .bKeepProcedures = 1 },    /* flight levels from FL180 */
    .testUrl = "https://ffspelabs.leidos.com/Website2/rest",
    .operationalUrl = "https://lmfsweb.afss.com/Website/rest",
    .userLabel = "Vendor id (from Leidos)",
    .passwordLabel = "Vendor password",
    .user2Label = "The pilot's 1800wxbrief.com user name",
    .settings = "",
    .extra = NULL,
    .extraCount = 0,
    .Check = Check,
    .Review = Review,
    .BuildFile = BuildFile,
    .ParseReply = ParseReply,
    .actions = actions,
    .actionCount = (int)(sizeof(actions) / sizeof(actions[0])),
};

#include "../engine/fpf_engine.c"
