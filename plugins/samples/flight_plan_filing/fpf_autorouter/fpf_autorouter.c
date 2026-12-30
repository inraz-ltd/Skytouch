/*
 * fpf_autorouter - checks and files IFR flight plans in Europe through autorouter (autorouter.aero), a service for general
 * aviation pilots that passes them on to EUROCONTROL and the other addressees.
 *
 * Documentation (read December 2026): https://www.autorouter.aero/wiki/api/ - Authentication, Routes, Flightplans, API Error
 * Handling.
 *
 * ACCESS: an autorouter account for which autorouter has turned on the API (asked for by a support ticket). This file signs
 * in with the pilot's own login ("client credentials"): right for your own use. AN APPLICATION GIVEN TO OTHER PILOTS must be
 * registered with autorouter and use its "authorization code" sign-in, so that it never sees their password: NOT done here.
 *
 * Filing takes several requests, one after the other (Next):
 *     POST /oauth2/token              the token, kept in memory and used again until it expires (autorouter's rule)
 *     POST /router                    a route made from the ICAO flight plan; its number comes back
 *     PUT  /router/<route>            the route is stored
 *     POST /flightplan/file/<route>   FILES the flight plan
 * autorouter publishes no test system, so Test asks only GET /flightplan/validate: EUROCONTROL's check, nothing is filed.
 *
 * What the documentation does not say, and this file therefore handles both ways: the shape of the answer to POST /router
 * (the number as text, as a JSON string or in an object). Not tried with a real account.
 *
 * Left out: the messages "departure" and "arrival" (a wrong one harms a flight that is really flying), a new flight plan at
 * an earlier time ("bring forward" cancels and files again: do that in two steps), briefing packs, the pilot's weight and
 * balance.
 */
#include "../engine/fpf_engine.h"

#define AR_URL "https://api.autorouter.aero/v1.0"

enum { X_AIRCRAFT, X_FUEL };
static const FpfField extraFields[] = {
    { "x.aircraft", "Aircraft number at autorouter", FPF_EXTRA(X_AIRCRAFT), FPF_TEXT, "", "of the aircraft in your autorouter account; empty = its standard aircraft (P28R)", FPF_AIRCRAFT },
    { "x.fuel", "Fuel on board, for autorouter", FPF_EXTRA(X_FUEL), FPF_TEXT, "", "in the fuel units of that aircraft; may stay empty", 0 },
};

enum { A_STATUS, A_DELAY, A_CANCEL };

static struct {
    char token[300], user[120], base[600];      /* the token, whose and where */
    long long until;
    int bNew;                   /* it was made for this very request: a refusal is not its age */
    int step, resume;           /* the request on its way; after the token: the one to go on with */
    char route[100];
    long long eobt;             /* a delay's new off-block time */
} ar;
enum { S_TOKEN, S_ROUTE, S_STORE, S_FILE, S_CHECK, S_ACTION };

/* ---- the requests ---- */

static void OneLine(const FpfPlan* p, int bItem19, FpfBuf* out)
{
    char* c;
    FplMessageWith(p, bItem19, out);
    if (out->p != NULL)
        for (c = out->p; *c != 0; c++)
            if (*c == '\n') *c = ' ';
}

static void JsonPart(FpfBuf* b, const char* name, const char* value)
{
    BufAdd(b, ",\"%s\":\"", name);
    BufJson(b, value);
    BufPut(b, "\"");
}

static void Url(FpfRequest* out, const char* baseUrl, const char* path)
{
    int n = (int)strlen(baseUrl);
    while ((n > 0) && (baseUrl[n - 1] == '/')) n--;
    if (snprintf(out->url, sizeof(out->url), "%.*s%s", n, baseUrl, path) >= (int)sizeof(out->url))
        snprintf(out->error, sizeof(out->error), "The flight plan is too long for autorouter's check");
}

static int IsTokenGood(const FpfAccount* a, const char* baseUrl)
{
    return (ar.token[0] != 0) && (NowUtc() < ar.until) && (strcmp(ar.user, a->user) == 0) && (strcmp(ar.base, baseUrl) == 0);
}

