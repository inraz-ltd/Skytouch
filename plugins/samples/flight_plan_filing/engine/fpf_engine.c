/*
 * fpf_engine.c - the flight plan filing engine: the SkyTouch plugin functions around one FpfAdapter (fpf_engine.h).
 * #included by a country's plugin after its fpfAdapter; not compiled alone.
 *
 * Side menu: a group (adapter menuLabel) with
 *   New         the current route and SkyTouch's flight plan form (getRoute) -> the form -> Check -> the review page (the FPL message) -> Send or Copy
 *   Last filed  what the service answered, and what can be done with it (cancel, activate, close)
 *   Account     the service's account (adapters with one, builds that send)
 *
 * Nothing is sent without the pilot: every sending is a press on the review page. "Test" is the environment until the
 * pilot chooses "Operational" in the settings, and an operational flight plan needs a tick besides the press.
 */

enum { VALUE_JSON_MAX = 100000 };

static FpfPlan plan;
static int bPlan = 0;                       /* a form was opened: plan is what it held */
static int bFromForm = 0;                   /* SkyTouch gave its flight plan form too (not an app version of before) */
static char tail[24];                       /* the aircraft its fields are remembered for */
static FpfBuf notes;                        /* about the route, shown over the form */
static FpfPlan sky;                         /* what SkyTouch gave for the plan's fields ("" = nothing) */
static FpfPlan skyKept;                     /* and for the aircraft's fields when they were kept the last time */
static FpfFiling filing;                    /* the last one sent */
static FpfPlan filed;                       /* its flight plan (for the actions after a restart: only the kept part) */
static FpfAccount account;
static int sending = -2;                    /* -2 nothing, -1 a flight plan, else an action */
static int bPreparing = 0;                  /* the request on its way files nothing (FpfRequest.bPrepares) */
static int bChecking = 0;                   /* the service only checks it (adapter testChecks): the record of the last one FILED stays */
static FpfFiling checkResult, keptFiling;
static FpfPlan keptFiled;
static FpfBuf html, answer, pollAnswer;
static char setupJson[6000], setupUIJson[1500], statusText[260];

static const FpfField planFields[] = {
    { "acid", "Aircraft identification", FPF_PLAN(acid), FPF_TEXT, "", "Item 7: the registration without hyphen, or the callsign", FPF_UPPER },
    { "rules", "Flight rules", FPF_PLAN(rules), FPF_SELECT, "I=IFR|V=VFR|Y=IFR, then VFR|Z=VFR, then IFR", "", 0 },
    { "type", "Type of flight", FPF_PLAN(type), FPF_SELECT, "G=General aviation|S=Scheduled|N=Non-scheduled|M=Military|X=Other", "", FPF_AIRCRAFT },
    { "number", "Number of aircraft", FPF_PLAN(number), FPF_TEXT, "", "", 0 },
    { "aircraft", "Aircraft type", FPF_PLAN(aircraft), FPF_TEXT, "", "ICAO designator: C172, B738", FPF_UPPER | FPF_AIRCRAFT },
    { "wake", "Wake turbulence", FPF_PLAN(wake), FPF_SELECT, "=Choose|L=Light|M=Medium|H=Heavy|J=Super", "", FPF_AIRCRAFT },
    { "equipment", "Equipment (10a)", FPF_PLAN(equipment), FPF_TEXT, "", "S standard, G GNSS, D DME, F ADF, R PBN ...", FPF_UPPER | FPF_AIRCRAFT },
    { "surveillance", "Surveillance (10b)", FPF_PLAN(surveillance), FPF_TEXT, "", "C mode C, S / E / L mode S, B1 / B2 ADS-B ...", FPF_UPPER | FPF_AIRCRAFT },
    { "dep", "Departure", FPF_PLAN(dep), FPF_TEXT, "", "", FPF_UPPER },
    { "date", "Date (UTC)", FPF_PLAN(date), FPF_TEXT, "", "YYYY-MM-DD", 0 },
    { "time", "Off-block time (UTC)", FPF_PLAN(time), FPF_TEXT, "", "HHMM", 0 },
    { "speed", "Cruising speed", FPF_PLAN(speed), FPF_TEXT, "", "N0120 = 120 kt TAS", FPF_UPPER },
    { "level", "Level", FPF_PLAN(level), FPF_TEXT, "", "A045, F120 or VFR", FPF_UPPER },
    { "route", "Route", FPF_PLAN(route), FPF_AREA, "", "DCT between points that no airway joins", FPF_UPPER | FPF_WIDE },
    { "dest", "Destination", FPF_PLAN(dest), FPF_TEXT, "", "", FPF_UPPER },
    { "eet", "Total elapsed time", FPF_PLAN(eet), FPF_TEXT, "", "HHMM", 0 },
    { "alt1", "Alternate", FPF_PLAN(alt1), FPF_TEXT, "", "", FPF_UPPER },
    { "alt2", "2nd alternate", FPF_PLAN(alt2), FPF_TEXT, "", "", FPF_UPPER },
    { "pbn", "PBN/", FPF_PLAN(pbn), FPF_TEXT, "", "with R in 10a: B2C2D2S1", FPF_UPPER | FPF_AIRCRAFT },
    { "reg", "REG/", FPF_PLAN(reg), FPF_TEXT, "", "the registration", FPF_UPPER | FPF_AIRCRAFT },
    { "other", "Other information (item 18)", FPF_PLAN(other), FPF_AREA, "", "Subfields: OPR/ ... RMK/ ... (the date is added)", FPF_UPPER | FPF_WIDE },
    { "endurance", "Fuel endurance", FPF_PLAN(endurance), FPF_TEXT, "", "HHMM", 0 },
    { "pob", "Persons on board", FPF_PLAN(pob), FPF_TEXT, "", "or TBN", FPF_UPPER },
    { "pilot", "Pilot in command", FPF_PLAN(pilot), FPF_TEXT, "", "", FPF_UPPER | FPF_PILOT },
    { "phone", "Phone", FPF_PLAN(phone), FPF_TEXT, "", "with the country code", FPF_PILOT },
    { "color", "Aircraft colour and markings", FPF_PLAN(color), FPF_TEXT, "", "", FPF_UPPER | FPF_AIRCRAFT | FPF_WIDE },
    { "radio", "Emergency radio", FPF_PLAN(radio), FPF_CHECKS, "U=UHF|V=VHF|E=ELT", "", FPF_AIRCRAFT },
    { "survival", "Survival equipment", FPF_PLAN(survival), FPF_CHECKS, "P=Polar|D=Desert|M=Maritime|J=Jungle", "", FPF_AIRCRAFT },
    { "jackets", "Life jackets", FPF_PLAN(jackets), FPF_CHECKS, "L=Light|F=Fluorescein|U=UHF|V=VHF", "", FPF_AIRCRAFT },
    { "dinghies", "Dinghies", FPF_PLAN(dinghies), FPF_TEXT, "", "number", FPF_AIRCRAFT },
    { "dinghycapacity", "Their total capacity", FPF_PLAN(dinghyCapacity), FPF_TEXT, "", "persons", FPF_AIRCRAFT },
    { "dinghycolor", "Their colour", FPF_PLAN(dinghyColor), FPF_TEXT, "", "", FPF_UPPER | FPF_AIRCRAFT },
    { "dinghycover", "Dinghies are", FPF_PLAN(dinghyCover), FPF_CHECKS, "C=covered", "", FPF_AIRCRAFT },
    { "remarks", "Remarks (item 19)", FPF_PLAN(remarks), FPF_TEXT, "", "other survival equipment", FPF_UPPER | FPF_WIDE },
};
#define PLAN_FIELDS (int)(sizeof(planFields) / sizeof(planFields[0]))
#define FIELD_COUNT (PLAN_FIELDS + fpfAdapter.extraCount)

static char skyKnown[PLAN_FIELDS];          /* skyKept has this field */

