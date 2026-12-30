/*
 * fpf_europe - files IFR flight plans in Europe: EUROCONTROL's Network Manager (IFPS), which takes the flight plans of the
 * whole IFPS zone, as an FF-ICE filed flight plan (eFPL): FIXM Core 4.3 + FF-ICE Message 1.1, POSTed to the NM B2B
 * filing service with the operator's client certificate.
 *
 * Specification (read December 2026):
 *   https://www.fixm.aero/releases/FFICE-Msg-1.1.0/ , FIXM-4.3.0/    the message (this file's XML is valid against both)
 *   IFPS Users Manual, WAVE-2.3, appendix "eFPL Composition"         what an eFPL needs, ACK / MAN / REJ
 *   https://www.eurocontrol.int/service/network-manager-business-business-b2b-web-services    access
 *
 * ACCESS: airlines, operators, flight plan service providers get a certificate from EUROCONTROL: first PREOPS (test), after
 * a validation OPS. A private pilot does not. Without one, use the message of the review page: the State's own flight plan
 * portal or the ARO of the departure aerodrome.
 *
 * WHAT IS NOT CERTAIN: the NM B2B Reference Manual (addresses, the envelope around the FIXM message) is open to certificate
 * holders only, so it was not read. The addresses are settings, and Envelope() below is the one place to wrap the message.
 *
 * WHAT IS LEFT OUT: a wholly IFR civil flight in the areas of the FF-ICE mandate must also give a 4D trajectory, climb and
 * descent performance and the take-off mass. This file files the route as text ("light" eFPL): NM may refuse it for them.
 */
#include "../engine/fpf_engine.h"

/* the subfields of item 18 this file can not put into the FIXM message */
static const char* const NOT_CARRIED[] = { "DLE", "PER", "ALTN", "RALT", "RIF", "ORGN", "DEP", "DEST", NULL };

static void Check(const FpfPlan* p, FpfIssues* issues)
{
    FpfItem18 f;
    long long etd = PlanEtd(p), now = NowUtc();
    int i;
    if (p->rules[0] == 'V')
        Issue(issues, FPF_ERROR, "rules", "EUROCONTROL does not process VFR flight plans: file it with the State of departure (its web portal or ARO).");
    if (etd - now > 120LL * 3600)
        Issue(issues, FPF_ERROR, "time", "EUROCONTROL takes a flight plan at most 120 hours before departure.");
    else if ((etd >= now) && (etd - now < 3 * 3600))
        Issue(issues, FPF_WARNING, "time", "Less than 3 hours before departure: file at least 3 hours ahead where flow regulations may apply (60 minutes is the usual minimum).");
    if ((strcmp(p->dep, "ZZZZ") == 0) || (strcmp(p->dest, "ZZZZ") == 0) || (strcmp(p->alt1, "ZZZZ") == 0) || (strcmp(p->alt2, "ZZZZ") == 0))
        Issue(issues, FPF_WARNING, "dep", "An aerodrome without an ICAO code (ZZZZ): the electronic message can not name it. File the message of the review page another way.");
    if ((p->rules[0] == 'I') && (p->type[0] != 'M'))
        Issue(issues, FPF_WARNING, "", "Wholly IFR civil flights in the FF-ICE mandate area also need a trajectory, performance data and the take-off mass, which this plugin does not send: it may be refused.");
    Item18Read(p, 1, &f);
    for (i = 0; NOT_CARRIED[i] != NULL; i++)
        if (Item18Get(&f, NOT_CARRIED[i])[0] != 0)
            Issue(issues, FPF_WARNING, "other", "%s/ is in the ICAO message but not in the electronic one.", NOT_CARRIED[i]);
}

static void Review(const FpfPlan* p, FpfBuf* html)
{
    (void)p;
    BufPut(html, "<h4>Without a EUROCONTROL certificate</h4><p>File the message above on the flight plan portal of your State, or with the ARO of the departure aerodrome. "
        "An AFTN user sends it to both IFPS units: <b>EUCHZMFP EUCBZMFP</b>.</p>");
}

