/*
 * fpf_text.h - text helpers of the flight plan filing engine: a growing buffer, a small JSON reader, and the escapes for
 * JSON, HTML, XML and URLs. Plain C99, no library.
 */
#ifndef FPF_TEXT_H
#define FPF_TEXT_H

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- a growing buffer ("" when empty, never NULL for the reader: BufText) ---- */

typedef struct FpfBuf {
    char* p;
    int n, cap;
} FpfBuf;

static void BufClear(FpfBuf* b)
{
    b->n = 0;
    if (b->p != NULL)
        b->p[0] = 0;
}

static void BufFree(FpfBuf* b)
{
    free(b->p);
    b->p = NULL;
    b->n = b->cap = 0;
}

static const char* BufText(const FpfBuf* b) { return (b->p != NULL) ? b->p : ""; }

static int BufRoom(FpfBuf* b, int more)
{
    int cap = (b->cap > 0) ? b->cap : 1024;
    char* p;
    if (b->n + more + 1 <= b->cap)
        return 1;
    while (cap < b->n + more + 1)
        cap *= 2;
    p = (char*)realloc(b->p, (size_t)cap);
    if (p == NULL)
        return 0;
    b->p = p;
    b->cap = cap;
    return 1;
}

static void BufPutN(FpfBuf* b, const char* s, int n)
{
    if ((n <= 0) || !BufRoom(b, n))
        return;
    memcpy(b->p + b->n, s, (size_t)n);
    b->n += n;
    b->p[b->n] = 0;
}

static void BufPut(FpfBuf* b, const char* s) { BufPutN(b, s, (int)strlen(s)); }

static void BufAdd(FpfBuf* b, const char* format, ...)
{
    va_list a;
    int n;
    va_start(a, format);
    n = vsnprintf(NULL, 0, format, a);
    va_end(a);
    if ((n <= 0) || !BufRoom(b, n))
        return;
    va_start(a, format);
    vsnprintf(b->p + b->n, (size_t)n + 1, format, a);
    va_end(a);
    b->n += n;
}

/* ---- escapes ---- */

static void BufJson(FpfBuf* b, const char* s)       /* the inside of a JSON string */
{
    for (; *s != 0; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c == '"') || (c == '\\')) { char e[2] = { '\\', (char)c }; BufPutN(b, e, 2); }
        else if (c == '\n') BufPutN(b, "\\n", 2);
        else if (c < 0x20) BufAdd(b, "\\u%04x", c);
        else BufPutN(b, s, 1);
    }
}

static void BufXml(FpfBuf* b, const char* s)        /* HTML and XML text or attribute value */
{
    for (; *s != 0; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '&') BufPut(b, "&amp;");
        else if (c == '<') BufPut(b, "&lt;");
        else if (c == '>') BufPut(b, "&gt;");
        else if (c == '"') BufPut(b, "&quot;");
        else if (c == '\'') BufPut(b, "&#39;");
        else if ((c < 0x20) && (c != '\n') && (c != '\t')) BufPut(b, " ");
        else BufPutN(b, s, 1);
    }
}

static void BufUrl(FpfBuf* b, const char* s)        /* a value of application/x-www-form-urlencoded */
{
    for (; *s != 0; s++) {
        unsigned char c = (unsigned char)*s;
        if (((c >= '0') && (c <= '9')) || ((c >= 'A') && (c <= 'Z')) || ((c >= 'a') && (c <= 'z')) || (strchr("-_.~", c) != NULL))
            BufPutN(b, s, 1);
        else
            BufAdd(b, "%%%02X", c);
    }
}