static const FpfField* Field(int i) { return (i < PLAN_FIELDS) ? &planFields[i] : &fpfAdapter.extra[i - PLAN_FIELDS]; }
static char* Value(FpfPlan* p, const FpfField* f) { return (char*)p + f->offset; }

static int IsOperational(void)
{
    char e[24];
    Setting("environment", "Test", e, sizeof(e));
    return strcmp(e, "Operational") == 0;
}

static int CanSend(void) { return FPF_CAN_SEND && (fpfAdapter.BuildFile != NULL); }

static int OnlyChecks(void) { return (fpfAdapter.testChecks != NULL) && !IsOperational(); }

static void BaseUrl(char* out, int size)
{
    int n;
    if (IsOperational()) Setting("operationalUrl", fpfAdapter.operationalUrl, out, size);
    else Setting("testUrl", fpfAdapter.testUrl, out, size);
    for (n = (int)strlen(out); (n > 0) && (out[n - 1] == '/'); n--)
        out[n - 1] = 0;
}

/* ---- kept in the plugin's folder: the aircraft's and the pilot's fields, the last filing, the account ---- */

static void LineWrite(FILE* f, const char* key, const char* value)      /* key=value, line ends escaped */
{
    fprintf(f, "%s=", key);
    for (; *value != 0; value++) {
        if (*value == '\n') fputs("\\n", f);
        else if (*value == '\\') fputs("\\\\", f);
        else if (*value != '\r') fputc(*value, f);
    }
    fputc('\n', f);
}

static int LineRead(FILE* f, char* key, int keySize, char* value, int valueSize)
{
    char line[4200];
    char* eq;
    char* o;
    const char* s;
    if (fgets(line, sizeof(line), f) == NULL)
        return 0;
    line[strcspn(line, "\r\n")] = 0;
    key[0] = value[0] = 0;
    eq = strchr(line, '=');
    if (eq == NULL)
        return 1;
    *eq = 0;
    Copy(key, keySize, line);
    for (s = o = eq + 1; *s != 0; s++) {
        if ((*s == '\\') && (s[1] != 0)) { s++; *o++ = (*s == 'n') ? '\n' : *s; }
        else *o++ = *s;
    }
    *o = 0;
    Copy(value, valueSize, eq + 1);
    return 1;
}

static void ProfileName(int flag, char* out, int size)
{
    if (flag == FPF_PILOT) Copy(out, size, "pilot.txt");
    else snprintf(out, (size_t)size, "aircraft-%s.txt", tail);          /* tail: letters and digits only */
}

static void ProfileLoad(int flag)
{
    char name[64], key[40], value[2100];
    FILE* f;
    int i;
    ProfileName(flag, name, sizeof(name));
    if (((flag == FPF_AIRCRAFT) && (tail[0] == 0)) || ((f = OpenKept(fpfHost->dataFolder, name, "rb")) == NULL))
        return;
    while (LineRead(f, key, sizeof(key), value, sizeof(value)))
        for (i = 0; i < FIELD_COUNT; i++) {
            if ((Field(i)->flags & flag) == 0)
                continue;
            if (strcmp(Field(i)->name, key) == 0)
                Copy(Value(&plan, Field(i)), Field(i)->size, value);
            else if ((i < PLAN_FIELDS) && (strncmp(key, "sky.", 4) == 0) && (strcmp(Field(i)->name, key + 4) == 0)) {
                Copy(Value(&skyKept, Field(i)), Field(i)->size, value);
                skyKnown[i] = 1;
            }
        }
    fclose(f);
}

static void ProfileSave(int flag)
{
    char name[64];
    FILE* f;
    int i;
    ProfileName(flag, name, sizeof(name));
    if (((flag == FPF_AIRCRAFT) && (tail[0] == 0)) || ((f = OpenKept(fpfHost->dataFolder, name, "wb")) == NULL))
        return;
    for (i = 0; i < FIELD_COUNT; i++) {
        if ((Field(i)->flags & flag) == 0)
            continue;
        LineWrite(f, Field(i)->name, Value(&plan, Field(i)));
        if ((flag == FPF_AIRCRAFT) && (i < PLAN_FIELDS)) {
            const char* v = Value(&sky, Field(i));
            char name2[40];
            if ((v[0] == 0) && skyKnown[i]) v = Value(&skyKept, Field(i));
            snprintf(name2, sizeof(name2), "sky.%s", Field(i)->name);
            if (v[0] != 0) LineWrite(f, name2, v);
        }
    }
    fclose(f);
}

static void FilingSave(void)
{
    char t[16];
    FILE* f = OpenKept(fpfHost->dataFolder, "last-filed.txt", "wb");
    if (f == NULL)
        return;
    snprintf(t, sizeof(t), "%d", filing.status); LineWrite(f, "status", t);
    snprintf(t, sizeof(t), "%d", filing.action); LineWrite(f, "action", t);
    LineWrite(f, "key", filing.key);
    LineWrite(f, "title", filing.title);
    LineWrite(f, "environment", filing.environment);
    LineWrite(f, "when", filing.when);
    LineWrite(f, "id", filing.id);
    LineWrite(f, "stamp", filing.stamp);
    LineWrite(f, "text", filing.text);
    /* what an action (cancel ...) may need of the flight plan; not the pilot, the phone, the persons */
    LineWrite(f, "acid", filed.acid); LineWrite(f, "rules", filed.rules); LineWrite(f, "type", filed.type);
    LineWrite(f, "dep", filed.dep); LineWrite(f, "dest", filed.dest); LineWrite(f, "date", filed.date);
    LineWrite(f, "time", filed.time); LineWrite(f, "eet", filed.eet);
    fclose(f);
}

static void FilingLoad(void)
{
    char key[40], value[2100];
    FILE* f = OpenKept(fpfHost->dataFolder, "last-filed.txt", "rb");
    memset(&filing, 0, sizeof(filing));
    memset(&filed, 0, sizeof(filed));
    filing.action = -1;
    if (f == NULL)
        return;
    while (LineRead(f, key, sizeof(key), value, sizeof(value))) {
        int i;
        if (strcmp(key, "status") == 0) filing.status = atoi(value);
        else if (strcmp(key, "action") == 0) filing.action = atoi(value);
        else if (strcmp(key, "key") == 0) Copy(filing.key, sizeof(filing.key), value);
        else if (strcmp(key, "title") == 0) Copy(filing.title, sizeof(filing.title), value);
        else if (strcmp(key, "environment") == 0) Copy(filing.environment, sizeof(filing.environment), value);
        else if (strcmp(key, "when") == 0) Copy(filing.when, sizeof(filing.when), value);
        else if (strcmp(key, "id") == 0) Copy(filing.id, sizeof(filing.id), value);
        else if (strcmp(key, "stamp") == 0) Copy(filing.stamp, sizeof(filing.stamp), value);
        else if (strcmp(key, "text") == 0) Copy(filing.text, sizeof(filing.text), value);
        else for (i = 0; i < PLAN_FIELDS; i++)
            if (strcmp(planFields[i].name, key) == 0)
                Copy(Value(&filed, &planFields[i]), planFields[i].size, value);
    }
    fclose(f);
    if (filing.action >= fpfAdapter.actionCount)
        filing.action = -1;
}

static void AccountLoad(void)
{
    char text[600];
    char* a;
    char* b;
    FILE* f;
    memset(&account, 0, sizeof(account));
    if ((fpfAdapter.userLabel == NULL) || ((f = OpenKept(fpfHost->dataFolder, "account.bin", "rb")) == NULL))
        return;
    if (SecretRead(f, text, sizeof(text)) && ((a = strchr(text, '\n')) != NULL) && ((b = strchr(a + 1, '\n')) != NULL)) {
        *a = *b = 0;
        Copy(account.user, sizeof(account.user), text);
        Copy(account.password, sizeof(account.password), a + 1);
        Copy(account.user2, sizeof(account.user2), b + 1);
    }
    Wipe(text, sizeof(text));
    fclose(f);
}

