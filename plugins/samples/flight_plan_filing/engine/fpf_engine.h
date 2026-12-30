/*
 * fpf_engine.h - the flight plan filing engine: what a country's plugin gives it.
 *
 * A country's plugin is ONE FpfAdapter (texts, addresses, extra fields and a few functions) between two includes:
 *
 *     #include "../engine/fpf_engine.h"
 *     ... your Check / BuildFile / ParseReply ...
 *     static const FpfAdapter fpfAdapter = { ... };
 *     #include "../engine/fpf_engine.c"
 *
 * The engine does the rest: the route from SkyTouch, the form, the checks every State shares, the review page, the
 * confirmation, the sending in the background, the answer, the record of what was filed. Start from ../fpf_template.
 */
#ifndef FPF_ENGINE_H
#define FPF_ENGINE_H

#ifdef _WIN32
  #ifndef _CRT_SECURE_NO_WARNINGS
  #define _CRT_SECURE_NO_WARNINGS
  #endif
  #define WIN32_LEAN_AND_MEAN
#endif
#include "fpf_plan.h"
#include "fpf_send.h"
#include "skytouch_plugin.h"

/* ---- the form's fields ---- */

enum { FPF_TEXT, FPF_AREA, FPF_SELECT, FPF_CHECKS };
enum {
    FPF_UPPER    = 1,       /* the text is made upper case */
    FPF_AIRCRAFT = 2,       /* remembered for the aircraft (its tail) */
    FPF_PILOT    = 4,       /* remembered for the pilot (every aircraft) */
    FPF_WIDE     = 8,       /* a whole row */
    FPF_LINES    = 16       /* FPF_AREA: its line ends are kept, and more rows shown */
};

typedef struct FpfField {
    const char* name;       /* the input's name, [a-z0-9]; an issue names it */
    const char* label;
    int offset, size;       /* in FpfPlan */
    int kind;
    const char* options;    /* FPF_SELECT / FPF_CHECKS: "I=IFR|V=VFR"; a select's "=" option is "not chosen" */
    const char* help;       /* "" = none */
    int flags;
} FpfField;

#define FPF_PLAN(member)  (int)offsetof(FpfPlan, member), (int)sizeof(((FpfPlan*)0)->member)
#define FPF_EXTRA(i)      (int)(offsetof(FpfPlan, extra) + (size_t)(i) * FPF_EXTRA_SIZE), FPF_EXTRA_SIZE

/* ---- what is sent, what comes back ---- */

typedef struct FpfAccount {     /* typed in the Account dialog, kept encrypted (Windows) */
    char user[120], password[200], user2[120];
} FpfAccount;

enum { FPF_NOTHING = 0,         /* no flight plan was sent yet */
       FPF_ACCEPTED,            /* the service took it */
       FPF_REJECTED,            /* it did not: nothing is filed */
       FPF_MANUAL,              /* it is with a person at the service: wait for the answer */
       FPF_NOT_SENT,            /* the request did not leave */
       FPF_UNKNOWN,             /* no clear answer: it MAY be filed */
       FPF_CHECKED,             /* the service checked it and found nothing wrong: NOT filed (bTestChecks) */
       FPF_FAULTS };            /* the service checked it and found something wrong: NOT filed */

typedef struct FpfFiling {      /* the last flight plan sent, kept over restarts */
    int status;
    char key[80];               /* acid, date, time, dep, dest: the same flight */
    char title[120];            /* "N123AB KJFK - KBOS, 2026-12-26 1400Z" */
    char environment[16];       /* "Test" / "Operational" */
    char when[24];              /* sent at (UTC) */
    char id[100];               /* the service's (or your own) number of it */
    char stamp[60];             /* its version */
    char text[1500];            /* what the service said */
    int action;                 /* of the actions, the last one done and answered; -1 = none */
} FpfFiling;

/* something to do with an accepted flight plan: cancel, activate, close */
typedef struct FpfAction {
    const char* name;           /* [a-z] */
    const char* label;
    const char* question;       /* asked first */
    int (*Offered)(const FpfPlan* plan, const FpfFiling* filing);      /* NULL = always */
    void (*Build)(const FpfPlan* plan, const FpfAccount* account, const char* baseUrl, FpfFiling* filing, FpfRequest* out);
    int bEnds;                  /* accepted: the flight plan is no longer filed (cancelled, closed) */
    int bAsks;                  /* it changes nothing, so it is done at once: ParseReply sets the flight plan's status and text */
    const char* input;          /* something to type before it is done, its label; NULL = nothing. Build reads fpfInput */
    const char* inputHelp;
    void (*InputDefault)(const FpfPlan* plan, const FpfFiling* filing, char* out, int size);       /* NULL = empty */
} FpfAction;