/* ---- the FIXM message ---- */

static void El(FpfBuf* b, const char* name, const char* value)      /* <name>value</name>; none when empty */
{
    if (value[0] == 0)
        return;
    BufAdd(b, "<%s>", name);
    BufXml(b, value);
    BufAdd(b, "</%s>", name);
}

static void Codes(FpfBuf* b, const char* name, const char* text, const char* const* codes, const char* wanted)      /* a list: only the codes of wanted, " E1 E2 " */
{
    FpfBuf t = { 0 };
    char c[4], find[8];
    while (NextCode(&text, codes, c) != 0) {
        snprintf(find, sizeof(find), " %s ", c);
        if (strstr(wanted, find) != NULL)
            BufAdd(&t, "%s%s", (t.n > 0) ? " " : "", c);
    }
    El(b, name, BufText(&t));
    BufFree(&t);
}

static void Words(FpfBuf* b, const char* name, const char* letters, const char* const* map)     /* "UV" by { "U", "ULTRA...", ... } */
{
    FpfBuf t = { 0 };
    int i;
    for (i = 0; map[i] != NULL; i += 2)
        if (strstr(letters, map[i]) != NULL)
            BufAdd(&t, "%s%s", (t.n > 0) ? " " : "", map[i + 1]);
    El(b, name, BufText(&t));
    BufFree(&t);
}

static void UtcStamp(long long t, char* out, int size)
{
    char date[16], hhmm[8];
    UtcText(t, date, sizeof(date), hhmm, sizeof(hhmm));
    snprintf(out, (size_t)size, "%sT%.2s:%.2s:%02dZ", date, hhmm, hhmm + 2, (int)(t % 60));
}

static void Aerodrome(FpfBuf* b, const char* name, const char* code)
{
    if (code[0] != 0)
        BufAdd(b, "<fx:%s><fb:locationIndicator>%s</fb:locationIndicator></fx:%s>", name, code, name);
}