static int AccountSave(void)
{
    char text[600];
    int bOK;
    FILE* f;
    if ((account.user[0] == 0) && (account.password[0] == 0) && (account.user2[0] == 0)) {
        DeleteKept(fpfHost->dataFolder, "account.bin");
        return 1;
    }
    if ((f = OpenKept(fpfHost->dataFolder, "account.bin", "wb")) == NULL)
        return 0;
    snprintf(text, sizeof(text), "%s\n%s\n%s", account.user, account.password, account.user2);
    bOK = SecretWrite(f, text);
    Wipe(text, sizeof(text));
    return (fclose(f) == 0) && bOK;
}

/* ---- pages (the HTML of one dialog, replaced in place) ---- */

/* the style's onload: each page opens at its top (the dialog keeps the place it was scrolled to) */
#define STYLE "<style onload=\"this.parentNode.scrollTop=0\">.fpf{font-size:14px;line-height:1.4}.fpf .g{display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:8px 12px}" \
    ".fpf .w{grid-column:1/-1}.fpf label{display:block}.fpf label>span{display:block;font-size:12px;opacity:.8}.fpf input:not([type=checkbox]),.fpf select,.fpf textarea{width:100%;box-sizing:border-box;min-height:34px}" \
    ".fpf textarea{font-family:Consolas,monospace;resize:vertical}.fpf small{display:block;font-size:11px;opacity:.7}.fpf h4{margin:14px 0 6px;font-size:14px;font-weight:600;border-bottom:1px solid var(--sky-border)}" \
    ".fpf .c{display:flex;flex-wrap:wrap;gap:4px 14px}.fpf .c label{display:inline-flex;gap:5px;align-items:center;min-height:30px}.fpf .fpfbad input,.fpf .fpfbad select,.fpf .fpfbad textarea{border-color:var(--sky-danger)!important}" \
    ".fpf .box{border-left:4px solid var(--sky-accent);padding:6px 10px;margin:8px 0;background:var(--sky-bg);white-space:pre-line}.fpf .err{border-color:var(--sky-danger)}.fpf .warn{border-color:var(--sky-warn,#c9760e)}.fpf .ok{border-color:var(--sky-success,#2e9e4f)}" \
    ".fpf label i,.fpf div>span>i{font-style:normal;font-size:10px;padding:0 5px;margin-left:5px;border-radius:7px;background:var(--sky-accent);color:#fff}" \
    ".fpf .b{display:flex;flex-wrap:wrap;gap:8px;justify-content:flex-end;margin-top:14px}.fpf button.sec{background:transparent;color:var(--sky-text);border:1px solid var(--sky-border)}</style>"

static void PageStart(void)
{
    BufClear(&html);
    BufPut(&html, STYLE "<div class=\"fpf\">");
}

static void Button(const char* name, const char* label, int bSecond)
{
    BufAdd(&html, "<button name=\"%s\"%s>", name, bSecond ? " class=\"sec\"" : "");
    BufXml(&html, label);
    BufPut(&html, "</button>");
}

static void Box(const char* kind, const char* text)
{
    if (text[0] == 0)
        return;
    BufAdd(&html, "<div class=\"box %s\">", kind);
    BufXml(&html, text);
    BufPut(&html, "</div>");
}

static const char* PageEnd(const char* caption)     /* the dialogBox command */
{
    BufPut(&html, "</div>");
    BufClear(&answer);
    BufPut(&answer, "{\"command\":\"dialogBox\",\"id\":\"fpf\",\"widthPx\":680,\"caption\":\"");
    BufJson(&answer, caption);
    BufPut(&answer, "\",\"html\":\"");
    BufJson(&answer, BufText(&html));
    BufPut(&answer, "\"}");
    return BufText(&answer);
}

static const char* Toast(const char* type, const char* text)
{
    BufClear(&answer);
    BufAdd(&answer, "{\"command\":\"toast\",\"type\":\"%s\",\"ms\":6000,\"text\":\"", type);
    BufJson(&answer, text);
    BufPut(&answer, "\"}");
    return BufText(&answer);
}

/* one option of "I=IFR|V=VFR" after p into key / label; the next one, NULL = no more */
static const char* Option(const char* p, char* key, int keySize, char* label, int labelSize)
{
    const char* end = strchr(p, '|');
    const char* eq = strchr(p, '=');
    int n = (int)((end != NULL) ? end - p : (int)strlen(p)), k = (eq != NULL) ? (int)(eq - p) : 0;
    snprintf(key, (size_t)keySize, "%.*s", k, p);
    snprintf(label, (size_t)labelSize, "%.*s", n - k - 1, p + k + 1);
    return (end != NULL) ? end + 1 : NULL;
}

/* a value as the form shows it: a list's choice by its label */
static void ValueText(const FpfField* f, const char* value, char* out, int size)
{
    const char* o;
    char key[24], label[80];
    Copy(out, size, value);
    if (f->kind == FPF_SELECT)
        for (o = f->options; o != NULL; ) {
            o = Option(o, key, sizeof(key), label, sizeof(label));
            if (strcmp(key, value) == 0) Copy(out, size, label);
        }
}

static void Input(const FpfField* f, const FpfIssues* issues)
{
    const char* given = ((f >= planFields) && (f < planFields + PLAN_FIELDS)) ? Value(&sky, f) : "";
    const char* value = Value(&plan, f);
    const char* o;
    char key[24], label[80];
    int i, bBad = 0;
    for (i = 0; (issues != NULL) && (i < issues->count); i++)
        bBad |= (issues->item[i].level == FPF_ERROR) && (strcmp(issues->item[i].field, f->name) == 0);
    BufAdd(&html, "<%s class=\"%s%s\">", (f->kind == FPF_CHECKS) ? "div" : "label", ((f->flags & FPF_WIDE) || (f->kind == FPF_CHECKS)) ? "w" : "", bBad ? " fpfbad" : "");
    BufPut(&html, "<span>");
    BufXml(&html, f->label);
    if ((given[0] != 0) && (strcmp(given, value) == 0))
        BufPut(&html, "<i title=\"Read from SkyTouch\">SkyTouch</i>");
    BufPut(&html, "</span>");
    if (f->kind == FPF_SELECT) {
        BufAdd(&html, "<select name=\"%s\">", f->name);
        for (o = f->options; o != NULL; ) {
            o = Option(o, key, sizeof(key), label, sizeof(label));
            BufAdd(&html, "<option value=\"%s\"%s>", key, (strcmp(key, value) == 0) ? " selected" : "");
            BufXml(&html, label);
            BufPut(&html, "</option>");
        }
        BufPut(&html, "</select>");
    }
    else if (f->kind == FPF_CHECKS) {
        BufPut(&html, "<div class=\"c\">");
        for (o = f->options; o != NULL; ) {
            o = Option(o, key, sizeof(key), label, sizeof(label));
            BufAdd(&html, "<label><input type=\"checkbox\" name=\"%s.%s\"%s>", f->name, key, (strstr(value, key) != NULL) ? " checked" : "");
            BufXml(&html, label);
            BufPut(&html, "</label>");
        }
        BufPut(&html, "</div>");
    }
    else if (f->kind == FPF_AREA) {
        BufAdd(&html, "<textarea name=\"%s\" rows=\"%d\" maxlength=\"%d\" spellcheck=\"false\" dir=\"auto\">", f->name, (f->flags & FPF_LINES) ? 6 : 3, f->size - 1);
        BufXml(&html, value);
        BufPut(&html, "</textarea>");
    }
    else {
        BufAdd(&html, "<input name=\"%s\" maxlength=\"%d\" autocomplete=\"off\" spellcheck=\"false\" value=\"", f->name, f->size - 1);
        BufXml(&html, value);
        BufPut(&html, "\">");
    }
    if (f->help[0] != 0) {
        BufPut(&html, "<small>");
        BufXml(&html, f->help);
        BufPut(&html, "</small>");
    }
    if ((given[0] != 0) && (strcmp(given, value) != 0) && (f->kind != FPF_AREA)) {
        char text[120];
        ValueText(f, given, text, sizeof(text));
        BufPut(&html, "<small>SkyTouch has: ");
        BufXml(&html, text);
        BufPut(&html, "</small>");
    }
    BufPut(&html, (f->kind == FPF_CHECKS) ? "</div>" : "</label>");
}

