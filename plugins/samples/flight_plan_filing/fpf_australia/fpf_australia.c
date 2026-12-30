/*
 * fpf_australia - files flight plans (flight notifications) in Australia: Airservices Australia's NAIPS, SOAP 1.1.
 *
 * Specification (read December 2026):
 *   https://www.airservicesaustralia.com/naips/briefing-service?xsd=1   the schema: submit-icao-fn-rqs / submit-icao-fn-rsp
 *   https://data.airservicesaustralia.com/data-product/flight-briefing-data   access ("NAIPS Interface Control Document")
 *
 * ACCESS: a subscription with Airservices (it includes the Interface Control Document) and a NAIPS account.
 *
 * WHAT IS NOT CERTAIN: the PUBLISHED service description (briefing-service?wsdl) offers briefings only. The flight
 * notification messages are in its schema, but not one of its operations takes them: which address does, and its
 * SOAPAction, is in the Interface Control Document, which was not read. So there is no address here (both settings are empty)
 * and the SOAPAction "submit-icao-fn" is a guess after the pattern of the published ones ("loc-brief" takes loc-brief-rqs):
 * a setting. The message itself is valid against the published schema.
 *
 * Not done here: amend / cancel (revise-active-fn-rqs), the SARTIME-only notification, more than one stage.
 */
#include "../engine/fpf_engine.h"

enum { X_SARTIME };
static const FpfField extraFields[] = {
    { "x.sartime", "SARTIME for the arrival (UTC)", FPF_EXTRA(X_SARTIME), FPF_TEXT, "", "optional: YYYY-MM-DD HHMM", FPF_UPPER },
};

static long long Sartime(const FpfPlan* p)      /* -1 = not one */
{
    const char* s = p->extra[X_SARTIME];
    char date[12];
    if ((strlen(s) != 15) || (s[10] != ' '))
        return -1;
    snprintf(date, sizeof(date), "%.10s", s);
    return ParseUtc(date, s + 11);
}

static void Limit(FpfIssues* issues, const char* field, const char* name, const char* value, int max)
{
    if ((int)strlen(value) > max)
        Issue(issues, FPF_ERROR, field, "%s: NAIPS takes at most %d characters.", name, max);
}

/* item 18 subfields NAIPS knows, with their longest text */
static const struct { const char* name; const char* element; int max; } SUBFIELDS[] = {     /* in the schema's order */
    { "NAV", "nav", 17 }, { "COM", "com", 17 }, { "DAT", "dat", 17 }, { "SUR", "sur", 17 }, { "DEP", "dep", 17 }, { "DEST", "dest", 17 },
    { "EET", "eet", 500 }, { "SEL", "sel", 4 }, { "TYP", "typ", 11 }, { "CODE", "code", 6 }, { "DLE", "dle", 286 }, { "OPR", "opr", 20 },
    { "ORGN", "orgn", 25 }, { "PER", "per", 1 }, { "ALTN", "altn", 11 }, { "RALT", "ralt", 24 }, { "TALT", "talt", 17 }, { "RIF", "rif", 142 }, { "RMK", "rmk", 335 } };

/* item 19's remarks; NAIPS has no field for the aircraft's colour, which a search needs: in front of them */
static void Remarks(const FpfPlan* p, char* out, int size)
{
    char t[320];
    snprintf(t, sizeof(t), "%s%s%s", (p->color[0] != 0) ? "ACFT COLOUR " : "", p->color, (p->color[0] != 0) ? " " : "");
    snprintf(t + strlen(t), sizeof(t) - strlen(t), "%s", p->remarks);
    CleanText(t, "/", out, size);
}

