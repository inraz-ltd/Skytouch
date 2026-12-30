/*
 * fpf_send.h - what the engine needs of the device: one HTTPS request at a time in the background, the account kept
 * encrypted, small files, random identifiers.
 *
 * WHERE IT SENDS: the Windows library only (WinHTTP). A WebAssembly plugin has no network, and the Android NDK has no
 * HTTPS library: there the plugin makes and checks the flight plan and the pilot copies it (FPF_CAN_SEND 0). To send from
 * Android, write HttpStart / HttpBusy / HttpTake / HttpClose with the HTTP library of your choice.
 *
 * SkyTouch calls the plugin on one thread and a call must be short: HttpStart starts a thread, SkyPlugin_Poll asks
 * HttpTake for the answer. The thread uses nothing of the plugin but the `http` record below.
 */
#ifndef FPF_SEND_H
#define FPF_SEND_H

#include <stdint.h>
#include "fpf_text.h"

#define FPF_MAX_REPLY 262144
#define FPF_MAX_URL   6000

typedef struct FpfRequest {
    char url[FPF_MAX_URL];      /* https://... (http:// only to this computer: the mock server) */
    char method[8];             /* "" = POST */
    int bPrepares;              /* it files nothing (signing in, a check): without a clear answer nothing was filed */
    FpfBuf headers;             /* "Name: value\r\n" lines */
    FpfBuf body;
    char certificate[160];      /* text of the subject of a client certificate in the user's Windows store; "" = none */
    char error[260];            /* set by the adapter: nothing is sent */
} FpfRequest;

enum { HTTP_NOT_SENT = 0,       /* the request did not leave: nothing was filed */
       HTTP_UNKNOWN = 1,        /* it left (or may have) and no whole answer came: it may have been filed */
       HTTP_ANSWERED = 2 };

typedef struct FpfHttpResult {
    int outcome;
    int status;                 /* the HTTP status of an answer */
    char error[260];
    char* reply;                /* owned by http, valid until the next HttpStart; "" without an answer */
} FpfHttpResult;

#ifdef _WIN32
#define FPF_CAN_SEND 1

#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <winhttp.h>

static struct {
    volatile LONG state;        /* 0 idle, 1 running, 2 answered (not taken yet) */
    volatile LONG bAbort;
    HANDLE thread;
    HINTERNET session;          /* closed by HttpClose to end the thread's call; under lock */
    CRITICAL_SECTION lock;
    int bLock;
    char url[FPF_MAX_URL];
    wchar_t method[8];
    wchar_t* headers;
    char* body;
    int bodyLen;
    char certificate[160];
    int outcome, status;
    char error[260];
    char* reply;
} http;

static wchar_t* Wide(const char* s)     /* free() it */
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t* w = (wchar_t*)malloc(sizeof(wchar_t) * (size_t)((n > 0) ? n : 1));
    if (w != NULL) {
        w[0] = 0;
        MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    }
    return w;
}

static void HttpFail(const char* what, DWORD e)
{
    const char* t = "";
    /* the errors of a connection that never came up: nothing was sent */
    int bNotSent = 1;
    switch (e) {
        case ERROR_WINHTTP_NAME_NOT_RESOLVED: t = "the server's name is not known (no internet?)"; break;
        case ERROR_WINHTTP_CANNOT_CONNECT: t = "the server can not be reached"; break;
        case ERROR_WINHTTP_SECURE_FAILURE: t = "the server's certificate is not trusted"; break;
        case ERROR_WINHTTP_CLIENT_AUTH_CERT_NEEDED: t = "the server asks for a client certificate"; break;
        case ERROR_WINHTTP_TIMEOUT: t = "the server did not answer in time"; bNotSent = 0; break;
        case ERROR_WINHTTP_CONNECTION_ERROR: t = "the connection was lost"; bNotSent = 0; break;
        case ERROR_WINHTTP_OPERATION_CANCELLED: t = "stopped"; bNotSent = 0; break;
        default: bNotSent = 0; break;
    }
    if (t[0] != 0) snprintf(http.error, sizeof(http.error), "%s: %s", what, t);
    else snprintf(http.error, sizeof(http.error), "%s: Windows error %lu", what, (unsigned long)e);
    http.outcome = bNotSent ? HTTP_NOT_SENT : HTTP_UNKNOWN;
}