static void Inputs(const char* heading, int from, int to, const FpfIssues* issues)
{
    int i;
    BufPut(&html, "<h4>");
    BufXml(&html, heading);
    BufPut(&html, "</h4><div class=\"g\">");
    for (i = from; i < to; i++)
        Input(Field(i), issues);
    BufPut(&html, "</div>");
}

static int FieldIndex(const char* name)
{
    int i;
    for (i = 0; i < PLAN_FIELDS; i++)
        if (strcmp(planFields[i].name, name) == 0)
            return i;
    return 0;
}

static void IssueBox(const FpfIssues* issues, int level, const char* kind, const char* heading)
{
    FpfBuf t = { 0 };
    int i;
    for (i = 0; i < issues->count; i++)
        if (issues->item[i].level == level)
            BufAdd(&t, "\n- %s", issues->item[i].text);
    if (t.n > 0) {
        BufAdd(&html, "<div class=\"box %s\"><b>%s</b>", kind, heading);
        BufXml(&html, BufText(&t));
        BufPut(&html, "</div>");
    }
    BufFree(&t);
}

static const char* FormPage(const FpfIssues* issues)
{
    PageStart();
    BufPut(&html, fpfAdapter.intro);
    if (issues != NULL) {
        IssueBox(issues, FPF_ERROR, "err", "Not ready to file:");
        IssueBox(issues, FPF_WARNING, "warn", "Look at:");
    }
    else {
        if (bFromForm)
            Box("", "Filled in from SkyTouch's route, aircraft profile and flight plan form (the fields marked SkyTouch), and from what you typed here before. Check every line.");
        Box("warn", BufText(&notes));
    }
    Inputs("Aircraft", FieldIndex("acid"), FieldIndex("dep"), issues);
    Inputs("Flight", FieldIndex("dep"), FieldIndex("pbn"), issues);
    Inputs("Other information", FieldIndex("pbn"), FieldIndex("endurance"), issues);
    Inputs("Supplementary information (search and rescue)", FieldIndex("endurance"), PLAN_FIELDS, issues);
    if (fpfAdapter.extraCount > 0)
        Inputs(fpfAdapter.service, PLAN_FIELDS, FIELD_COUNT, issues);
    BufPut(&html, "<div class=\"b\">");
    Button("close", "Cancel", 1);
    Button("check", "Check and review", 0);
    BufPut(&html, "</div>");
    return PageEnd(fpfAdapter.title);
}

static void ReadForm(const char* values)
{
    int i;
    for (i = 0; i < FIELD_COUNT; i++) {
        const FpfField* f = Field(i);
        char* v = Value(&plan, f);
        if (f->kind == FPF_CHECKS) {
            const char* o;
            char key[24], label[80], name[64];
            v[0] = 0;
            for (o = f->options; o != NULL; ) {
                o = Option(o, key, sizeof(key), label, sizeof(label));
                snprintf(name, sizeof(name), "%s.%s", f->name, key);
                if (JTrue(values, name) && ((int)(strlen(v) + strlen(key)) < f->size))
                    strcat(v, key);
            }
            continue;
        }
        if (JGet(values, f->name) == NULL)
            continue;
        JStr(values, f->name, v, f->size);
        if (f->flags & FPF_UPPER)
            Upper(v);
        if ((f->flags & FPF_LINES) == 0)
            Squeeze(v);
    }
}

/* a read-only text with its Copy button (for an adapter's Review too) */
static void CopyBox(FpfBuf* out, const char* text, int rows)
{
    BufAdd(out, "<textarea readonly rows=\"%d\" dir=\"auto\">", rows);
    BufXml(out, text);
    BufPut(out, "</textarea><div class=\"b\"><button type=\"button\" class=\"sec\" onclick=\"var t=this.parentNode.previousElementSibling;t.select();document.execCommand('copy');this.textContent='Copied'\">Copy</button></div>");
}

static void PlanKey(const FpfPlan* p, char* out, int size)
{
    snprintf(out, (size_t)size, "%s %s %s %s %s", p->acid, p->dep, p->dest, p->date, p->time);
}

static const char* ReviewPage(const FpfIssues* issues, const char* problem)
{
    FpfBuf t = { 0 };
    char url[600], key[80];
    int bOperational = IsOperational();
    PageStart();
    Box("err", problem);
    IssueBox(issues, FPF_WARNING, "warn", "Look at:");
    PlanKey(&plan, key, sizeof(key));
    if ((strcmp(key, filing.key) == 0) && ((filing.status == FPF_ACCEPTED) || (filing.status == FPF_MANUAL) || (filing.status == FPF_UNKNOWN))) {
        BufAdd(&t, "%s this flight at %s (%s). Sending it again can file it twice.", (filing.status == FPF_UNKNOWN) ? "You may already have filed" : "You already filed",
            filing.when, filing.environment);
        Box("warn", BufText(&t));
        BufClear(&t);
    }
    if ((fpfAdapter.ShowsFpl == NULL) || fpfAdapter.ShowsFpl(&plan)) {
        BufPut(&html, "<h4>ICAO flight plan message</h4>");
        FplMessage(&plan, &t);
        CopyBox(&html, BufText(&t), 9);
        BufClear(&t);
        BufPut(&html, "<h4>Supplementary information (item 19)</h4>");
        Item19Write(&plan, &t);
        Box("", BufText(&t));
        BufClear(&t);
    }
    if (fpfAdapter.Review != NULL)
        fpfAdapter.Review(&plan, &html);
    if (CanSend()) {
        BaseUrl(url, sizeof(url));
        if (url[0] == 0)
            Box("err", bOperational ? "Not set up: type the service's operational address in Settings / Plugins." : "Not set up: type the service's test address in Settings / Plugins.");
        else if (bOperational) {
            BufPut(&html, "<div class=\"box err\"><b>OPERATIONAL</b>: this files a real flight plan with ");
            BufXml(&html, fpfAdapter.service);
            BufPut(&html, ".</div><div class=\"c\"><label><input type=\"checkbox\" name=\"confirm\"> I checked every line above and I am authorised to file it</label></div>");
        }
        else if (OnlyChecks()) {
            BufPut(&html, "<div class=\"box ok\"><b>CHECK ONLY</b>: ");
            BufXml(&html, fpfAdapter.testChecks);
            BufPut(&html, "</div>");
        }
        else {
            BufPut(&html, "<div class=\"box ok\"><b>TEST</b>: it goes to the test service (");
            BufXml(&html, url);
            BufPut(&html, "). No flight plan is filed: do not fly on it.</div>");
        }
    }
    else if (fpfAdapter.BuildFile != NULL)
        Box("warn", "NOT FILED. This build of the plugin can not send (only the Windows one does): copy the message and file it another way.");
    else
        Box("warn", "NOT FILED. This plugin prepares the flight plan; you file it as written above.");
    BufPut(&html, "<div class=\"b\">");
    Button("edit", "Back", 1);
    if (CanSend() && (url[0] != 0))
        Button("send", bOperational ? "File flight plan" : OnlyChecks() ? "Check with the service" : "Send to the test service", 0);
    else
        Button("close", "Close", 0);
    BufPut(&html, "</div>");
    BufFree(&t);
    return PageEnd("Review the flight plan");
}

static const char* StatusName(int status)
{
    switch (status) {
        case FPF_ACCEPTED: return "Accepted";
        case FPF_REJECTED: return "Rejected: not filed";
        case FPF_MANUAL: return "Waiting: a person at the service is looking at it";
        case FPF_NOT_SENT: return "Not sent: not filed";
        case FPF_UNKNOWN: return "Not known: it may be filed";
        case FPF_CHECKED: return "Checked, nothing wrong. NOT filed";
        case FPF_FAULTS: return "Checked: it has errors. NOT filed";
    }
    return "Nothing filed yet";
}