static void Check(const FpfPlan* p, FpfIssues* issues)
{
    FpfItem18 f;
    char t[80];
    int i;
    long long etd = PlanEtd(p), sar = Sartime(p);
    if (etd - NowUtc() > 120LL * 3600)
        Issue(issues, FPF_ERROR, "time", "Airservices takes a flight plan at most 120 hours before departure.");
    if (strcmp(p->level, "VFR") == 0)
        Issue(issues, FPF_ERROR, "level", "NAIPS needs a planned level also for VFR: A045, F120.");
    if (p->reg[0] == 0) {
        if (p->type[0] != 'M')
            Issue(issues, FPF_ERROR, "reg", "The registration (REG/) is needed for civil flights.");
    }
    else if (!IsAlnumText(p->reg, 2, 11))
        Issue(issues, FPF_ERROR, "reg", "Registration: 2 to 11 letters / digits, one aircraft.");
    if (atoi(p->number) > 10)
        Issue(issues, FPF_ERROR, "number", "NAIPS takes at most 10 aircraft in one flight plan.");
    Item18Read(p, 0, &f);
    for (i = 0; i < (int)(sizeof(SUBFIELDS) / sizeof(SUBFIELDS[0])); i++) {
        const char* v = Item18Get(&f, SUBFIELDS[i].name);
        snprintf(t, sizeof(t), "%s/", SUBFIELDS[i].name);
        Limit(issues, "other", t, v, SUBFIELDS[i].max);
        if (strpbrk(v, ".,?:'=") != NULL)
            Issue(issues, FPF_ERROR, "other", "%s: letters, digits and spaces only.", t);
        if ((strchr(v, '+') != NULL) && (strcmp(SUBFIELDS[i].name, "RMK") != 0))
            Issue(issues, FPF_ERROR, "other", "%s: letters, digits and spaces only.", t);
    }
    if ((p->pilot[0] == 0) || (p->phone[0] == 0))
        Issue(issues, FPF_ERROR, "phone", "NAIPS needs the pilot's name and phone number.");
    Limit(issues, "pilot", "The pilot's name", p->pilot, 20);
    Limit(issues, "phone", "The phone number", p->phone, 19);
    {
        char r[320];
        Remarks(p, r, sizeof(r));
        Limit(issues, "remarks", "The aircraft's colour and the remarks of item 19 together", r, 134);
    }
    if (p->extra[X_SARTIME][0] != 0) {
        if (sar < 0) Issue(issues, FPF_ERROR, "x.sartime", "SARTIME: YYYY-MM-DD HHMM, UTC.");
        else if ((etd >= 0) && (Minutes(p->eet) > 0) && (sar < etd + Minutes(p->eet) * 60LL))
            Issue(issues, FPF_ERROR, "x.sartime", "The SARTIME is before the arrival.");
    }
    if (atoi(p->dinghies) > 0) {
        if (atoi(p->dinghyCapacity) <= 0) Issue(issues, FPF_ERROR, "dinghycapacity", "The dinghies' capacity is missing.");
        if (p->dinghyColor[0] == 0) Issue(issues, FPF_ERROR, "dinghycolor", "The dinghies' colour is missing.");
        Limit(issues, "dinghycolor", "The dinghies' colour", p->dinghyColor, 10);
    }
}

static void Review(const FpfPlan* p, FpfBuf* html)
{
    if (p->extra[X_SARTIME][0] != 0)
        BufPut(html, "<div class=\"box warn\"><b>SARTIME</b>: cancel it with CENSAR after landing, else search and rescue starts.</div>");
    BufPut(html, "<h4>Without a NAIPS interface subscription</h4><p>File it yourself on NAIPS (www.airservicesaustralia.com/naips) with the values above.</p>");
}

static void El(FpfBuf* b, const char* name, const char* value)
{
    if (value[0] == 0)
        return;
    BufAdd(b, "<np:%s>", name);
    BufXml(b, value);
    BufAdd(b, "</np:%s>", name);
}

static void Codes(FpfBuf* b, const char* name, const char* text, const char* const* codes)       /* "SDE1" -> "S D E1" */
{
    char c[4];
    int n = 0;
    BufAdd(b, "<np:%s>", name);
    while (NextCode(&text, codes, c) != 0)
        BufAdd(b, "%s%s", (n++ > 0) ? " " : "", c);
    BufAdd(b, "</np:%s>", name);
}

static void UtcStamp(long long t, char* out, int size)
{
    char date[16], hhmm[8];
    UtcText(t, date, sizeof(date), hhmm, sizeof(hhmm));
    snprintf(out, (size_t)size, "%sT%.2s:%.2s:00Z", date, hhmm, hhmm + 2);
}