static void Aircraft(const FpfPlan* p, const FpfItem18* f, FpfBuf* b)
{
    static const char* const radio[] = { "E", "EMERGENCY_LOCATOR_TRANSMITTER", "U", "ULTRA_HIGH_FREQUENCY", "V", "VERY_HIGH_FREQUENCY", NULL };
    static const char* const jackets[] = { "F", "FLUORESCENCE", "L", "LIGHTS", "U", "ULTRA_HIGH_FREQUENCY", "V", "VERY_HIGH_FREQUENCY", NULL };
    static const char* const survival[] = { "D", "DESERT", "J", "JUNGLE", "M", "MARITIME", "P", "POLAR", NULL };
    BufPut(b, "<fx:aircraft>");
    El(b, "fx:aircraftAddress", Item18Get(f, "CODE"));
    BufAdd(b, "<fx:aircraftType><fx:aircraftCount>%d</fx:aircraftCount>", (atoi(p->number) > 0) ? atoi(p->number) : 1);
    if (strcmp(p->aircraft, "ZZZZ") == 0) El(b, "fx:otherAircraftType", Item18Get(f, "TYP"));
    else El(b, "fx:icaoAircraftTypeDesignator", p->aircraft);
    BufPut(b, "</fx:aircraftType><fx:capabilities><fx:communication>");
    Codes(b, "fx:communicationCapabilityCode", p->equipment, EQUIPMENT_CODES, " E1 E2 E3 H M1 M2 M3 P1 P2 P3 P4 P5 P6 P7 P8 P9 U V Y ");
    Codes(b, "fx:datalinkCommunicationCapabilityCode", p->equipment, EQUIPMENT_CODES, " J1 J2 J3 J4 J5 J6 J7 ");
    El(b, "fx:otherCommunicationCapabilities", Item18Get(f, "COM"));
    El(b, "fx:otherDatalinkCapabilities", Item18Get(f, "DAT"));
    El(b, "fx:selectiveCallingCode", Item18Get(f, "SEL"));
    BufPut(b, "</fx:communication><fx:navigation>");
    Codes(b, "fx:navigationCapabilityCode", p->equipment, EQUIPMENT_CODES, " A B C D F G I K L O T W X ");
    El(b, "fx:otherNavigationCapabilities", Item18Get(f, "NAV"));
    Codes(b, "fx:performanceBasedCode", p->pbn, PBN_CODES, " A1 B1 B2 B3 B4 B5 B6 C1 C2 C3 C4 D1 D2 D3 D4 L1 O1 O2 O3 O4 S1 S2 T1 T2 ");
    BufPut(b, "</fx:navigation>");
    if (HasCode(p->equipment, EQUIPMENT_CODES, "S"))
        BufPut(b, "<fx:standardCapabilities>STANDARD</fx:standardCapabilities>");
    BufPut(b, "<fx:surveillance>");
    El(b, "fx:otherSurveillanceCapabilities", Item18Get(f, "SUR"));
    Codes(b, "fx:surveillanceCapabilityCode", p->surveillance, SURVEILLANCE_CODES, " A B1 B2 C D1 E G1 H I L P S U1 U2 V1 V2 X ");
    BufPut(b, "</fx:surveillance><fx:survival>");
    if (atoi(p->dinghies) > 0) {
        BufPut(b, "<fx:dinghyInformation>");
        El(b, "fx:colour", p->dinghyColor);
        if (p->dinghyCover[0] != 0) BufPut(b, "<fx:covered>COVERED</fx:covered>");
        BufAdd(b, "<fx:number>%d</fx:number>", atoi(p->dinghies));
        if (atoi(p->dinghyCapacity) > 0) BufAdd(b, "<fx:totalCapacity>%d</fx:totalCapacity>", atoi(p->dinghyCapacity));
        BufPut(b, "</fx:dinghyInformation>");
    }
    Words(b, "fx:emergencyRadioCapabilityType", p->radio, radio);
    Words(b, "fx:lifeJacketType", p->jackets, jackets);
    El(b, "fx:survivalEquipmentRemarks", p->remarks);
    Words(b, "fx:survivalEquipmentType", p->survival, survival);
    BufPut(b, "</fx:survival></fx:capabilities>");
    El(b, "fx:coloursAndMarkings", p->color);
    if (IsAlnumText(p->reg, 1, 7)) El(b, "fx:registration", p->reg);
    El(b, "fx:wakeTurbulence", p->wake);
    BufPut(b, "</fx:aircraft>");
}

/* "LGGG0035 LCCC0110": the elapsed time to each FIR (or point), in order */
static void Eets(const char* text, FpfBuf* b)
{
    char w[24], d[16];
    int seq = 0;
    while (NextWord(&text, w, sizeof(w)) != 0) {
        int n = (int)strlen(w);
        if ((n < 5) || !IsDigits(w + n - 4, 4, 4))
            continue;
        Duration(w + n - 4, d, sizeof(d));
        w[n - 4] = 0;
        BufAdd(b, "<fx:estimatedElapsedTime seqNum=\"%d\"><fx:elapsedTime>%s</fx:elapsedTime><fx:location>", seq++, d);
        if (IsAlnumText(w, 4, 4) && (strpbrk(w, "0123456789") == NULL)) El(b, "fx:region", w);
        else if (IsAlnumText(w, 1, 5)) { BufPut(b, "<fx:point><fb:designatedPoint>"); El(b, "fb:designator", w); BufPut(b, "</fb:designatedPoint></fx:point>"); }
        else BufPut(b, "<fx:region>ZZZZ</fx:region>");
        BufPut(b, "</fx:location></fx:estimatedElapsedTime>");
    }
}