static void Request(int step, int action, const FpfPlan* p, const FpfAccount* a, const char* baseUrl, const FpfFiling* filing, FpfRequest* out)
{
    char path[200];
    FpfBuf fpl = { 0 }, url = { 0 };
    if ((step != S_TOKEN) && !IsTokenGood(a, baseUrl)) {
        ar.resume = step;
        step = S_TOKEN;
    }
    ar.step = step;
    out->bPrepares = (step != S_FILE) && !((step == S_ACTION) && (action != A_STATUS));
    BufPut(&out->headers, "Accept: application/json\r\n");
    if (step == S_TOKEN) {
        Url(out, baseUrl, "/oauth2/token");
        BufPut(&out->headers, "Content-Type: application/x-www-form-urlencoded\r\n");
        BufPut(&out->body, "grant_type=client_credentials&client_id=");
        BufUrl(&out->body, a->user);
        BufPut(&out->body, "&client_secret=");
        BufUrl(&out->body, a->password);
        return;
    }
    BufAdd(&out->headers, "Authorization: Bearer %s\r\n", ar.token);
    switch (step) {
        case S_CHECK:               /* without item 19: the pilot's name and phone do not belong in a web address */
            Copy(out->method, sizeof(out->method), "GET");
            OneLine(p, 0, &fpl);
            BufPut(&url, "/flightplan/validate?fpl=");
            BufUrl(&url, BufText(&fpl));
            Url(out, baseUrl, BufText(&url));
            break;
        case S_ROUTE:
            Url(out, baseUrl, "/router");
            OneLine(p, 1, &fpl);
            BufAdd(&out->body, "{\"departuretime\":%lld,\"aircraftid\":%d", PlanEtd(p), atoi(p->extra[X_AIRCRAFT]));
            JsonPart(&out->body, "departure", p->dep);
            JsonPart(&out->body, "destination", p->dest);
            if ((p->alt1[0] != 0) && (strcmp(p->alt1, "ZZZZ") != 0)) JsonPart(&out->body, "alternate1", p->alt1);
            if ((p->alt2[0] != 0) && (strcmp(p->alt2, "ZZZZ") != 0)) JsonPart(&out->body, "alternate2", p->alt2);
            JsonPart(&out->body, "fpl", BufText(&fpl));
            BufPut(&out->body, "}");
            break;
        case S_STORE:
            Copy(out->method, sizeof(out->method), "PUT");
            snprintf(path, sizeof(path), "/router/%s", ar.route);
            Url(out, baseUrl, path);
            OneLine(p, 1, &fpl);
            BufAdd(&out->body, "{\"departuretime\":%lld", PlanEtd(p));
            if (p->distanceNM > 0) BufAdd(&out->body, ",\"routedistance\":%.1f", p->distanceNM);
            if (p->extra[X_FUEL][0] != 0) BufAdd(&out->body, ",\"fuelonboard\":%.1f", atof(p->extra[X_FUEL]));
            JsonPart(&out->body, "fpl", BufText(&fpl));
            BufPut(&out->body, "}");
            break;
        case S_FILE:                /* force stays false: a flight plan with errors comes back instead of waiting for a person */
            snprintf(path, sizeof(path), "/flightplan/file/%s", ar.route);
            Url(out, baseUrl, path);
            OneLine(p, 1, &fpl);
            BufPut(&out->body, "{\"briefing\":{\"requested\":[]},\"addresses\":[],\"skipdefaultaddresses\":false,\"gfs\":false,\"force\":false");
            JsonPart(&out->body, "fpl", BufText(&fpl));
            BufPut(&out->body, "}");
            break;
        case S_ACTION:
            snprintf(path, sizeof(path), "/flightplan/file/%s%s", filing->id, (action == A_DELAY) ? "/delay" : (action == A_CANCEL) ? "/cancel" : "");
            Url(out, baseUrl, path);
            if (action == A_STATUS) { Copy(out->method, sizeof(out->method), "GET"); break; }
            BufPut(&out->headers, "Content-Type: application/x-www-form-urlencoded\r\n");
            if (action == A_DELAY) BufAdd(&out->body, "neweobt=%lld", ar.eobt);
            else { BufPut(&out->body, "reason="); BufUrl(&out->body, fpfInput); }
            break;
    }
    if ((step == S_ROUTE) || (step == S_STORE) || (step == S_FILE))
        BufPut(&out->headers, "Content-Type: application/json\r\n");
    BufFree(&fpl);
    BufFree(&url);
}