/* degrees of "3352S" / "15110E"; 0 = not one */
static int Degrees(const char* s, int digits, double* out)
{
    char d[8];
    if (((int)strlen(s) < digits + 1) || (digits > 5))
        return 0;
    memcpy(d, s, (size_t)digits);
    d[digits] = 0;
    if (!IsDigits(d, digits, digits))
        return 0;
    *out = atoi(d) / 100 + (atoi(d) % 100) / 60.0;
    if ((s[digits] == 'S') || (s[digits] == 'W'))
        *out = -*out;
    return strchr("NSEW", s[digits]) != NULL;
}

static void Waypoint(FpfBuf* b, const char* name)
{
    double lat, lng;
    int n = (int)strlen(name);
    BufPut(b, "<np:waypoint>");
    if ((n == 11) && Degrees(name, 4, &lat) && Degrees(name + 5, 5, &lng))      /* 3352S15110E */
        BufAdd(b, "<np:coord><np:lat>%.4f</np:lat><np:long>%.4f</np:long></np:coord>", lat, lng);
    else if ((n >= 8) && (n <= 11) && IsDigits(name + n - 6, 6, 6)) {           /* SY180040: bearing 180, 40 NM */
        char loc[8];
        snprintf(loc, sizeof(loc), "%.*s", n - 6, name);
        BufPut(b, "<np:bear-dist>");
        El(b, "loc", loc);
        BufAdd(b, "<np:bear>%d</np:bear><np:dist>%s</np:dist></np:bear-dist>", (atoi(name + n - 6) / 1000) % 360, name + n - 3);
    }
    else
        El(b, "loc", name);
    BufPut(b, "</np:waypoint>");
}

/* "DCT WOL H65 RAZZI/N0140A080 DCT": a segment = the airway to a point, the point, what changes there */
static void Route(const FpfPlan* p, FpfBuf* b)
{
    const char* s = p->route;
    char w[40], next[40] = "", airway[8] = "";
    int bNext = NextWord(&s, next, sizeof(next));
    BufPut(b, "<np:route>");
    El(b, "speed", p->speed);
    El(b, "level", p->level);
    while (bNext) {
        char* slash;
        Copy(w, sizeof(w), next);
        bNext = NextWord(&s, next, sizeof(next));
        if (strcmp(w, "DCT") == 0) { airway[0] = 0; continue; }
        /* an airway: letters then digits, between two points ("H65", "UL53"); a point with a digit is a position or has a / */
        if (bNext && (strcmp(next, "DCT") != 0) && (strcmp(next, "VFR") != 0) && (strcmp(next, "IFR") != 0) && IsAlnumText(w, 2, 5) &&
            isalpha((unsigned char)w[0]) && isdigit((unsigned char)w[strlen(w) - 1])) {
            Copy(airway, sizeof(airway), w);
            continue;
        }
        BufPut(b, "<np:segment>");
        El(b, "ats-route", airway);
        airway[0] = 0;
        slash = strchr(w, '/');
        if (slash != NULL) *slash = 0;
        Waypoint(b, w);
        if (slash != NULL) {        /* N0140A080 */
            int n = (slash[1] == 'M') ? 4 : 5;
            char speed[8];
            snprintf(speed, sizeof(speed), "%.*s", n, slash + 1);
            if (((int)strlen(slash + 1) > n) && IsSpeed(speed)) { El(b, "new-speed", speed); El(b, "new-level", slash + 1 + n); }
        }
        if (bNext && ((strcmp(next, "VFR") == 0) || (strcmp(next, "IFR") == 0))) {
            El(b, "new-rules", next);
            bNext = NextWord(&s, next, sizeof(next));
        }
        BufPut(b, "</np:segment>");
    }
    BufPut(b, "</np:route>");
}

static const char* Has(const char* text, const char* letter) { return (strstr(text, letter) != NULL) ? "true" : "false"; }