static void Route(const FpfPlan* p, const FpfItem18* f, FpfBuf* b)
{
    char t[16];
    int n = atoi(p->level + 1);
    BufPut(b, "<fx:routeTrajectoryGroup><fx:desired><fx:routeInformation><fx:cruisingLevel>");
    if (strcmp(p->level, "VFR") == 0) BufPut(b, "<fb:visualFlightRules>VFR</fb:visualFlightRules>");
    else if (p->level[0] == 'F') BufAdd(b, "<fb:flightLevel uom=\"FL\">%d</fb:flightLevel>", n);
    else if (p->level[0] == 'S') BufAdd(b, "<fb:flightLevel uom=\"SM\">%d</fb:flightLevel>", n);
    else if (p->level[0] == 'A') BufAdd(b, "<fb:altitude uom=\"FT\">%d</fb:altitude>", n * 100);
    else BufAdd(b, "<fb:altitude uom=\"M\">%d</fb:altitude>", n * 10);
    n = atoi(p->speed + 1);
    BufPut(b, "</fx:cruisingLevel>");
    if (p->speed[0] == 'M') BufAdd(b, "<fx:cruisingSpeed uom=\"MACH\">%d.%02d</fx:cruisingSpeed>", n / 100, n % 100);
    else BufAdd(b, "<fx:cruisingSpeed uom=\"%s\">%d</fx:cruisingSpeed>", (p->speed[0] == 'K') ? "KM_H" : "KT", n);
    Eets(Item18Get(f, "EET"), b);
    El(b, "fx:routeText", p->route);
    Duration(p->eet, t, sizeof(t));
    El(b, "fx:totalEstimatedElapsedTime", t);
    BufPut(b, "</fx:routeInformation></fx:desired></fx:routeTrajectoryGroup>");
}

/* the GUFI (the flight's worldwide number) is made by the filer, once per flight plan: filing->id = the number,
   filing->stamp = when it was made */
static void Identification(const FpfPlan* p, const FpfFiling* filing, FpfBuf* b)
{
    char domain[40], owner[80];
    Setting("gufiDomain", "Internet domain name", domain, sizeof(domain));
    Setting("gufiOwner", "", owner, sizeof(owner));
    BufPut(b, "<fx:flightIdentification>");
    El(b, "fx:aircraftIdentification", p->acid);
    BufAdd(b, "<fx:gufi codeSpace=\"urn:uuid\" creationTime=\"%s\" namespaceDomain=\"%s\" namespaceIdentifier=\"", filing->stamp,
        (strncmp(domain, "Airline", 7) == 0) ? "OPERATING_AGENCY_DESIGNATOR" : "FULLY_QUALIFIED_DOMAIN_NAME");
    BufXml(b, owner);
    BufAdd(b, "\">%s</fx:gufi></fx:flightIdentification>", filing->id);
}

static void MessageStart(FpfBuf* b)
{
    BufPut(b, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<ffice:FficeMessage xmlns:ffice=\"http://www.fixm.aero/app/ffice/1.1\" xmlns:fx=\"http://www.fixm.aero/flight/4.3\" "
        "xmlns:fb=\"http://www.fixm.aero/base/4.3\"><ffice:flight>");
}

static void MessageEnd(const char* type, int version, FpfBuf* b)
{
    char id[40], now[32];
    Uuid(id);
    UtcStamp(NowUtc(), now, sizeof(now));
    BufPut(b, "</ffice:flight>");
    if (version > 0) BufAdd(b, "<ffice:operatorFlightPlanVersion>%d</ffice:operatorFlightPlanVersion>", version);
    BufAdd(b, "<ffice:timestamp>%s</ffice:timestamp><ffice:type>%s</ffice:type><ffice:uniqueMessageIdentifier codeSpace=\"urn:uuid\">%s</ffice:uniqueMessageIdentifier></ffice:FficeMessage>", now, type, id);
}