static void BuildFile(const FpfPlan* p, const FpfAccount* a, const char* baseUrl, FpfFiling* filing, FpfRequest* out)
{
    ar.bNew = 0;
    ar.route[0] = 0;
    snprintf(filing->stamp, sizeof(filing->stamp), "%lld", PlanEtd(p));
    Request(IsOperational() ? S_ROUTE : S_CHECK, -1, p, a, baseUrl, filing, out);
}

static int IsNumber(const char* id) { return IsDigits(id, 1, 18); }

static void BuildAction(int action, const FpfPlan* p, const FpfAccount* a, const char* baseUrl, FpfFiling* filing, FpfRequest* out)
{
    ar.bNew = 0;
    if (!IsNumber(filing->id)) {
        snprintf(out->error, sizeof(out->error), "autorouter gave no number for this flight plan: use its own web page");
        return;
    }
    Request(S_ACTION, action, p, a, baseUrl, filing, out);
}

static void BuildStatus(const FpfPlan* p, const FpfAccount* a, const char* baseUrl, FpfFiling* filing, FpfRequest* out)
{
    BuildAction(A_STATUS, p, a, baseUrl, filing, out);
}

/* "1430" (the day of the flight plan's time) or "2026-12-27 1430", UTC */
static void BuildDelay(const FpfPlan* p, const FpfAccount* a, const char* baseUrl, FpfFiling* filing, FpfRequest* out)
{
    long long now = NowUtc(), old = atoll(filing->stamp);
    char date[16], hhmm[8], word[24];
    const char* q = fpfInput;
    UtcText(old, date, sizeof(date), hhmm, sizeof(hhmm));
    hhmm[0] = 0;
    while (NextWord(&q, word, sizeof(word))) {
        if (strlen(word) == 10) Copy(date, sizeof(date), word);
        else Copy(hhmm, sizeof(hhmm), word);
    }
    ar.eobt = IsDigits(hhmm, 4, 4) ? ParseUtc(date, hhmm) : -1;
    if (ar.eobt < 0) snprintf(out->error, sizeof(out->error), "Write the new time as 1430 or 2026-12-27 1430 (UTC)");
    else if (ar.eobt <= old) snprintf(out->error, sizeof(out->error), "A delay is later than the time filed. For an earlier departure cancel the flight plan and file a new one");
    else if ((ar.eobt < now) || (ar.eobt - now > 120LL * 3600)) snprintf(out->error, sizeof(out->error), "The new time must be between now and 5 days from now");
    else BuildAction(A_DELAY, p, a, baseUrl, filing, out);
}

static void BuildCancel(const FpfPlan* p, const FpfAccount* a, const char* baseUrl, FpfFiling* filing, FpfRequest* out)
{
    if (fpfInput[0] == 0) snprintf(out->error, sizeof(out->error), "autorouter asks for a reason");
    else BuildAction(A_CANCEL, p, a, baseUrl, filing, out);
}

/* ---- the answers ---- */

/* {"error": "...", "code": "...", "retryable": ...}; bMayBeFiled: the request was one that changes something */
static void Refused(int httpStatus, const char* reply, int bMayBeFiled, FpfFiling* f)
{
    static const char* const notSent[] = { "EUROCONTROL_UNAVAILABLE", "AFTN_SEND_FAILED", "AFTN_GATEWAY_UNREACHABLE", "LVNL_SEND_FAILED",
        "PARSE_FAILED", "PARSE_TIMEOUT", "ROUTER_ERROR", "ROUTER_UNREACHABLE", "ROUTER_BUSY", NULL };
    char code[60] = "", text[1200] = "", other[24] = "";
    int i, bNot = 0;
    JStr(reply, "code", code, sizeof(code));
    JStr(reply, "error", text, sizeof(text));
    for (i = 0; notSent[i] != NULL; i++)
        if (strcmp(code, notSent[i]) == 0) bNot = 1;
    if ((httpStatus >= 400) && (httpStatus < 500)) f->status = FPF_REJECTED;
    else if (bNot || !bMayBeFiled) f->status = FPF_NOT_SENT;
    else f->status = FPF_UNKNOWN;           /* PERSIST_FAILED: EUROCONTROL has it, autorouter lost it; EUROCONTROL_ERROR; no code */
    if (text[0] == 0)
        snprintf(text, sizeof(text), "%s (HTTP %d)", (httpStatus == 401) || (httpStatus == 403) ? "autorouter refused the access: is the API turned on for your account?" : "autorouter gave no reason", httpStatus);
    Copy(f->text, sizeof(f->text), text);
    if ((strcmp(code, "DUPLICATE_FILING") == 0) && JStr(JGet(reply, "data"), "fplid", other, sizeof(other)))
        snprintf(f->text + strlen(f->text), sizeof(f->text) - strlen(f->text), "\nThe flight plan already there is autorouter's number %s.", other);
    if (f->status == FPF_UNKNOWN)
        snprintf(f->text + strlen(f->text), sizeof(f->text) - strlen(f->text), "\nLook at your flight plans on autorouter's web page before you file again.");
}