static void BuildFile(const FpfPlan* p, const FpfAccount* a, const char* baseUrl, FpfFiling* filing, FpfRequest* out)
{
    FpfBuf* b = &out->body;
    FpfItem18 f;
    char t[200], user[120];
    int i;
    (void)filing;
    Copy(user, sizeof(user), a->user);
    Upper(user);                    /* NAIPSAccountId: capitals, digits, _ . - */
    if ((strlen(a->password) < 7) || (strlen(a->password) > 20)) {
        Copy(out->error, sizeof(out->error), "A NAIPS password has 7 to 20 letters and digits: check the account.");
        return;
    }
    Setting("source", "", t, sizeof(t));
    if (t[0] == 0) {
        Copy(out->error, sizeof(out->error), "Set the source name Airservices gave you in Settings / Plugins first.");
        return;
    }
    Copy(out->url, sizeof(out->url), baseUrl);          /* the setting is the whole address */
    BufPut(b, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<soapenv:Envelope xmlns:soapenv=\"http://schemas.xmlsoap.org/soap/envelope/\" xmlns:np=\"http://www.airservicesaustralia.com/naips/xsd\">"
        "<soapenv:Body><np:submit-icao-fn-rqs source=\"");
    BufXml(b, t);
    BufPut(b, "\" requestor=\"");
    BufXml(b, user);
    BufPut(b, "\" password=\"");
    BufXml(b, a->password);
    BufPut(b, "\"><np:flight-notif>");
    Setting("soapAction", "submit-icao-fn", t, sizeof(t));
    CleanText(t, "-_/.:#", t, sizeof(t));
    BufAdd(&out->headers, "Content-Type: text/xml; charset=utf-8\r\nSOAPAction: \"%s\"\r\n", t);
    BufAdd(b, "<np:domestic>%s</np:domestic><np:stage number=\"1\">", ((p->dep[0] == 'Y') && (p->dest[0] == 'Y')) ? "true" : "false");
    El(b, "acid", p->acid);
    El(b, "frul", p->rules);
    El(b, "ftyp", p->type);
    BufAdd(b, "<np:num-acft>%d</np:num-acft>", (atoi(p->number) > 0) ? atoi(p->number) : 1);
    El(b, "atyp", p->aircraft);
    El(b, "wtc", p->wake);
    Codes(b, "nav-com-equip", p->equipment, EQUIPMENT_CODES);
    Codes(b, "surv-equip", p->surveillance, SURVEILLANCE_CODES);
    El(b, "adep", p->dep);
    UtcStamp(PlanEtd(p), t, sizeof(t));
    El(b, "etd", t);
    El(b, "ades", p->dest);
    Duration(p->eet, t, sizeof(t));
    El(b, "teet", t);
    El(b, "altn", p->alt1);
    El(b, "altn", p->alt2);
    Route(p, b);
    El(b, "reg", p->reg);
    Item18Read(p, 0, &f);           /* without DOF/: etd has the date */
    BufPut(b, "<np:other-info>");
    El(b, "sts", Item18Get(&f, "STS"));
    if (p->pbn[0] != 0) Codes(b, "pbn", p->pbn, PBN_CODES);
    for (i = 0; i < (int)(sizeof(SUBFIELDS) / sizeof(SUBFIELDS[0])); i++)
        El(b, SUBFIELDS[i].element, Item18Get(&f, SUBFIELDS[i].name));
    BufPut(b, "</np:other-info>");
    if (p->extra[X_SARTIME][0] != 0) {
        UtcStamp(Sartime(p), t, sizeof(t));
        BufPut(b, "<np:sartimeinfo>");
        El(b, "sartime", t);
        BufPut(b, "<np:ats-unit>CENSAR</np:ats-unit><np:endpoint>ARR</np:endpoint>");
        El(b, "location", p->dest);
        BufPut(b, "</np:sartimeinfo>");
    }
    BufPut(b, "<np:suppl-info>");
    Duration(p->endurance, t, sizeof(t));
    El(b, "end", t);
    El(b, "pob", (p->pob[0] != 0) ? p->pob : "TBN");
    BufAdd(b, "<np:radios uhf=\"%s\" vhf=\"%s\" elt-406-MHz=\"%s\"/>", Has(p->radio, "U"), Has(p->radio, "V"), Has(p->radio, "E"));
    BufAdd(b, "<np:survival polar=\"%s\" desert=\"%s\" maritime=\"%s\" jungle=\"%s\"/>", Has(p->survival, "P"), Has(p->survival, "D"), Has(p->survival, "M"), Has(p->survival, "J"));
    BufAdd(b, "<np:jackets light=\"%s\" fluor=\"%s\" uhf=\"%s\" vhf=\"%s\"/>", Has(p->jackets, "L"), Has(p->jackets, "F"), Has(p->jackets, "U"), Has(p->jackets, "V"));
    if (atoi(p->dinghies) > 0) {
        BufAdd(b, "<np:dinghies><np:number>%d</np:number><np:capacity>%d</np:capacity><np:covered>%s</np:covered>", atoi(p->dinghies), atoi(p->dinghyCapacity), (p->dinghyCover[0] != 0) ? "true" : "false");
        CleanText(p->dinghyColor, "/", t, 11);
        El(b, "colour", t);
        BufPut(b, "</np:dinghies>");
    }
    Remarks(p, t, sizeof(t));
    El(b, "rmk", t);
    CleanText(p->pilot, ".-'", t, 21);
    BufPut(b, "<np:pilot name=\"");
    BufXml(b, t);
    BufPut(b, "\" phone=\"");
    BufXml(b, p->phone);
    BufPut(b, "\"/>");
    BufPut(b, "</np:suppl-info></np:stage></np:flight-notif></np:submit-icao-fn-rqs></soapenv:Body></soapenv:Envelope>");
}

