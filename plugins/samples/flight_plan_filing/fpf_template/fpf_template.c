/*
 * fpf_template - the template of a flight plan filing plugin. Copy this folder for a new country or service.
 *
 * It works as it is: it makes the ICAO flight plan from SkyTouch's route, checks it by the rules every State shares, and
 * posts it as JSON to an address of your own (a company's dispatch system, or tools/fpf_mock_server.py to try it).
 *
 * TO MAKE A COUNTRY'S PLUGIN
 *   1. Copy the folder to fpf_<country>, rename the .c file the same, change manifest.json (id, name, description).
 *   2. Read the service's own specification. Change the parts marked CHANGE below, in this order:
 *        texts and addresses -> extra fields -> Check -> BuildFile -> ParseReply -> actions.
 *   3. Add the name to the lists of build-windows.cmd, build-android.cmd, build-wasm.cmd and CMakeLists.txt.
 *   4. Try it on tools/fpf_mock_server.py, then on the service's TEST system. Operational only when the service agreed.
 * A service without an interface for programs: BuildFile and ParseReply NULL, Review tells the pilot where to file
 * (example: ../fpf_canada).
 */
#include "../engine/fpf_engine.h"

/* CHANGE: fields the ICAO form does not have. The value is plan->extra[i], text. Flags: FPF_AIRCRAFT / FPF_PILOT = kept for
   the next flight plan of that aircraft / pilot. No extra fields: extra NULL, extraCount 0. */
enum { X_REFERENCE };
static const FpfField extraFields[] = {
    { "x.reference", "Company reference", FPF_EXTRA(X_REFERENCE), FPF_TEXT, "", "optional: comes back with the answer", FPF_UPPER },
};

/* CHANGE: the country's own rules, on top of the shared ones of engine/fpf_plan.h CheckPlan. FPF_ERROR stops the filing,
   FPF_WARNING is shown on the review page. The 3rd argument is the field it marks. */
static void Check(const FpfPlan* p, FpfIssues* issues)
{
    long long etd = PlanEtd(p);
    if ((etd >= 0) && (etd - NowUtc() > 120LL * 3600))
        Issue(issues, FPF_ERROR, "time", "A flight plan can be filed at most 120 hours before departure.");
}

/* CHANGE: more on the review page (HTML), or NULL */
static void Review(const FpfPlan* p, FpfBuf* html)
{
    (void)p;
    BufPut(html, "<small>The template plugin: it sends to an address of your own, not to an air traffic service.</small>");
}

static void Pair(FpfBuf* b, const char* key, const char* value)
{
    BufAdd(b, "%s\"%s\":\"", (b->n > 1) ? "," : "", key);
    BufJson(b, value);
    BufPut(b, "\"");
}

static void Header(const FpfAccount* a, FpfRequest* out)
{
    FpfBuf pair = { 0 };
    BufPut(&out->headers, "Content-Type: application/json\r\nAccept: application/json\r\nAuthorization: Basic ");
    BufAdd(&pair, "%s:%s", a->user, a->password);
    BufBase64(&out->headers, BufText(&pair));
    BufPut(&out->headers, "\r\n");
    if (pair.p != NULL) Wipe(pair.p, pair.cap);
    BufFree(&pair);
}

/* CHANGE: the service's request. The fields are text and already checked. */
static void BuildFile(const FpfPlan* p, const FpfAccount* a, const char* baseUrl, FpfFiling* filing, FpfRequest* out)
{
    FpfBuf t = { 0 };
    (void)filing;
    snprintf(out->url, sizeof(out->url), "%s/flightplans", baseUrl);
    Header(a, out);
    BufPut(&out->body, "{");
    Pair(&out->body, "reference", p->extra[X_REFERENCE]);
    FplMessage(p, &t);
    Pair(&out->body, "fpl", BufText(&t));
    BufClear(&t);
    Item19Write(p, &t);
    Pair(&out->body, "supplementary", BufText(&t));
    BufPut(&out->body, "}");
    BufFree(&t);
}

/* CHANGE: the service's answer. Return 0 for what you do not understand: the pilot is then told that the flight plan MAY be
   filed, which is the safe thing to say. Never answer FPF_ACCEPTED without a clear yes of the service. */
static int ParseReply(int action, int httpStatus, const char* reply, FpfFiling* filing)
{
    (void)action;
    if ((httpStatus / 100 != 2) || (JGet(reply, "accepted") == NULL))
        return 0;
    filing->status = JTrue(reply, "accepted") ? FPF_ACCEPTED : FPF_REJECTED;
    JStr(reply, "message", filing->text, sizeof(filing->text));
    if (filing->status == FPF_ACCEPTED)
        JStr(reply, "id", filing->id, sizeof(filing->id));
    return 1;
}

/* CHANGE: what can be done with a filed flight plan, or none (actions NULL, actionCount 0) */
static void BuildCancel(const FpfPlan* p, const FpfAccount* a, const char* baseUrl, FpfFiling* filing, FpfRequest* out)
{
    FpfBuf id = { 0 };
    (void)p;
    BufUrl(&id, filing->id);
    snprintf(out->url, sizeof(out->url), "%s/flightplans/%s/cancel", baseUrl, BufText(&id));
    BufFree(&id);
    Header(a, out);
    BufPut(&out->body, "{}");
}

static const FpfAction actions[] = {
    { "cancel", "Cancel flight plan", "Cancel this flight plan at the service?", NULL, BuildCancel, 1 },
};

/* CHANGE: the plugin */
static const FpfAdapter fpfAdapter = {
    .title = "File flight plan (template)",
    .menuLabel = "File FPL",
    .version = "1.0.1",
    .service = "Your own service",
    .color = "#90a4ae",
    .intro = "",
    .route = {
        .transitionAltFt = 18000,       /* above it the level is F..., at or below it A... */
        .bLocalIdents = 0,              /* 1: aerodromes without an ICAO code by their own ident ("06N"), not ZZZZ */
        .bKeepProcedures = 0,           /* 1: SID / STAR names are filed in the route */
    },
    .testUrl = "http://127.0.0.1:8099/template",
    .operationalUrl = "",
    .userLabel = "User",                /* NULL: no account */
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
};

#include "../engine/fpf_engine.c"