/* the number of the route: "LFSB-LYTV-59156af893577" as text, as a JSON string, or in an object */
static int RouteNumber(const char* reply, char* out, int size)
{
    static const char* const keys[] = { "routeid", "id", "route", NULL };
    const char* p = JSkip(reply);
    int i, n;
    out[0] = 0;
    if (*p == '"') JText(p, out, size);
    else if (*p == '{') { for (i = 0; (keys[i] != NULL) && (out[0] == 0); i++) JStr(p, keys[i], out, size); }
    else if (*p != '[') { Copy(out, size, p); Squeeze(out); }
    n = (int)strlen(out);
    for (i = 0; i < n; i++)
        if (!(((out[i] >= '0') && (out[i] <= '9')) || ((out[i] >= 'A') && (out[i] <= 'Z')) || ((out[i] >= 'a') && (out[i] <= 'z')) || (out[i] == '-') || (out[i] == '_')))
            return 0;
    return (n >= 6) && (n < size - 1);
}

static int IsTokenText(const char* s)     /* it goes into a header: no spaces, no line ends */
{
    const char* c;
    for (c = s; *c != 0; c++)
        if ((*c <= ' ') || (*c > '~')) return 0;
    return *s != 0;
}

static int Next(int action, int httpStatus, const char* reply, const FpfPlan* p, const FpfAccount* a, const char* baseUrl, FpfFiling* filing, FpfRequest* out)
{
    int bOK = (httpStatus >= 200) && (httpStatus < 300);
    if (ar.step == S_TOKEN) {
        double seconds = JNum(reply, "expires_in", 3600);
        if (!bOK || !JStr(reply, "access_token", ar.token, sizeof(ar.token)) || !IsTokenText(ar.token)) {
            char why[300] = "";
            ar.token[0] = 0;
            JStr(reply, "error_description", why, sizeof(why));
            filing->status = ((httpStatus >= 400) && (httpStatus < 500)) ? FPF_REJECTED : FPF_NOT_SENT;
            snprintf(filing->text, sizeof(filing->text), "autorouter did not let you in (HTTP %d). %s\nThe API must be turned on for your account: ask autorouter by a support ticket.", httpStatus, why);
            return -1;
        }
        Copy(ar.user, sizeof(ar.user), a->user);
        Copy(ar.base, sizeof(ar.base), baseUrl);
        ar.until = NowUtc() + (long long)((seconds > 120) ? seconds - 60 : 60);
        ar.bNew = 1;
        Request(ar.resume, action, p, a, baseUrl, filing, out);
        return 1;
    }
    if (((httpStatus == 401) || (httpStatus == 403)) && !ar.bNew) {     /* the kept token is no longer good: a new one, once */
        ar.token[0] = 0;
        Request(ar.step, action, p, a, baseUrl, filing, out);
        return 1;
    }
    if ((ar.step == S_ROUTE) || (ar.step == S_STORE)) {
        if (!bOK) { Refused(httpStatus, reply, 0, filing); return -1; }
        if ((ar.step == S_ROUTE) && !RouteNumber(reply, ar.route, sizeof(ar.route))) {
            filing->status = FPF_NOT_SENT;
            snprintf(filing->text, sizeof(filing->text), "autorouter's answer has no route number. Nothing was filed.");
            return -1;
        }
        Request((ar.step == S_ROUTE) ? S_STORE : S_FILE, action, p, a, baseUrl, filing, out);
        return 1;
    }
    return 0;
}