/* <np:submit-icao-fn-rsp status="SUCCESS"><np:fpl-text>(FPL-...)</np:fpl-text>, else <np:info>why</np:info> */
static int ParseReply(int action, int httpStatus, const char* reply, FpfFiling* filing)
{
    const char* r = XFind(reply, "submit-icao-fn-rsp");
    const char* e;
    char s[40];
    (void)action;
    (void)httpStatus;
    if (r == NULL) {
        if (XFind(reply, "Fault") == NULL)
            return 0;
        filing->status = FPF_REJECTED;          /* a SOAP fault: the request was not carried out */
        XText(XFind(reply, "faultstring"), filing->text, sizeof(filing->text));
        return 1;
    }
    if (!XAttr(r, "status", s, sizeof(s)))
        return 0;
    if (strcmp(s, "SUCCESS") == 0) {
        filing->status = FPF_ACCEPTED;
        XText(XFind(r, "fpl-text"), filing->text, sizeof(filing->text));
        return 1;
    }
    e = XFind(r, "info");
    if (strcmp(s, "QUEUED") == 0) filing->status = FPF_MANUAL;
    else if (strcmp(s, "PASSWORD_EXPIRY_IMMINENT") == 0) return 0;      /* says nothing about the flight plan */
    else if (strcmp(s, "ERROR") == 0) filing->status = FPF_UNKNOWN;     /* "an unexpected error occurred": it may be there */
    else filing->status = FPF_REJECTED;
    XText(e, filing->text, sizeof(filing->text));
    if (filing->text[0] == 0) snprintf(filing->text, sizeof(filing->text), "NAIPS: %s", s);
    return 1;
}

static const FpfAdapter fpfAdapter = {
    .title = "File flight plan: Australia",
    .menuLabel = "FPL Australia",
    .version = "1.0.1",
    .service = "Airservices Australia (NAIPS)",
    .color = "#43a047",
    .intro = "",
    .route = { .transitionAltFt = 10000, .bLocalIdents = 0, .bKeepProcedures = 0 },
    .testUrl = "",
    .operationalUrl = "",
    .userLabel = "NAIPS user name",
    .passwordLabel = "NAIPS password",
    .user2Label = NULL,
    .settings = "{\"key\":\"source\",\"label\":\"Source\",\"type\":\"text\",\"default\":\"\",\"help\":\"The name of your system, agreed with Airservices\"},"
        "{\"key\":\"soapAction\",\"label\":\"SOAPAction\",\"type\":\"text\",\"default\":\"submit-icao-fn\",\"help\":\"From the NAIPS Interface Control Document\"},",
    .extra = extraFields,
    .extraCount = (int)(sizeof(extraFields) / sizeof(extraFields[0])),
    .Check = Check,
    .Review = Review,
    .BuildFile = BuildFile,
    .ParseReply = ParseReply,
    .actions = NULL,
    .actionCount = 0,
};

#include "../engine/fpf_engine.c"