static void BufBase64(FpfBuf* b, const char* s)
{
    static const char d[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const unsigned char* u = (const unsigned char*)s;
    int n = (int)strlen(s), i;
    for (i = 0; i < n; i += 3) {
        unsigned v = (unsigned)u[i] << 16 | (unsigned)((i + 1 < n) ? u[i + 1] : 0) << 8 | (unsigned)((i + 2 < n) ? u[i + 2] : 0);
        char q[4];
        q[0] = d[v >> 18 & 63];
        q[1] = d[v >> 12 & 63];
        q[2] = (i + 1 < n) ? d[v >> 6 & 63] : '=';
        q[3] = (i + 2 < n) ? d[v & 63] : '=';
        BufPutN(b, q, 4);
    }
}

/* ---- text ---- */

static void Copy(char* out, int size, const char* s)
{
    int n = (int)strlen(s);
    if (n > size - 1) {
        n = size - 1;
        while ((n > 0) && (((unsigned char)s[n] & 0xC0) == 0x80))       /* never half a UTF-8 character */
            n--;
    }
    memcpy(out, s, (size_t)n);
    out[n] = 0;
}

static void Upper(char* s) { for (; *s != 0; s++) if ((*s >= 'a') && (*s <= 'z')) *s = (char)(*s - 32); }

/* every run of spaces, tabs and line ends to one space, none at the ends */
static void Squeeze(char* s)
{
    char* o = s;
    const char* p;
    for (p = s; *p != 0; p++) {
        int bSpace = (*p == ' ') || (*p == '\t') || (*p == '\r') || (*p == '\n');
        if (bSpace) {
            if ((o != s) && (o[-1] != ' '))
                *o++ = ' ';
        }
        else
            *o++ = *p;
    }
    if ((o != s) && (o[-1] == ' '))
        o--;
    *o = 0;
}

static int IsAlnumText(const char* s, int min, int max)     /* A-Z 0-9 only, min .. max characters */
{
    int n = 0;
    for (; *s != 0; s++, n++)
        if (!(((*s >= 'A') && (*s <= 'Z')) || ((*s >= '0') && (*s <= '9'))))
            return 0;
    return (n >= min) && (n <= max);
}

static int IsDigits(const char* s, int min, int max)
{
    int n = 0;
    for (; *s != 0; s++, n++)
        if ((*s < '0') || (*s > '9'))
            return 0;
    return (n >= min) && (n <= max);
}

/* the next word (up to a space) of *p into out; 0 = none left. A longer word is cut: 2 */
static int NextWord(const char** p, char* out, int size)
{
    int n = 0, bCut = 0;
    const char* s = *p;
    while (*s == ' ')
        s++;
    for (; (*s != 0) && (*s != ' '); s++) {
        if (n < size - 1) out[n++] = *s;
        else bCut = 1;
    }
    out[n] = 0;
    *p = s;
    return (n == 0) ? 0 : (bCut ? 2 : 1);
}

/* ---- JSON reader: works on the text, a value is a pointer to its first character ---- */

static const char* JSkip(const char* p) { while ((*p == ' ') || (*p == '\t') || (*p == '\r') || (*p == '\n')) p++; return p; }

static const char* JStringEnd(const char* p)        /* p on the opening quote; after the closing one */
{
    for (p++; (*p != 0) && (*p != '"'); p++)
        if ((*p == '\\') && (p[1] != 0))
            p++;
    return (*p == '"') ? p + 1 : p;
}

static const char* JEnd(const char* p)              /* after the value at p */
{
    int depth = 0;
    p = JSkip(p);
    if (*p == '"')
        return JStringEnd(p);
    if ((*p == '{') || (*p == '[')) {
        while (*p != 0) {
            if (*p == '"') { p = JStringEnd(p); continue; }
            if ((*p == '{') || (*p == '[')) depth++;
            if ((*p == '}') || (*p == ']')) { depth--; if (depth == 0) return p + 1; }
            p++;
        }
        return p;
    }
    while ((*p != 0) && (strchr(",}] \t\r\n", *p) == NULL))
        p++;
    return p;
}

/* a string value (escapes read, UTF-8) or a number / true / false as text; 0 when p is NULL or null */
static int JText(const char* p, char* out, int size)
{
    int n = 0;
    out[0] = 0;
    if (p == NULL)
        return 0;
    p = JSkip(p);
    if (*p != '"') {
        const char* e = JEnd(p);
        if (strncmp(p, "null", 4) == 0)
            return 0;
        n = (int)(e - p);
        if (n > size - 1)
            n = size - 1;
        memcpy(out, p, (size_t)n);
        out[n] = 0;
        return n > 0;
    }
    for (p++; (*p != 0) && (*p != '"'); p++) {
        char u[4];
        int k = 1;
        u[0] = *p;
        if (*p == '\\') {
            p++;
            if (*p == 0)
                break;
            u[0] = (*p == 'n') ? '\n' : (*p == 't') ? '\t' : (*p == 'r') ? '\r' : (*p == 'b' || *p == 'f') ? ' ' : *p;
            if (*p == 'u') {
                char h[5] = { 0 };
                unsigned c;
                int i;
                for (i = 0; (i < 4) && isxdigit((unsigned char)p[1]); i++)
                    h[i] = *++p;
                c = (unsigned)strtoul(h, NULL, 16);
                if (c == 0) c = ' ';
                if (c < 0x80) u[0] = (char)c;
                else if (c < 0x800) { u[0] = (char)(0xC0 | c >> 6); u[1] = (char)(0x80 | (c & 63)); k = 2; }
                else if ((c >= 0xD800) && (c < 0xE000)) u[0] = '?';     /* outside the basic plane: not in a flight plan */
                else { u[0] = (char)(0xE0 | c >> 12); u[1] = (char)(0x80 | (c >> 6 & 63)); u[2] = (char)(0x80 | (c & 63)); k = 3; }
            }
        }
        if (n + k > size - 1)
            break;
        memcpy(out + n, u, (size_t)k);
        n += k;
    }
    out[n] = 0;
    return 1;
}

/* the value of a key of the object at obj (its own keys only); NULL = not there */
static const char* JGet(const char* obj, const char* key)
{
    const char* p;
    char k[64];
    if (obj == NULL)
        return NULL;
    p = JSkip(obj);
    if (*p != '{')
        return NULL;
    p = JSkip(p + 1);
    while (*p == '"') {
        const char* v;
        JText(p, k, sizeof(k));
        v = JSkip(JStringEnd(p));
        if (*v != ':')
            return NULL;
        v = JSkip(v + 1);
        if (strcmp(k, key) == 0)
            return v;
        p = JSkip(JEnd(v));
        if (*p != ',')
            return NULL;
        p = JSkip(p + 1);
    }
    return NULL;
}

/* the items of an array: JFirst(array), then JNext(item); NULL = no more */
static const char* JFirst(const char* arr)
{
    if (arr == NULL)
        return NULL;
    arr = JSkip(arr);
    if (*arr != '[')
        return NULL;
    arr = JSkip(arr + 1);
    return ((*arr == ']') || (*arr == 0)) ? NULL : arr;
}

static const char* JNext(const char* item)
{
    const char* p = JSkip(JEnd(item));
    return (*p == ',') ? JSkip(p + 1) : NULL;
}

static int JStr(const char* obj, const char* key, char* out, int size) { return JText(JGet(obj, key), out, size); }

static double JNum(const char* obj, const char* key, double def)
{
    char t[40];
    return JStr(obj, key, t, sizeof(t)) ? atof(t) : def;
}

static int JTrue(const char* obj, const char* key)
{
    char t[8];
    return JStr(obj, key, t, sizeof(t)) && (strcmp(t, "true") == 0);
}

/* ---- XML reader for answers: the text of the first element of that local name (any prefix) after p; attribute values.
   Enough for the small answers of the services, not a general XML parser. ---- */

static const char* XFind(const char* p, const char* name)       /* at the '<' of the element */
{
    size_t n = strlen(name);
    if (p == NULL)
        return NULL;
    for (p = strchr(p, '<'); p != NULL; p = strchr(p + 1, '<')) {
        const char* s = p + 1;
        const char* c = s;
        while ((*c != 0) && (strchr(" \t\r\n/>", *c) == NULL)) {
            if (*c == ':')
                s = c + 1;
            c++;
        }
        if (((size_t)(c - s) == n) && (strncmp(s, name, n) == 0) && (p[1] != '/'))
            return p;
    }
    return NULL;
}

static void XUnescape(const char* p, const char* end, char* out, int size)
{
    int n = 0;
    while ((p < end) && (n < size - 1)) {
        static const struct { const char* e; char c; } t[] = { { "&amp;", '&' }, { "&lt;", '<' }, { "&gt;", '>' }, { "&quot;", '"' }, { "&apos;", '\'' }, { "&#39;", '\'' }, { "&#13;", '\r' }, { "&#10;", '\n' }, { "&#xD;", '\r' }, { "&#xA;", '\n' } };
        int i, bDone = 0;
        if (*p == '&')
            for (i = 0; (i < (int)(sizeof(t) / sizeof(t[0]))) && !bDone; i++)
                if (strncmp(p, t[i].e, strlen(t[i].e)) == 0) { out[n++] = t[i].c; p += strlen(t[i].e); bDone = 1; }
        if (!bDone)
            out[n++] = *p++;
    }
    out[n] = 0;
}

static int XText(const char* elm, char* out, int size)
{
    const char* a;
    const char* b;
    out[0] = 0;
    if ((elm == NULL) || ((a = strchr(elm, '>')) == NULL) || (a[-1] == '/') || ((b = strchr(a, '<')) == NULL))
        return 0;
    XUnescape(a + 1, b, out, size);
    return 1;
}

static int XAttr(const char* elm, const char* name, char* out, int size)
{
    const char* end = (elm != NULL) ? strchr(elm, '>') : NULL;
    const char* p = elm;
    size_t n = strlen(name);
    out[0] = 0;
    if (end == NULL)
        return 0;
    while ((p = strstr(p, name)) != NULL && p < end) {
        if ((strchr(" \t\r\n", p[-1]) != NULL) && (p[n] == '=') && ((p[n + 1] == '"') || (p[n + 1] == '\''))) {
            const char* e = strchr(p + n + 2, p[n + 1]);
            if (e == NULL)
                return 0;
            XUnescape(p + n + 2, e, out, size);
            return 1;
        }
        p += n;
    }
    return 0;
}

#endif