static int bActionShown(int i)
{
    return ((filing.status == FPF_ACCEPTED) || (filing.status == FPF_MANUAL) || ((filing.status == FPF_UNKNOWN) && (filing.id[0] != 0))) &&
        ((filing.action < 0) || !fpfAdapter.actions[filing.action].bEnds) &&
        ((fpfAdapter.actions[i].Offered == NULL) || fpfAdapter.actions[i].Offered(&filed, &filing));
}

static const char* LastPage(void)
{
    int i;
    PageStart();
    if (sending != -2) {
        Box("", "Sending. The answer comes as a message in SkyTouch; press Show answer then.");
        BufPut(&html, "<div class=\"b\">");
        Button("last", "Show answer", 0);
        BufPut(&html, "</div>");
        return PageEnd(fpfAdapter.title);
    }
    if (checkResult.status != FPF_NOTHING) {
        BufPut(&html, "<p><b>");
        BufXml(&html, checkResult.title);
        BufAdd(&html, "</b></p><div class=\"box %s\"><b>", (checkResult.status == FPF_CHECKED) ? "ok" : "err");
        BufXml(&html, StatusName(checkResult.status));
        BufPut(&html, "</b>");
        if (checkResult.text[0] != 0) { BufPut(&html, "\n"); BufXml(&html, checkResult.text); }
        BufPut(&html, "</div><small>Checked ");
        BufXml(&html, checkResult.when);
        BufPut(&html, "</small>");
        if (filing.status != FPF_NOTHING) BufPut(&html, "<h4>Last flight plan filed</h4>");
    }
    if ((filing.status == FPF_NOTHING) && (checkResult.status != FPF_NOTHING))
        ;
    else if (filing.status == FPF_NOTHING)
        Box("", CanSend() ? "No flight plan was sent yet." : "This plugin does not send on this device: there is no record of what you filed.");
    else {
        BufPut(&html, "<p><b>");
        BufXml(&html, filing.title);
        BufPut(&html, "</b></p>");
        BufAdd(&html, "<div class=\"box %s\"><b>", (filing.status == FPF_ACCEPTED) ? "ok" : ((filing.status == FPF_MANUAL) || (filing.status == FPF_UNKNOWN)) ? "warn" : "err");
        BufXml(&html, StatusName(filing.status));
        if ((filing.action >= 0) && (filing.status == FPF_ACCEPTED)) {
            BufPut(&html, ", then: ");
            BufXml(&html, fpfAdapter.actions[filing.action].label);
        }
        BufPut(&html, "</b>");
        if (filing.text[0] != 0) { BufPut(&html, "\n"); BufXml(&html, filing.text); }
        BufPut(&html, "</div>");
        if (filing.status == FPF_UNKNOWN)
            Box("err", "Ask the service (by phone or on its web page) whether it has the flight plan before you send it again or fly.");
        BufPut(&html, "<small>");
        BufXml(&html, filing.environment);
        BufPut(&html, " service, sent ");
        BufXml(&html, filing.when);
        if (filing.id[0] != 0) { BufPut(&html, ", number "); BufXml(&html, filing.id); }
        BufPut(&html, "</small>");
    }
    BufPut(&html, "<div class=\"b\">");
    for (i = 0; CanSend() && (i < fpfAdapter.actionCount); i++)
        if (bActionShown(i)) {
            char name[40];
            snprintf(name, sizeof(name), "ask.%s", fpfAdapter.actions[i].name);
            Button(name, fpfAdapter.actions[i].label, 1);
        }
    Button("close", "Close", 0);
    BufPut(&html, "</div>");
    return PageEnd((checkResult.status != FPF_NOTHING) ? "Check of the flight plan" : "Last flight plan sent");
}

static const char* AskPage(int i)
{
    char name[40];
    PageStart();
    BufPut(&html, "<p><b>");
    BufXml(&html, filing.title);
    BufPut(&html, "</b></p>");
    Box("warn", fpfAdapter.actions[i].question);
    if (fpfAdapter.actions[i].input != NULL) {
        char def[120] = "";
        if (fpfAdapter.actions[i].InputDefault != NULL)
            fpfAdapter.actions[i].InputDefault(&filed, &filing, def, sizeof(def));
        BufPut(&html, "<label><span>");
        BufXml(&html, fpfAdapter.actions[i].input);
        BufPut(&html, "</span><input name=\"input\" maxlength=\"119\" autocomplete=\"off\" value=\"");
        BufXml(&html, def);
        BufPut(&html, "\">");
        if (fpfAdapter.actions[i].inputHelp != NULL) {
            BufPut(&html, "<small>");
            BufXml(&html, fpfAdapter.actions[i].inputHelp);
            BufPut(&html, "</small>");
        }
        BufPut(&html, "</label>");
    }
    BufPut(&html, "<div class=\"b\">");
    Button("last", "Back", 1);
    snprintf(name, sizeof(name), "do.%s", fpfAdapter.actions[i].name);
    Button(name, fpfAdapter.actions[i].label, 0);
    BufPut(&html, "</div>");
    return PageEnd(fpfAdapter.actions[i].label);
}

static const char* AccountPage(const char* problem)
{
    PageStart();
    Box("err", problem);
    BufPut(&html, "<p>Kept on this computer only, encrypted for your Windows user, and sent only to the service's address in the plugin's settings.</p><div class=\"g\"><label class=\"w\"><span>");
    BufXml(&html, fpfAdapter.userLabel);
    BufPut(&html, "</span><input name=\"user\" maxlength=\"119\" autocomplete=\"off\" value=\"");
    BufXml(&html, account.user);
    BufPut(&html, "\"></label><label class=\"w\"><span>");
    BufXml(&html, fpfAdapter.passwordLabel);
    BufAdd(&html, "</span><input name=\"password\" type=\"password\" maxlength=\"199\" autocomplete=\"new-password\" value=\"\"><small>%s</small></label>",
        (account.password[0] != 0) ? "One is kept: leave this empty to keep it" : "");
    if (fpfAdapter.user2Label != NULL) {
        BufPut(&html, "<label class=\"w\"><span>");
        BufXml(&html, fpfAdapter.user2Label);
        BufPut(&html, "</span><input name=\"user2\" maxlength=\"119\" autocomplete=\"off\" value=\"");
        BufXml(&html, account.user2);
        BufPut(&html, "\"></label>");
    }
    BufPut(&html, "</div><div class=\"b\">");
    Button("forget", "Forget the account", 1);
    Button("saveaccount", "Save", 0);
    BufPut(&html, "</div>");
    return PageEnd("Account");
}

/* ---- sending ---- */

static void RequestFree(FpfRequest* r)      /* it held the account */
{
    if (r->headers.p != NULL) Wipe(r->headers.p, r->headers.cap);
    if (r->body.p != NULL) Wipe(r->body.p, r->body.cap);
    BufFree(&r->headers);
    BufFree(&r->body);
}

/* a flight plan is on its way: written before the answer, so that the record is right when SkyTouch ends now */
static void RecordOnItsWay(void)
{
    filing.status = bPreparing ? FPF_NOT_SENT : FPF_UNKNOWN;
    Copy(filing.text, sizeof(filing.text), bPreparing ? "SkyTouch or the plugin ended before the flight plan was sent." : "SkyTouch or the plugin ended before the answer came.");
    if (!bChecking)
        FilingSave();
}