static void TimeText(long long t, char* out, int size)
{
    char date[16], hhmm[8];
    UtcText(t, date, sizeof(date), hhmm, sizeof(hhmm));
    snprintf(out, (size_t)size, "%s %sZ", date, hhmm);
}

static int ParseStatus(int httpStatus, const char* reply, FpfFiling* f)
{
    const char* row = (JGet(reply, "status") != NULL) ? reply : JFirst(JGet(reply, "rows"));
    char s[40] = "", t[40], note[120] = "";
    double eobt;
    if ((httpStatus != 200) || !JStr(row, "status", s, sizeof(s))) {
        if (!JStr(reply, "error", f->text, sizeof(f->text)))
            snprintf(f->text, sizeof(f->text), "HTTP %d", httpStatus);
        return 0;
    }
    f->status = FPF_ACCEPTED;
    if ((strcmp(s, "created") == 0) || (strcmp(s, "manual_correction") == 0)) f->status = FPF_MANUAL;
    else if (strcmp(s, "rejected") == 0) f->status = FPF_REJECTED;
    else if (strcmp(s, "cancelled") == 0) f->action = A_CANCEL;
    else if (strcmp(s, "suspended") == 0) snprintf(note, sizeof(note), "\nSUSPENDED: do not fly before EUROCONTROL has released it again.");
    eobt = JNum(row, "eobt", 0);
    if (eobt > 0) {
        snprintf(f->stamp, sizeof(f->stamp), "%.0f", eobt);
        TimeText((long long)eobt, t, sizeof(t));
        snprintf(f->text, sizeof(f->text), "autorouter says: %s, off-block %s.%s", s, t, note);
    }
    else
        snprintf(f->text, sizeof(f->text), "autorouter says: %s.%s", s, note);
    return 1;
}

static int ParseReply(int action, int httpStatus, const char* reply, FpfFiling* f)
{
    char t[1400];
    if (action == A_STATUS)
        return ParseStatus(httpStatus, reply, f);
    if (action >= 0) {
        if ((httpStatus == 200) && JStr(reply, "status", t, sizeof(t)) && (strcmp(t, "success") == 0)) {
            f->status = FPF_ACCEPTED;
            if (action == A_DELAY) {
                snprintf(f->stamp, sizeof(f->stamp), "%lld", ar.eobt);
                TimeText(ar.eobt, t, sizeof(t));
                snprintf(f->text, sizeof(f->text), "New off-block time: %s.", t);
            }
        }
        else if (httpStatus == 200) return 0;
        else Refused(httpStatus, reply, 1, f);
        return 1;
    }
    if (ar.step == S_CHECK) {
        if ((httpStatus != 200) || !JStr(reply, "validation", t, sizeof(t))) {
            Refused(httpStatus, reply, 0, f);
            return 1;
        }
        f->status = (strcmp(t, "NO ERRORS") == 0) ? FPF_CHECKED : FPF_FAULTS;
        Copy(f->text, sizeof(f->text), t);
        return 1;
    }
    if ((httpStatus == 200) && JStr(reply, "flightid", f->id, sizeof(f->id)) && IsNumber(f->id)) {
        f->status = JTrue(reply, "queued") ? FPF_MANUAL : FPF_ACCEPTED;
        snprintf(f->text, sizeof(f->text), "%s", JTrue(reply, "queued") ? "EUROCONTROL corrects it by hand, usually in 10 to 20 minutes. Press Ask for its state then." : "autorouter sends its messages (slots, changes) to you as set in your account.");
        return 1;
    }
    f->id[0] = 0;
    if (httpStatus == 200) {
        if (JStr(reply, "error", t, sizeof(t))) { f->status = FPF_REJECTED; Copy(f->text, sizeof(f->text), t); return 1; }
        return 0;
    }
    Refused(httpStatus, reply, 1, f);
    return 1;
}

/* ---- */