/* http:// only to this computer: an account or a flight plan never travels unencrypted */
static int IsThisComputer(const wchar_t* host)
{
    return (_wcsicmp(host, L"localhost") == 0) || (wcscmp(host, L"127.0.0.1") == 0) || (wcscmp(host, L"[::1]") == 0) || (wcscmp(host, L"::1") == 0);
}

static void HttpRun(void)
{
    URL_COMPONENTS u;
    wchar_t host[256];
    static wchar_t path[FPF_MAX_URL];       /* one request at a time */
    wchar_t* url = Wide(http.url);
    HINTERNET session = NULL, connect = NULL, request = NULL;
    HCERTSTORE store = NULL;
    PCCERT_CONTEXT cert = NULL;
    DWORD status = 0, size = sizeof(status), disable = WINHTTP_DISABLE_REDIRECTS, once = 1, got = 0;
    int n = 0;

    http.outcome = HTTP_NOT_SENT;
    memset(&u, 0, sizeof(u));
    u.dwStructSize = sizeof(u);
    u.lpszHostName = host;
    u.dwHostNameLength = 256;
    u.lpszUrlPath = path;
    u.dwUrlPathLength = FPF_MAX_URL;
    if ((url == NULL) || !WinHttpCrackUrl(url, 0, 0, &u)) {
        snprintf(http.error, sizeof(http.error), "The service address is not a web address");
        goto done;
    }
    if ((u.nScheme != INTERNET_SCHEME_HTTPS) && !IsThisComputer(host)) {
        snprintf(http.error, sizeof(http.error), "The service address must start with https://");
        goto done;
    }
    session = WinHttpOpen(L"SkyTouch-FPL/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session == NULL) { HttpFail("Connection", GetLastError()); http.outcome = HTTP_NOT_SENT; goto done; }
    WinHttpSetTimeouts(session, 10000, 10000, 15000, 45000);
    WinHttpSetOption(session, WINHTTP_OPTION_CONNECT_RETRIES, &once, sizeof(once));     /* 5 by default: the pilot would wait a minute */
    EnterCriticalSection(&http.lock);
    http.session = session;
    LeaveCriticalSection(&http.lock);
    if (http.bAbort)
        goto done;
    connect = WinHttpConnect(session, host, u.nPort, 0);
    if (connect != NULL)
        request = WinHttpOpenRequest(connect, http.method, path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
            (u.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0);
    if (request == NULL) { HttpFail("Connection", GetLastError()); http.outcome = HTTP_NOT_SENT; goto done; }
    WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable));      /* the account goes to this server only */
    if (http.certificate[0] != 0) {
        wchar_t* subject = Wide(http.certificate);
        store = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0, CERT_SYSTEM_STORE_CURRENT_USER | CERT_STORE_READONLY_FLAG | CERT_STORE_OPEN_EXISTING_FLAG, L"MY");
        if ((store != NULL) && (subject != NULL))
            cert = CertFindCertificateInStore(store, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0, CERT_FIND_SUBJECT_STR_W, subject, NULL);
        free(subject);
        if ((cert == NULL) || !WinHttpSetOption(request, WINHTTP_OPTION_CLIENT_CERT_CONTEXT, (void*)cert, sizeof(CERT_CONTEXT))) {
            snprintf(http.error, sizeof(http.error), "The client certificate was not found in your Windows certificate store");
            goto done;
        }
    }
    if (!WinHttpSendRequest(request, (http.headers != NULL) ? http.headers : WINHTTP_NO_ADDITIONAL_HEADERS, (DWORD)-1, http.body, (DWORD)http.bodyLen, (DWORD)http.bodyLen, 0)) {
        HttpFail("Sending", GetLastError());
        goto done;
    }
    http.outcome = HTTP_UNKNOWN;                /* from here on it may have arrived */
    if (!WinHttpReceiveResponse(request, NULL)) {
        HttpFail("Waiting for the answer", GetLastError());
        http.outcome = HTTP_UNKNOWN;
        goto done;
    }
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    http.status = (int)status;
    while (n < FPF_MAX_REPLY - 1) {
        if (!WinHttpReadData(request, http.reply + n, (DWORD)(FPF_MAX_REPLY - 1 - n), &got)) {
            HttpFail("Reading the answer", GetLastError());
            http.outcome = HTTP_UNKNOWN;
            goto done;
        }
        if (got == 0)
            break;
        n += (int)got;
    }
    http.reply[n] = 0;
    http.outcome = HTTP_ANSWERED;
