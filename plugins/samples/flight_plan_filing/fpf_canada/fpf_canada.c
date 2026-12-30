/*
 * fpf_canada - prepares flight plans and flight itineraries for Canada. IT DOES NOT SEND THEM.
 *
 * NAV CANADA takes flight plans on its web page, Collaborative Flight Planning Services (https://plan.navcanada.ca), and by
 * phone from a flight information centre (1-866-WX-BRIEF). In December 2026 it publishes no interface for programs. Some
 * flight bag companies do file with it from their apps, so there is one by agreement: ask NAV CANADA (service@navcanada.ca).
 * The web page's terms keep an account to its owner: a plugin must not log in there or fill the page in for the pilot.
 *
 * So BuildFile is NULL: the plugin makes and checks the flight plan with Canada's own items and the pilot copies it. This is
 * also the example of a service without an interface. With an agreement: write BuildFile / ParseReply (../fpf_template).
 *
 * Canada's own items (Transport Canada AIM, RAC 3): the time search and rescue starts, who gets the arrival report, whom to
 * call, the pilot's licence, the ELT type. By the regulations (CAR 602.77) an arrival report is due at the search and rescue
 * time given, else within 1 hour (flight plan) or 24 hours (flight itinerary) after the last reported arrival time.
 */
#include "../engine/fpf_engine.h"

enum { X_KIND, X_SAR, X_ARRIVAL, X_NOTIFY, X_LICENCE, X_ELT, X_GEAR };
static const FpfField extraFields[] = {
    { "x.kind", "This is a", FPF_EXTRA(X_KIND), FPF_SELECT, "=Flight plan|I=Flight itinerary (VFR)", "", 0 },
    { "x.sar", "Search and rescue starts", FPF_EXTRA(X_SAR), FPF_TEXT, "", "UTC, YYYY-MM-DD HHMM; empty: 1 hour after arrival, itinerary 24 hours", 0 },
    { "x.arrival", "Arrival report goes to", FPF_EXTRA(X_ARRIVAL), FPF_TEXT, "", "the tower, FSS or FIC; an itinerary: the responsible person", FPF_UPPER },
    { "x.notify", "Notify if overdue: name and phone", FPF_EXTRA(X_NOTIFY), FPF_TEXT, "", "person or company", FPF_UPPER | FPF_PILOT },
    { "x.licence", "Pilot licence number", FPF_EXTRA(X_LICENCE), FPF_TEXT, "", "Canadian pilots", FPF_UPPER | FPF_PILOT },
    { "x.elt", "ELT type", FPF_EXTRA(X_ELT), FPF_TEXT, "", "AF, AP, P, S ...", FPF_UPPER | FPF_AIRCRAFT },
    { "x.gear", "Undercarriage", FPF_EXTRA(X_GEAR), FPF_SELECT, "=Wheels|S=Skis|WS=Wheels and skis|F=Floats|A=Amphibian", "", FPF_AIRCRAFT },
};

static void Check(const FpfPlan* p, FpfIssues* issues)
{
    long long etd = PlanEtd(p), now = NowUtc(), sar = -1;
    int bItinerary = (p->extra[X_KIND][0] == 'I'), eet = Minutes(p->eet);
    const char* s = p->extra[X_SAR];
    if (bItinerary && (p->rules[0] != 'V'))
        Issue(issues, FPF_ERROR, "x.kind", "A flight itinerary is for VFR here: an IFR flight files a flight plan.");
    if (etd - now > 22LL * 3600)
        Issue(issues, FPF_WARNING, "time", "More than 22 hours before departure: NAV CANADA may not take it yet.");
    if (s[0] != 0) {
        if ((strlen(s) == 15) && (s[10] == ' ')) {
            char date[12];
            snprintf(date, sizeof(date), "%.10s", s);
            sar = ParseUtc(date, s + 11);
        }
        if (sar < 0)
            Issue(issues, FPF_ERROR, "x.sar", "Search and rescue time: YYYY-MM-DD HHMM, UTC.");
        else if ((etd >= 0) && (eet > 0) && (sar < etd + eet * 60LL))
            Issue(issues, FPF_ERROR, "x.sar", "The search and rescue time is before the arrival.");
        else if ((etd >= 0) && (eet > 0) && (sar > etd + eet * 60LL + 24 * 3600))
            Issue(issues, FPF_WARNING, "x.sar", "The search and rescue time is more than 24 hours after the arrival.");
    }
    if (p->extra[X_ARRIVAL][0] == 0)
        Issue(issues, bItinerary ? FPF_ERROR : FPF_WARNING, "x.arrival", bItinerary ? "A flight itinerary needs the responsible person who gets your arrival report." : "Nobody is named for the arrival report.");
    if (p->extra[X_NOTIFY][0] == 0)
        Issue(issues, FPF_WARNING, "x.notify", "Nobody is named to be notified if you are overdue.");
    if ((strchr(p->radio, 'E') != NULL) && (p->extra[X_ELT][0] == 0))
        Issue(issues, FPF_WARNING, "x.elt", "The ELT's type is missing.");
}