static void Check(const FpfPlan* p, FpfIssues* issues)
{
    long long etd = PlanEtd(p), now = NowUtc();
    const char* c;
    int dots = 0;
    if (p->rules[0] == 'V')
        Issue(issues, FPF_ERROR, "rules", "autorouter files through EUROCONTROL, which does not process VFR flight plans: file it with the State of departure.");
    if (etd - now > 120LL * 3600)
        Issue(issues, FPF_ERROR, "time", "EUROCONTROL takes a flight plan at most 120 hours before departure.");
    else if ((etd >= now) && (etd - now < 3 * 3600))
        Issue(issues, FPF_WARNING, "time", "Less than 3 hours before departure: file at least 3 hours ahead where flow regulations may apply (60 minutes is the usual minimum).");
    if ((strcmp(p->dep, "ZZZZ") == 0) || (strcmp(p->dest, "ZZZZ") == 0))
        Issue(issues, FPF_WARNING, "dep", "autorouter asks for an ICAO code at both ends: it may refuse ZZZZ.");
    if (p->extra[X_AIRCRAFT][0] == 0)
        Issue(issues, FPF_WARNING, "x.aircraft", "No aircraft number: autorouter calculates with its standard aircraft (P28R) and may put that aircraft's details into the flight plan. Give the number of your aircraft there.");
    else if (!IsDigits(p->extra[X_AIRCRAFT], 1, 9))
        Issue(issues, FPF_ERROR, "x.aircraft", "The aircraft's number at autorouter has digits only.");
    for (c = p->extra[X_FUEL]; *c != 0; c++) {
        if (*c == '.') dots++;
        if ((((*c < '0') || (*c > '9')) && (*c != '.')) || (dots > 1)) {
            Issue(issues, FPF_ERROR, "x.fuel", "Fuel on board: a number, as 120 or 120.5.");
            break;
        }
    }
}

static void Review(const FpfPlan* p, FpfBuf* html)
{
    (void)p;
#if !FPF_CAN_SEND
    (void)html;
    return;                 /* the engine says that this build does not send */
#else
    BufPut(html, "<h4>autorouter</h4><p>It files this message with EUROCONTROL and the other addressees, with the details of the aircraft kept in your autorouter account. "
        "Item 19 goes with the filing, not with the check.</p>");
#endif
}

static int HasNumber(const FpfPlan* p, const FpfFiling* f) { (void)p; return IsNumber(f->id); }

static void DelayDefault(const FpfPlan* p, const FpfFiling* f, char* out, int size)
{
    char date[16], hhmm[8];
    (void)p;
    UtcText(atoll(f->stamp), date, sizeof(date), hhmm, sizeof(hhmm));
    snprintf(out, (size_t)size, "%s %s", date, hhmm);
}

static void Forget(void) { Wipe((char*)&ar, sizeof(ar)); }

static const FpfAction actions[] = {
    { "status", "Ask for its state", "", HasNumber, BuildStatus, 0, 1, NULL, NULL, NULL },
    { "delay", "Delay", "Delay this flight plan at autorouter and EUROCONTROL?", HasNumber, BuildDelay, 0, 0, "New off-block time (UTC)", "2026-12-27 1430, or 1430 on the same day. At most 5 days ahead", DelayDefault },
    { "cancel", "Cancel flight plan", "Cancel this flight plan at autorouter and EUROCONTROL? The flight then needs a new one.", HasNumber, BuildCancel, 1, 0, "Reason", "e.g. Weather worse than expected", NULL },
};

static const FpfAdapter fpfAdapter = {
    .title = "File flight plan: autorouter",
    .menuLabel = "FPL autorouter",
    .version = "1.1.1",
    .service = "autorouter (Europe)",
    .color = "#e8590c",
    .intro = "",
    .route = { .transitionAltFt = 5000, .bLocalIdents = 0, .bKeepProcedures = 0 },     /* the transition altitude differs by State: a setting */
    .testUrl = AR_URL,
    .operationalUrl = AR_URL,
    .userLabel = "autorouter login (email)",
    .passwordLabel = "Password",
    .user2Label = NULL,
    .settings = "",
    .extra = extraFields,
    .extraCount = (int)(sizeof(extraFields) / sizeof(extraFields[0])),
    .Check = Check,
    .Review = Review,
    .BuildFile = BuildFile,
    .ParseReply = ParseReply,
    .actions = actions,
    .actionCount = (int)(sizeof(actions) / sizeof(actions[0])),
    .Next = Next,
    .Forget = Forget,
    .testChecks = "autorouter only asks EUROCONTROL whether the flight plan is valid. NOTHING IS FILED. To file it, set \"Send flight plans to\" to Operational in the plugin's settings.",
};

#include "../engine/fpf_engine.c"