typedef struct FpfAdapter {
    /* texts */
    const char* title;          /* "File flight plan: FAA" */
    const char* menuLabel;      /* the side menu's group, at most 24 characters */
    const char* version;
    const char* service;        /* who gets it: "Leidos Flight Service (FAA)" */
    const char* color;          /* "#rrggbb" */
    const char* intro;          /* HTML over the form; "" = none */

    FpfRouteRules route;
    /* sending: BuildFile NULL = the plugin only prepares the flight plan */
    const char* testUrl;        /* "" = the pilot / your company sets it in the plugin's settings */
    const char* operationalUrl;
    const char* userLabel;      /* the Account dialog; NULL = the service has no account */
    const char* passwordLabel;
    const char* user2Label;     /* NULL = no second name */
    const char* settings;       /* JSON of more settings for the sending, each followed by a comma; "" = none */

    const FpfField* extra;      /* the country's own fields (plan.extra) */
    int extraCount;

    /* rules on top of the shared ones; NULL = none */
    void (*Check)(const FpfPlan* plan, FpfIssues* issues);
    /* more on the review page, HTML: where to file it by hand, what the pilot has to do next; NULL = none */
    void (*Review)(const FpfPlan* plan, FpfBuf* html);
    /* the request: url (from baseUrl), headers, body; filing->id for a number you make yourself. Can not: out->error */
    void (*BuildFile)(const FpfPlan* plan, const FpfAccount* account, const char* baseUrl, FpfFiling* filing, FpfRequest* out);
    /* the answer: action -1 = to the filing, else to actions[action]. Sets filing->status, text, id, stamp and returns 1;
       0 = not understood (the engine then says "may be filed") */
    int (*ParseReply)(int action, int httpStatus, const char* reply, FpfFiling* filing);
    const FpfAction* actions;
    int actionCount;

    /* ---- the rest may stay 0 ---- */

    /* fields from SkyTouch's route (getRoute's JSON) after the engine filled in the shared ones */
    void (*FromRoute)(const char* route, FpfPlan* plan, FpfBuf* notes);
    /* 0 = the review page does not show the ICAO message (Review writes what is filed instead) */
    int (*ShowsFpl)(const FpfPlan* plan);
    /* a service that takes several requests. After each answer: 1 = send `out` next, 0 = that was the last one (ParseReply
       reads it), -1 = it ends here and filing->status / text are set. Requests before the one that files: out->bPrepares */
    int (*Next)(int action, int httpStatus, const char* reply, const FpfPlan* plan, const FpfAccount* account, const char* baseUrl, FpfFiling* filing, FpfRequest* out);
    /* the account changed or the plugin closes: forget what was made from it (a sign-in token) */
    void (*Forget)(void);
    /* Test = the service only CHECKS the flight plan (it has no test system); what the review page says about it */
    const char* testChecks;
} FpfAdapter;

/* ---- the engine's services for an adapter ---- */

static const SkyHost* fpfHost = NULL;
static char fpfInput[120];      /* what the pilot typed for an action with an input */

static int IsOperational(void);
static void CopyBox(FpfBuf* out, const char* text, int rows);      /* for Review: a read-only text with a Copy button */

/* a setting of the plugin as text; def when the pilot never set it (or emptied it) */
static void Setting(const char* key, const char* def, char* out, int size)
{
    const char* v = ((fpfHost != NULL) && (fpfHost->GetSetting != NULL)) ? fpfHost->GetSetting(fpfHost, key) : NULL;
    Copy(out, size, ((v != NULL) && (v[0] != 0)) ? v : def);
    Squeeze(out);
}

/* letters, digits and spaces (and the characters of `more`) of s, the others as a space */
static void CleanText(const char* s, const char* more, char* out, int size)
{
    int n = 0;
    for (; (*s != 0) && (n < size - 1); s++)
        out[n++] = (((unsigned char)*s < 0x80) && (isalnum((unsigned char)*s) || (strchr(more, *s) != NULL))) ? *s : ' ';
    out[n] = 0;
    Squeeze(out);
}

#endif