static void DepartureElement(const FpfPlan* p, const char* takeoffAlternate, FpfBuf* b)
{
    char t[32];
    UtcStamp(PlanEtd(p), t, sizeof(t));
    BufPut(b, "<fx:departure>");
    Aerodrome(b, "departureAerodrome", p->dep);
    El(b, "fx:estimatedOffBlockTime", t);
    if (IsAlnumText(takeoffAlternate, 4, 4) && (strpbrk(takeoffAlternate, "0123456789") == NULL)) Aerodrome(b, "takeoffAlternateAerodrome", takeoffAlternate);
    BufPut(b, "</fx:departure>");
}

/* CHANGE with the NM B2B Reference Manual in hand: the service's own envelope around the FIXM message, its headers */
static void Envelope(const char* baseUrl, FpfRequest* out)
{
    Copy(out->url, sizeof(out->url), baseUrl);          /* the setting is the whole address of the filing service */
    BufPut(&out->headers, "Content-Type: application/xml; charset=utf-8\r\nAccept: application/xml\r\n");
    Setting("certificate", "", out->certificate, sizeof(out->certificate));
}

static void BuildFile(const FpfPlan* p, const FpfAccount* a, const char* baseUrl, FpfFiling* filing, FpfRequest* out)
{
    FpfBuf* b = &out->body;
    FpfItem18 f;
    char t[80];
    (void)a;
    Setting("gufiOwner", "", t, sizeof(t));
    if (t[0] == 0) {
        Copy(out->error, sizeof(out->error), "Set the flight identifier's owner (your domain name or airline code) in Settings / Plugins first.");
        return;
    }
    Uuid(filing->id);
    UtcStamp(NowUtc(), filing->stamp, sizeof(filing->stamp));
    Envelope(baseUrl, out);
    Item18Read(p, 1, &f);
    MessageStart(b);
    Aircraft(p, &f, b);
    BufPut(b, "<fx:arrival>");
    Aerodrome(b, "destinationAerodrome", p->dest);
    Aerodrome(b, "destinationAerodromeAlternate", p->alt1);
    Aerodrome(b, "destinationAerodromeAlternate", p->alt2);
    BufPut(b, "</fx:arrival>");
    DepartureElement(p, Item18Get(&f, "TALT"), b);
    Identification(p, filing, b);
    El(b, "fx:flightRulesCategory", p->rules);
    El(b, "fx:flightType", p->type);
    if (Item18Get(&f, "OPR")[0] != 0) {
        CleanText(Item18Get(&f, "OPR"), "", t, 61);
        BufPut(b, "<fx:operator><fb:operatingOrganization>");
        El(b, "fb:name", t);
        BufPut(b, "</fb:operatingOrganization></fx:operator>");
    }
    El(b, "fx:remarks", Item18Get(&f, "RMK"));
    Route(p, &f, b);
    El(b, "fx:specialHandling", Item18Get(&f, "STS"));
    BufPut(b, "<fx:supplementaryInformation>");
    Duration(p->endurance, t, sizeof(t));
    El(b, "fx:fuelEndurance", t);
    if (IsDigits(p->pob, 1, 3)) El(b, "fx:personsOnBoard", p->pob);
    BufPut(b, "<fx:pilotInCommand>");
    {
        char phone[40];
        int n = 0;
        const char* s;
        for (s = p->phone; (*s != 0) && (n < 38); s++)          /* "+44 20 1234567": a + in front, digits, spaces, - ( ) */
            if (((*s >= '0') && (*s <= '9')) || (strchr(" -()", *s) != NULL) || ((*s == '+') && (n == 0)))
                phone[n++] = *s;
        phone[n] = 0;
        if (strpbrk(phone, "0123456789") != NULL) {
            BufPut(b, "<fb:contact><fb:phoneFax>");
            El(b, "fb:voice", phone);
            BufPut(b, "</fb:phoneFax></fb:contact>");
        }
    }
    CleanText(p->pilot, ".-'", t, 61);
    El(b, "fb:name", t);
    BufPut(b, "</fx:pilotInCommand></fx:supplementaryInformation>");
    MessageEnd("FILED_FLIGHT_PLAN", 1, b);
}