done:
    EnterCriticalSection(&http.lock);
    http.session = NULL;
    LeaveCriticalSection(&http.lock);
    if (request != NULL) WinHttpCloseHandle(request);
    if (connect != NULL) WinHttpCloseHandle(connect);
    if ((session != NULL) && !http.bAbort) WinHttpCloseHandle(session);     /* aborted: HttpClose closed it */
    if (cert != NULL) CertFreeCertificateContext(cert);
    if (store != NULL) CertCloseStore(store, 0);
    free(url);
    /* the account and the pilot's data do not stay in memory */
    if (http.headers != NULL) { SecureZeroMemory(http.headers, wcslen(http.headers) * sizeof(wchar_t)); free(http.headers); http.headers = NULL; }
    if (http.body != NULL) { SecureZeroMemory(http.body, (size_t)http.bodyLen); free(http.body); http.body = NULL; }
    InterlockedExchange(&http.state, 2);
}

/* the thread holds the library loaded until it has ended, also when SkyTouch frees it first */
static DWORD WINAPI HttpThread(LPVOID module)
{
    HttpRun();
    FreeLibraryAndExitThread((HMODULE)module, 0);
}

static int HttpBusy(void) { return http.state == 1; }

/* 0 = started; else why not (nothing sent) */
static const char* HttpStart(const FpfRequest* r)
{
    HMODULE module = NULL;
    if (http.state == 1)
        return "The plugin is still waiting for an answer";
    if (!http.bLock) { InitializeCriticalSection(&http.lock); http.bLock = 1; }
    if (http.reply == NULL) http.reply = (char*)malloc(FPF_MAX_REPLY);
    http.headers = Wide(BufText(&r->headers));
    http.bodyLen = r->body.n;
    http.body = (char*)malloc((size_t)http.bodyLen + 1);
    if ((http.reply == NULL) || (http.headers == NULL) || (http.body == NULL))
        return "Not enough memory";
    memcpy(http.body, BufText(&r->body), (size_t)http.bodyLen + 1);
    http.reply[0] = 0;
    Copy(http.url, sizeof(http.url), r->url);
    {
        const char* m = (r->method[0] != 0) ? r->method : "POST";
        int i;
        for (i = 0; (m[i] != 0) && (i < 7); i++) http.method[i] = (wchar_t)m[i];
        http.method[i] = 0;
    }
    Copy(http.certificate, sizeof(http.certificate), r->certificate);
    http.status = 0;
    http.error[0] = 0;
    http.bAbort = 0;
    if (http.thread != NULL) { CloseHandle(http.thread); http.thread = NULL; }
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)(void*)&HttpThread, &module))
        return "The request could not be started";
    InterlockedExchange(&http.state, 1);
    http.thread = CreateThread(NULL, 0, HttpThread, module, 0, NULL);
    if (http.thread == NULL) {
        InterlockedExchange(&http.state, 0);
        FreeLibrary(module);
        return "The request could not be started";
    }
    return NULL;
}

/* 1 = an answer (or a failure) came, once */
static int HttpTake(FpfHttpResult* out)
{
    if (InterlockedCompareExchange(&http.state, 0, 2) != 2)
        return 0;
    out->outcome = http.outcome;
    out->status = http.status;
    Copy(out->error, sizeof(out->error), http.error);
    out->reply = http.reply;
    return 1;
}