/* action -1: files the plan of the form. An error text: nothing was sent */
static const char* Send(int action)
{
    static char error[300];
    FpfRequest r;
    FpfFiling f;
    char url[600], date[16], hhmm[8];
    const char* e;
    int bPrepares;
    memset(&r, 0, sizeof(r));
    if (HttpBusy() || (sending != -2))
        return "The plugin is still waiting for the answer to the last one.";
    BaseUrl(url, sizeof(url));
    if (url[0] == 0)
        return "The service's address is not set (Settings / Plugins).";
    if ((fpfAdapter.userLabel != NULL) && ((account.user[0] == 0) || (account.password[0] == 0)))
        return "The service's account is missing: side menu, Account.";
    if (action < 0) {
        memset(&f, 0, sizeof(f));
        f.action = -1;
        PlanKey(&plan, f.key, sizeof(f.key));
        snprintf(f.title, sizeof(f.title), "%s %s - %s, %s %sZ", plan.acid, plan.dep, plan.dest, plan.date, plan.time);
        Copy(f.environment, sizeof(f.environment), IsOperational() ? "Operational" : "Test");
        UtcText(NowUtc(), date, sizeof(date), hhmm, sizeof(hhmm));
        snprintf(f.when, sizeof(f.when), "%s %sZ", date, hhmm);
        fpfAdapter.BuildFile(&plan, &account, url, &f, &r);
    }
    else {
        if (strcmp(filing.environment, IsOperational() ? "Operational" : "Test") != 0)
            return "This flight plan was sent to the other environment (Test / Operational): choose that one in Settings / Plugins first.";
        f = filing;
        fpfAdapter.actions[action].Build(&filed, &account, url, &f, &r);
    }
    e = (r.error[0] != 0) ? r.error : HttpStart(&r);
    if (e != NULL)
        Copy(error, sizeof(error), e);
    bPrepares = r.bPrepares;
    RequestFree(&r);
    if (e != NULL)
        return error;
    bPreparing = bPrepares;
    bChecking = (action < 0) && OnlyChecks();
    if (bChecking) { keptFiling = filing; keptFiled = filed; }
    memset(&checkResult, 0, sizeof(checkResult));
    if (action < 0)
        filed = plan;
    filing = f;
    if (action < 0)
        RecordOnItsWay();
    sending = action;
    return NULL;
}

/* the service takes several requests: starts the next one. 1 = it is on its way, 0 = that was the last answer, -1 = f says how it ended */
static int NextRequest(int action, const FpfHttpResult* r, FpfFiling* f)
{
    FpfRequest next;
    char url[600];
    const char* e;
    int k;
    memset(&next, 0, sizeof(next));
    BaseUrl(url, sizeof(url));
    k = fpfAdapter.Next(action, r->status, r->reply, &filed, &account, url, f, &next);
    if (k == 1) {
        int bPrepares = next.bPrepares;
        e = (next.error[0] != 0) ? next.error : HttpStart(&next);
        if (e != NULL) {
            f->status = FPF_NOT_SENT;
            Copy(f->text, sizeof(f->text), e);
            k = -1;
        }
        else {
            bPreparing = bPrepares;
            if (action < 0) {       /* an action's flight plan stays as it is until the last answer */
                filing = *f;
                RecordOnItsWay();
            }
        }
    }
    RequestFree(&next);
    return k;
}

/* the answer came: the record, and a toast for the pilot. NULL = the next request is on its way */
static const char* Answered(const FpfHttpResult* r)
{
    FpfFiling f = filing;
    int action = sending, bUnderstood = 0, bWasChecking = bChecking, next = 0;
    int bAsks = (action >= 0) && fpfAdapter.actions[action].bAsks;
    const char* type;
    f.text[0] = 0;
    f.status = FPF_UNKNOWN;
    if ((r->outcome == HTTP_ANSWERED) && (fpfAdapter.Next != NULL)) {
        next = NextRequest(action, r, &f);
        if (next == 1)
            return NULL;
    }
    sending = -2;
    if (next < 0)
        bUnderstood = 1;
    else if (r->outcome == HTTP_ANSWERED)
        bUnderstood = fpfAdapter.ParseReply(action, r->status, r->reply, &f);
    if (!bUnderstood) {
        if ((r->outcome == HTTP_NOT_SENT) || bPreparing) f.status = FPF_NOT_SENT;
        else if ((r->status == 401) || (r->status == 403)) { f.status = FPF_REJECTED; snprintf(f.text, sizeof(f.text), "The service refused the account (HTTP %d).", r->status); }
        else if ((r->status >= 400) && (r->status < 500)) { f.status = FPF_REJECTED; snprintf(f.text, sizeof(f.text), "The service refused the request (HTTP %d).", r->status); }
        if ((f.text[0] == 0) && (r->status != 0)) snprintf(f.text, sizeof(f.text), "The service's answer was not understood (HTTP %d).", r->status);
        if (r->error[0] != 0) Copy(f.text, sizeof(f.text), r->error);
    }
    BufClear(&pollAnswer);
    if (action < 0) {
        type = ((f.status == FPF_ACCEPTED) || (f.status == FPF_CHECKED)) ? "success" : ((f.status == FPF_MANUAL) || (f.status == FPF_UNKNOWN)) ? "warning" : "error";
        BufAdd(&pollAnswer, "{\"command\":\"toast\",\"type\":\"%s\",\"ms\":12000,\"text\":\"", type);
        BufJson(&pollAnswer, f.title);
        BufJson(&pollAnswer, (!bWasChecking && (strcmp(f.environment, "Test") == 0)) ? " (TEST): " : ": ");
        BufJson(&pollAnswer, StatusName(f.status));
        if (bWasChecking) {         /* nothing was filed: the last one that was stays */
            checkResult = f;
            filing = keptFiling;
            filed = keptFiled;
            bChecking = 0;
        }
        else
            filing = f;
    }
    else if (bAsks) {               /* the flight plan as the service has it now */
        if (bUnderstood)
            filing = f;
        else
            snprintf(filing.text, sizeof(filing.text), "%s: no answer. %s", fpfAdapter.actions[action].label, f.text);
        BufAdd(&pollAnswer, "{\"command\":\"toast\",\"type\":\"%s\",\"ms\":12000,\"text\":\"", bUnderstood ? "info" : "error");
        BufJson(&pollAnswer, filing.title);
        BufPut(&pollAnswer, ": ");
        BufJson(&pollAnswer, bUnderstood ? StatusName(filing.status) : "no answer about it");
    }
    else {      /* an action that failed leaves the flight plan as it was */
        int bOK = (f.status == FPF_ACCEPTED);
        if (bOK) {
            filing = f;
            filing.action = action;
        }
        else
            snprintf(filing.text, sizeof(filing.text), "%s: %s. %s", fpfAdapter.actions[action].label,
                (f.status == FPF_REJECTED) ? "refused by the service" : (f.status == FPF_NOT_SENT) ? "not sent" : "no clear answer, ask the service", f.text);
        BufAdd(&pollAnswer, "{\"command\":\"toast\",\"type\":\"%s\",\"ms\":12000,\"text\":\"", bOK ? "success" : "error");
        BufJson(&pollAnswer, filing.title);
        BufPut(&pollAnswer, ": ");
        BufJson(&pollAnswer, fpfAdapter.actions[action].label);
        BufPut(&pollAnswer, bOK ? " - done" : " - NOT done");
    }
    BufPut(&pollAnswer, "\"}");
    if (!bWasChecking)
        FilingSave();
    return BufText(&pollAnswer);
}

static void CheckAll(FpfIssues* issues)
{
    memset(issues, 0, sizeof(*issues));
    CheckPlan(&plan, fpfAdapter.route.bLocalIdents, issues);
    if (fpfAdapter.Check != NULL)
        fpfAdapter.Check(&plan, issues);
}

/* ---- a new flight plan from the route ---- */

/* SkyTouch's flight plan form (getRoute's "form"), field by field. The route, the alternates and item 18's places are
 * PlanFromRoute's: it writes them the ICAO way. onlyTyped: PlanFromRoute has a better value than the form fills in by itself */