static void BuildCancel(const FpfPlan* p, const FpfAccount* a, const char* baseUrl, FpfFiling* filing, FpfRequest* out)
{
    (void)a;
    Envelope(baseUrl, out);
    MessageStart(&out->body);
    BufPut(&out->body, "<fx:arrival>");
    Aerodrome(&out->body, "destinationAerodrome", p->dest);
    BufPut(&out->body, "</fx:arrival>");
    DepartureElement(p, "", &out->body);
    Identification(p, filing, &out->body);
    MessageEnd("FLIGHT_CANCELLATION", 0, &out->body);
}

/* a SUBMISSION_RESPONSE (submissionStatus: ACK, MAN, REJ) and / or a FILING_STATUS (filingStatus: ACCEPTABLE,
   NOT_ACCEPTABLE, PENDING), whatever is around it */
static int ParseReply(int action, int httpStatus, const char* reply, FpfFiling* filing)
{
    const char* sub = XFind(reply, "submissionStatus");
    const char* fil = XFind(reply, "filingStatus");
    const char* e;
    char s[24] = "", v[24] = "", m[600];
    (void)httpStatus;
    if (XFind(reply, "FficeMessage") == NULL)
        return 0;
    XText(XFind(sub, "value"), s, sizeof(s));
    XText(XFind(fil, "value"), v, sizeof(v));
    if ((strcmp(s, "REJ") == 0) || ((action < 0) && (strcmp(v, "NOT_ACCEPTABLE") == 0)))
        filing->status = FPF_REJECTED;
    else if (strcmp(s, "MAN") == 0) filing->status = FPF_MANUAL;
    else if ((action < 0) && (strcmp(v, "PENDING") == 0)) filing->status = FPF_MANUAL;
    else if ((strcmp(s, "ACK") == 0) || (strcmp(v, "ACCEPTABLE") == 0)) filing->status = FPF_ACCEPTED;
    else return 0;
    for (e = XFind(reply, "explanation"); e != NULL; e = XFind(e + 1, "explanation"))
        if (XText(e, m, sizeof(m)) && (strlen(filing->text) + strlen(m) + 2 < sizeof(filing->text)))
            snprintf(filing->text + strlen(filing->text), sizeof(filing->text) - strlen(filing->text), "%s\n", m);
    return 1;
}

static const FpfAction actions[] = {
    { "cancel", "Cancel flight plan", "Cancel this flight plan at EUROCONTROL? The flight then needs a new one.", NULL, BuildCancel, 1 },
};

static const FpfAdapter fpfAdapter = {
    .title = "File flight plan: Europe",
    .menuLabel = "FPL Europe",
    .version = "1.0.1",
    .service = "EUROCONTROL Network Manager (IFPS)",
    .color = "#ffca28",
    .intro = "",
    .route = { .transitionAltFt = 5000, .bLocalIdents = 0, .bKeepProcedures = 0 },     /* the transition altitude differs by State: a setting */
    .testUrl = "",
    .operationalUrl = "",
    .userLabel = NULL,              /* the certificate is the account */
    .passwordLabel = NULL,
    .user2Label = NULL,
    .settings = "{\"key\":\"certificate\",\"label\":\"Client certificate\",\"type\":\"text\",\"default\":\"\",\"help\":\"A part of the subject of the NM B2B certificate installed for your Windows user\"},"
        "{\"key\":\"gufiDomain\",\"label\":\"Flight identifier made by\",\"type\":\"select\",\"options\":[\"Internet domain name\",\"Airline code\"],\"default\":\"Internet domain name\"},"
        "{\"key\":\"gufiOwner\",\"label\":\"Its owner\",\"type\":\"text\",\"default\":\"\",\"help\":\"Your company's domain name (example.com) or its ICAO airline code\"},",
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