static void HttpClose(void)
{
    if (http.state == 1) {
        HINTERNET s;
        InterlockedExchange(&http.bAbort, 1);
        EnterCriticalSection(&http.lock);
        s = http.session;
        http.session = NULL;
        LeaveCriticalSection(&http.lock);
        if (s != NULL) WinHttpCloseHandle(s);
        WaitForSingleObject(http.thread, 3000);
    }
    if (http.thread != NULL) { CloseHandle(http.thread); http.thread = NULL; }
    if (http.state != 1) {
        free(http.reply);
        http.reply = NULL;
        InterlockedExchange(&http.state, 0);
    }
}

/* ---- encrypted for this Windows user (DPAPI) ---- */

static int SecretWrite(FILE* f, const char* text)
{
    DATA_BLOB in, out;
    int bOK;
    in.pbData = (BYTE*)text;
    in.cbData = (DWORD)strlen(text);
    if (!CryptProtectData(&in, L"SkyTouch flight plan filing", NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return 0;
    bOK = fwrite(out.pbData, 1, out.cbData, f) == out.cbData;
    LocalFree(out.pbData);
    return bOK;
}

static int SecretRead(FILE* f, char* text, int size)
{
    BYTE data[4096];
    DATA_BLOB in, out;
    text[0] = 0;
    in.pbData = data;
    in.cbData = (DWORD)fread(data, 1, sizeof(data), f);
    if ((in.cbData == 0) || !CryptUnprotectData(&in, NULL, NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return 0;
    if ((int)out.cbData < size) {
        memcpy(text, out.pbData, out.cbData);
        text[out.cbData] = 0;
    }
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return text[0] != 0;
}

static void Wipe(char* s, int size) { SecureZeroMemory(s, (size_t)size); }

static void RandomBytes(unsigned char* out, int n)
{
    BCryptGenRandom(NULL, out, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
}

static FILE* OpenKept(const char* folder, const char* name, const char* mode)
{
    char path[1200];
    FILE* f = NULL;
    wchar_t* p;
    wchar_t* m;
    if ((folder == NULL) || (folder[0] == 0))
        return NULL;
    snprintf(path, sizeof(path), "%s\\%s", folder, name);
    p = Wide(path);
    m = Wide(mode);
    if ((p != NULL) && (m != NULL))
        f = _wfopen(p, m);
    free(p);
    free(m);
    return f;
}

static void DeleteKept(const char* folder, const char* name)
{
    char path[1200];
    wchar_t* p;
    if ((folder == NULL) || (folder[0] == 0))
        return;
    snprintf(path, sizeof(path), "%s\\%s", folder, name);
    p = Wide(path);
    if (p != NULL)
        DeleteFileW(p);
    free(p);
}

#else   /* Android, WebAssembly: no sending, so no account either */
#define FPF_CAN_SEND 0

static int HttpBusy(void) { return 0; }
static const char* HttpStart(const FpfRequest* r) { (void)r; return "This build does not send: copy the flight plan"; }
static int HttpTake(FpfHttpResult* out) { (void)out; return 0; }
static void HttpClose(void) { }
static int SecretWrite(FILE* f, const char* text) { (void)f; (void)text; return 0; }
static int SecretRead(FILE* f, char* text, int size) { (void)f; (void)size; text[0] = 0; return 0; }
static void Wipe(char* s, int size) { volatile char* p = s; while (size-- > 0) *p++ = 0; }

#include <unistd.h>
static void RandomBytes(unsigned char* out, int n) { arc4random_buf(out, (size_t)n); }

static FILE* OpenKept(const char* folder, const char* name, const char* mode)
{
    char path[1200];
    if ((folder == NULL) || (folder[0] == 0))
        return NULL;                /* WebAssembly has no files */
    snprintf(path, sizeof(path), "%s/%s", folder, name);
    return fopen(path, mode);
}

static void DeleteKept(const char* folder, const char* name)
{
    char path[1200];
    if ((folder == NULL) || (folder[0] == 0))
        return;
    snprintf(path, sizeof(path), "%s/%s", folder, name);
    remove(path);
}
#endif

/* a random UUID, version 4: "xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx" */
static void Uuid(char out[40])
{
    unsigned char b[16];
    RandomBytes(b, 16);
    b[6] = (unsigned char)((b[6] & 0x0F) | 0x40);
    b[8] = (unsigned char)((b[8] & 0x3F) | 0x80);
    snprintf(out, 40, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
        b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

#endif