static void Row(FpfBuf* html, const char* label, const char* value)
{
    BufAdd(html, "<tr><td style=\"padding:2px 12px 2px 0;opacity:.8\">%s</td><td><b>", label);
    BufXml(html, (value[0] != 0) ? value : "-");
    BufPut(html, "</b></td></tr>");
}

static void Review(const FpfPlan* p, FpfBuf* html)
{
    const char* g = p->extra[X_GEAR];
    BufPut(html, "<h4>Canada</h4><table>");
    Row(html, "Kind", (p->extra[X_KIND][0] == 'I') ? "Flight itinerary" : "Flight plan");
    Row(html, "Search and rescue (UTC)", (p->extra[X_SAR][0] != 0) ? p->extra[X_SAR] : (p->extra[X_KIND][0] == 'I') ? "24 hours after the last reported arrival time" : "1 hour after the last reported arrival time");
    Row(html, "Arrival report", p->extra[X_ARRIVAL]);
    Row(html, "Notify if overdue", p->extra[X_NOTIFY]);
    Row(html, "Pilot licence", p->extra[X_LICENCE]);
    Row(html, "ELT type", p->extra[X_ELT]);
    Row(html, "Undercarriage", (strcmp(g, "S") == 0) ? "Skis" : (strcmp(g, "WS") == 0) ? "Wheels and skis" : (strcmp(g, "F") == 0) ? "Floats" : (strcmp(g, "A") == 0) ? "Amphibian" : "Wheels");
    BufPut(html, "</table><h4>File it with NAV CANADA</h4><p>On <b>plan.navcanada.ca</b> (Collaborative Flight Planning Services) with your own account, or by phone with a flight information centre: "
        "<b>1-866-WX-BRIEF</b> (1-866-992-7433).");
    BufPut(html, (p->extra[X_KIND][0] == 'I') ? " A flight itinerary can also be left with a responsible person.</p>" : "</p>");
    if (p->rules[0] == 'V')
        BufPut(html, "<div class=\"box warn\">Close it after landing: search and rescue starts at the time above when no arrival report came.</div>");
}

static const FpfAdapter fpfAdapter = {
    .title = "Prepare flight plan: Canada",
    .menuLabel = "FPL Canada",
    .version = "1.0.1",
    .service = "NAV CANADA",
    .color = "#e53935",
    .intro = "",
    .route = { .transitionAltFt = 17500, .bLocalIdents = 1, .bKeepProcedures = 1 },    /* flight levels from FL180; aerodromes such as CNC3 */
    .testUrl = "",
    .operationalUrl = "",
    .userLabel = NULL,
    .passwordLabel = NULL,
    .user2Label = NULL,
    .settings = "",
    .extra = extraFields,
    .extraCount = (int)(sizeof(extraFields) / sizeof(extraFields[0])),
    .Check = Check,
    .Review = Review,
    .BuildFile = NULL,              /* no interface for programs: the pilot files it */
    .ParseReply = NULL,
    .actions = NULL,
    .actionCount = 0,
};

#include "../engine/fpf_engine.c"