static const struct { const char* key; const char* field; int onlyTyped; } FORM_FIELDS[] = {
    { "aircraftId", "acid", 1 }, { "flightRules", "rules", 1 }, { "typeOfFlight", "type", 0 }, { "number", "number", 1 },
    { "aircraftType", "aircraft", 0 }, { "wakeTurbulence", "wake", 0 }, { "equipment", "equipment", 0 }, { "surveillance", "surveillance", 0 },
    { "departure", "dep", 1 }, { "time", "time", 1 }, { "cruisingSpeed", "speed", 0 }, { "level", "level", 1 }, { "destination", "dest", 1 },
    { "totalEet", "eet", 1 }, { "endurance", "endurance", 0 }, { "personsOnBoard", "pob", 0 }, { "emergencyRadio", "radio", 0 },
    { "survivalEquipment", "survival", 0 }, { "jackets", "jackets", 0 }, { "dinghies", "dinghies", 0 }, { "dinghiesCapacity", "dinghycapacity", 0 },
    { "dinghiesColor", "dinghycolor", 0 }, { "dinghiesCover", "dinghycover", 0 }, { "aircraftColor", "color", 0 }, { "remarks", "remarks", 0 },
    { "pilotInCommand", "pilot", 0 },
};

static int IsTyped(const char* form, const char* key)       /* by the pilot, into SkyTouch's form */
{
    char t[40];
    const char* q;
    for (q = JFirst(JGet(form, "typed")); q != NULL; q = JNext(q)) {
        JText(q, t, sizeof(t));
        if (strcmp(t, key) == 0)
            return 1;
    }
    return 0;
}

static void FormRead(const char* form)
{
    char v[900];
    int k, i;
    for (k = 0; k < (int)(sizeof(FORM_FIELDS) / sizeof(FORM_FIELDS[0])); k++) {
        const FpfField* f;
        char* have;
        char* given;
        int bTyped = IsTyped(form, FORM_FIELDS[k].key), bTake;
        if ((JGet(form, FORM_FIELDS[k].key) == NULL) || (FORM_FIELDS[k].onlyTyped && !bTyped))
            continue;
        i = FieldIndex(FORM_FIELDS[k].field);
        f = &planFields[i];
        have = Value(&plan, f);
        given = Value(&sky, f);
        JStr(form, FORM_FIELDS[k].key, v, sizeof(v));
        if (f->flags & FPF_UPPER) Upper(v);
        Squeeze(v);
        if ((strcmp(f->name, "time") == 0) || (strcmp(f->name, "eet") == 0) || (strcmp(f->name, "endurance") == 0)) {    /* "04:30", "4:30" */
            char digits[8] = "";
            const char* s;
            int n = 0;
            for (s = v; (*s != 0) && (n < 6); s++) if (*s != ':') digits[n++] = *s;
            digits[n] = 0;
            snprintf(v, sizeof(v), "%s%s", (n == 3) ? "0" : "", digits);
        }
        if (strcmp(f->name, "acid") == 0) {         /* a registration typed with its hyphen */
            char* o = v;
            const char* s;
            for (s = v; *s != 0; s++) if (isalnum((unsigned char)*s)) *o++ = *s;
            *o = 0;
        }
        if (strcmp(f->name, "dinghycover") == 0)
            Copy(v, sizeof(v), (strpbrk(v, "Cc") != NULL) ? "C" : "");
        if ((v[0] == 0) && !(bTyped && (f->kind == FPF_CHECKS)))        /* every letter crossed out = none is carried */
            continue;
        if (!bTyped && (given[0] != 0))             /* the nav log's: better than what the form fills in */
            continue;
        if (have[0] == 0) bTake = 1;
        else if ((f->flags & FPF_AIRCRAFT) && skyKnown[i]) bTake = (strcmp(Value(&skyKept, f), v) != 0);    /* corrected here before: until SkyTouch's changes */
        else bTake = bTyped;
        Copy(given, f->size, v);
        if (!bTake)
            continue;
        Copy(have, f->size, v);
        if ((strcmp(f->name, "endurance") == 0) && !bTyped)
            BufPut(&notes, "The fuel endurance is SkyTouch's estimate with full tanks: write what the fuel on board gives.\n");
        if ((strcmp(f->name, "equipment") == 0) && !bTyped && (strcmp(v, "SDE1H") == 0))
            BufPut(&notes, "Equipment SDE1H is what SkyTouch gives every new aircraft (E1 and H are an airliner's data link and HF radio): check it, and correct it in SkyTouch's aircraft profile.\n");
    }
    JStr(form, "otherInformation", v, sizeof(v));       /* TALT/ and what the pilot typed, after the route's own DEP/ DEST/ ALTN/ */
    Upper(v);
    Squeeze(v);
    Item18Append(plan.other, sizeof(plan.other), v);
    Copy(sky.other, sizeof(sky.other), plan.other);
}

static const char* NewPlan(const char* route)
{
    static const char* const fromRoute[] = { "rules", "dep", "date", "time", "speed", "level", "route", "dest", "eet", "alt1", "alt2", "other" };
    FpfRouteRules rules = fpfAdapter.route;
    const char* form = JGet(route, "form");
    char t[40];
    int i;
    memset(&plan, 0, sizeof(plan));
    memset(&sky, 0, sizeof(sky));
    memset(&skyKept, 0, sizeof(skyKept));
    memset(skyKnown, 0, sizeof(skyKnown));
    BufClear(&notes);
    Setting("transitionAltFt", "", t, sizeof(t));
    if (atoi(t) > 0)
        rules.transitionAltFt = atoi(t);
    if (!JStr(route, "aircraft", t, sizeof(t)) && !IsTyped(form, "aircraftId"))      /* no nav log yet: the form has it */
        JStr(form, "aircraftId", t, sizeof(t));
    Upper(t);
    CleanText(t, "", tail, sizeof(tail));
    {   /* the tail as an identification: letters and digits without the spaces CleanText left */
        char* o = tail;
        const char* s;
        for (s = tail; *s != 0; s++) if (*s != ' ') *o++ = *s;
        *o = 0;
    }
    Copy(plan.type, sizeof(plan.type), "G");
    Copy(plan.number, sizeof(plan.number), "1");
    ProfileLoad(FPF_PILOT);
    ProfileLoad(FPF_AIRCRAFT);
    if ((int)strlen(tail) <= 7) Copy(plan.acid, sizeof(plan.acid), tail);
    if (plan.reg[0] == 0) Copy(plan.reg, sizeof(plan.reg), tail);
    PlanFromRoute(route, &rules, &plan, &notes);
    for (i = 0; i < (int)(sizeof(fromRoute) / sizeof(fromRoute[0])); i++) {
        const FpfField* f = &planFields[FieldIndex(fromRoute[i])];
        Copy(Value(&sky, f), f->size, Value(&plan, f));
    }
    bFromForm = (form != NULL);
    if (bFromForm)
        FormRead(form);
    if (fpfAdapter.FromRoute != NULL)
        fpfAdapter.FromRoute(route, &plan, &notes);
    bPlan = 1;
    return FormPage(NULL);
}

/* ---- the SkyTouch plugin functions ---- */

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_ApiVersion(void) { return SKYPLUGIN_API_VERSION; }

SKYPLUGIN_EXPORT int32_t SKYPLUGIN_CALL SkyPlugin_Init(const SkyHost* host)
{
    fpfHost = host;
    sending = -2;
    bPlan = bPreparing = bChecking = 0;
    memset(&checkResult, 0, sizeof(checkResult));
    AccountLoad();
    FilingLoad();
    return 0;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetVersion(void) { return fpfAdapter.version; }

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Setup(void)
{
    FpfBuf b = { 0 };
    BufPut(&b, "{\"title\":\"");
    BufJson(&b, fpfAdapter.title);
    BufPut(&b, "\",\"layer\":{\"name\":\"");
    BufJson(&b, fpfAdapter.title);
    BufAdd(&b, "\",\"color\":\"%s\"},\"maxRateHz\":0.2,\"settings\":[", fpfAdapter.color);
    if (CanSend()) {
        if (fpfAdapter.testChecks != NULL)
            BufPut(&b, "{\"key\":\"environment\",\"label\":\"Send flight plans to\",\"type\":\"select\",\"options\":[\"Test\",\"Operational\"],\"default\":\"Test\","
                "\"help\":\"Test: the service only checks them, nothing is filed. Operational: real flight plans\"},");
        else
            BufPut(&b, "{\"key\":\"environment\",\"label\":\"Send flight plans to\",\"type\":\"select\",\"options\":[\"Test\",\"Operational\"],\"default\":\"Test\","
            "\"help\":\"Test: the service's test system, nothing is filed. Operational: real flight plans\"},");
        BufPut(&b, "{\"key\":\"testUrl\",\"label\":\"Test address\",\"type\":\"text\",\"default\":\"");
        BufJson(&b, fpfAdapter.testUrl);
        BufPut(&b, "\",\"help\":\"The service gives it with your access\"},{\"key\":\"operationalUrl\",\"label\":\"Operational address\",\"type\":\"text\",\"default\":\"");
        BufJson(&b, fpfAdapter.operationalUrl);
        BufPut(&b, "\",\"help\":\"The service gives it with your access\"},");
        BufPut(&b, fpfAdapter.settings);
    }
    BufAdd(&b, "{\"key\":\"transitionAltFt\",\"label\":\"Flight levels above\",\"type\":\"number\",\"min\":1000,\"max\":25000,\"step\":500,\"unit\":\"ft\",\"default\":%d,"
        "\"help\":\"A cruise above it is written F..., at or below it A...\"}]}", fpfAdapter.route.transitionAltFt);
    Copy(setupJson, sizeof(setupJson), BufText(&b));
    BufFree(&b);
    return setupJson;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_SetupUI(void)
{
    FpfBuf b = { 0 };
    BufPut(&b, "{\"buttons\":[{\"name\":\"fpf\",\"label\":\"");
    BufJson(&b, fpfAdapter.menuLabel);
    BufPut(&b, "\",\"title\":\"");
    BufJson(&b, fpfAdapter.title);
    BufPut(&b, "\",\"buttons\":[{\"name\":\"new\",\"label\":\"New\",\"title\":\"A flight plan form filled in from the current route\"}");
    if (CanSend())
        BufPut(&b, ",{\"name\":\"last\",\"label\":\"Last filed\",\"title\":\"The last flight plan sent and the answer to it\"}");
    if (CanSend() && (fpfAdapter.userLabel != NULL))
        BufPut(&b, ",{\"name\":\"account\",\"label\":\"Account\",\"title\":\"The account at the service\"}");
    BufPut(&b, "]}]}");
    Copy(setupUIJson, sizeof(setupUIJson), BufText(&b));
    BufFree(&b);
    return setupUIJson;
}

SKYPLUGIN_EXPORT const SkyPoint* SKYPLUGIN_CALL SkyPlugin_ExecuteFrame(const SkyFrame* frame, int32_t* count)
{
    (void)frame;
    *count = 0;
    return NULL;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_UIButtonPressed(const char* name, int32_t event, const char* value)
{
    static const char CLOSE[] = "{\"command\":\"closeDialog\",\"id\":\"fpf\"}";
    FpfIssues issues;
    FpfHttpResult r;
    const char* e;
    int i;
    memset(&r, 0, sizeof(r));
    if ((sending != -2) && HttpTake(&r))        /* an app version that does not call SkyPlugin_Poll */
        Answered(&r);
    if (event == SKYPLUGIN_EVENT_ROUTE)
        return ((strcmp(name, "fpfroute") == 0) && (value != NULL)) ? NewPlan(value) : NULL;
    if (event != SKYPLUGIN_EVENT_UP)
        return NULL;
    if (strcmp(name, "new") == 0)
        return "{\"command\":\"getRoute\",\"name\":\"fpfroute\",\"form\":true}";
    if (strcmp(name, "close") == 0)
        return CLOSE;
    if (strcmp(name, "last") == 0)
        return LastPage();
    if (((strcmp(name, "check") == 0) || (strcmp(name, "edit") == 0) || (strcmp(name, "send") == 0)) && !bPlan)
        return CLOSE;
    if (strcmp(name, "check") == 0) {
        ReadForm(value);
        ProfileSave(FPF_AIRCRAFT);
        ProfileSave(FPF_PILOT);
        CheckAll(&issues);
        return (issues.errors > 0) ? FormPage(&issues) : ReviewPage(&issues, "");
    }
    if (strcmp(name, "edit") == 0)
        return FormPage(NULL);
    if ((strcmp(name, "send") == 0) && CanSend()) {
        CheckAll(&issues);              /* again: time has passed */
        if (issues.errors > 0)
            return FormPage(&issues);
        if (IsOperational() && !JTrue(value, "confirm"))
            return ReviewPage(&issues, "Tick the line under OPERATIONAL to file it.");
        e = Send(-1);
        return (e != NULL) ? ReviewPage(&issues, e) : LastPage();
    }
    if ((fpfAdapter.userLabel != NULL) && CanSend()) {
        if (strcmp(name, "account") == 0)
            return AccountPage("");
        if (strcmp(name, "forget") == 0) {
            Wipe((char*)&account, sizeof(account));
            if (fpfAdapter.Forget != NULL) fpfAdapter.Forget();
            AccountSave();
            return AccountPage("");
        }
        if (strcmp(name, "saveaccount") == 0) {
            char p[200];
            JStr(value, "user", account.user, sizeof(account.user));
            Squeeze(account.user);
            JStr(value, "user2", account.user2, sizeof(account.user2));
            Squeeze(account.user2);
            if (JStr(value, "password", p, sizeof(p)) && (p[0] != 0))
                Copy(account.password, sizeof(account.password), p);
            Wipe(p, sizeof(p));
            if (fpfAdapter.Forget != NULL) fpfAdapter.Forget();
            if (!AccountSave())
                return AccountPage("The account could not be kept on this computer: it is used until SkyTouch closes.");
            BufClear(&answer);
            BufAdd(&answer, "[%s,{\"command\":\"toast\",\"type\":\"success\",\"text\":\"Account kept\"}]", CLOSE);
            return BufText(&answer);
        }
    }
    for (i = 0; CanSend() && (i < fpfAdapter.actionCount); i++) {
        const FpfAction* a = &fpfAdapter.actions[i];
        int bAsk = (strncmp(name, "ask.", 4) == 0) && (strcmp(name + 4, a->name) == 0);
        int bDo = (strncmp(name, "do.", 3) == 0) && (strcmp(name + 3, a->name) == 0);
        if (!(bAsk || bDo) || !bActionShown(i))
            continue;
        if (bAsk && !a->bAsks)
            return AskPage(i);
        fpfInput[0] = 0;
        if (a->input != NULL) {
            JStr(value, "input", fpfInput, sizeof(fpfInput));
            Squeeze(fpfInput);
        }
        e = Send(i);
        return (e != NULL) ? Toast("error", e) : LastPage();
    }
    return NULL;
}

/* 10 times a second (native builds): the answer of the service, when it is there */
SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_Poll(void)
{
    FpfHttpResult r;
    memset(&r, 0, sizeof(r));
    return ((sending != -2) && HttpTake(&r)) ? Answered(&r) : NULL;
}

SKYPLUGIN_EXPORT const char* SKYPLUGIN_CALL SkyPlugin_GetStatus(void)
{
    if (!CanSend())
        Copy(statusText, sizeof(statusText), "Prepares flight plans; it does not send them on this device");
    else if (sending != -2)
        Copy(statusText, sizeof(statusText), "Sending ...");
    else if (filing.status == FPF_NOTHING)
        snprintf(statusText, sizeof(statusText), "%s service", IsOperational() ? "Operational" : OnlyChecks() ? "Test (checks only)" : "Test");
    else
        snprintf(statusText, sizeof(statusText), "%s service. Last: %s (%s): %s", IsOperational() ? "Operational" : OnlyChecks() ? "Test (checks only)" : "Test", filing.title, filing.environment, StatusName(filing.status));
    return statusText;
}

SKYPLUGIN_EXPORT void SKYPLUGIN_CALL SkyPlugin_Close(void)
{
    HttpClose();
    if (fpfAdapter.Forget != NULL) fpfAdapter.Forget();
    Wipe((char*)&account, sizeof(account));
    BufFree(&notes);
    BufFree(&html);
    BufFree(&answer);
    BufFree(&pollAnswer);
    fpfHost = NULL;
}
