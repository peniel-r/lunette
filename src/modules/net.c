#include "base/wide.h"
#include "kernel/job.h"
#include "modules/modules.h"

#include <windows.h>

#include <shlwapi.h>
#include <winhttp.h>

constexpr size_t URL_MAX       = 8'000;
constexpr size_t BODY_MAX      = 64 << 20;
constexpr size_t HEADERS_MAX   = 256 << 10; // Of an answer
constexpr size_t HOST_MAX      = 253;
constexpr int    REDIRECTS_MAX = 10;
constexpr DWORD  PIECE         = 64 << 10;
constexpr double TIMEOUT       = 30; // Seconds, unless the app says something else

static const char HTTP[] = "net.http";

// ---- Which hosts an app may ask

typedef struct {
    bool     is_secure, any_below; // "*.example.com"
    Text     host;
    uint16_t port;
} Origin;

static bool is_host(Text host) {
    bool ok = host.length > 0 && host.length <= HOST_MAX && host.data[0] != '.' && host.data[host.length - 1] != '.';
    for (size_t i = 0; i < host.length && ok; i++) {
        char c = host.data[i];
        ok     = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                 (c == '.' && host.data[i - 1] != '.');
    }
    return ok;
}

static Text cut_front(Text text, size_t count) {
    return (Text){ text.data + count, text.length - count };
}

// Both "https://host:port" and "host:port". What follows the port must be cut off before
static bool parse_origin(Text text, bool with_scheme, Origin *origin) {
    bool is_plain = text_starts_with(text, "http://"), has_scheme = is_plain || text_starts_with(text, "https://");
    if (with_scheme && !has_scheme) {
        return false;
    }
    text              = cut_front(text, is_plain ? 7 : has_scheme ? 8 : 0);
    *origin           = (Origin){ .is_secure = !is_plain, .host = text, .port = is_plain ? 80 : 443 };
    const char *colon = text.length > 0 ? memchr(text.data, ':', text.length) : nullptr;
    if (colon != nullptr) {
        uint32_t port       = 0;
        origin->host.length = (size_t)(colon - text.data);
        Text digits         = cut_front(text, origin->host.length + 1);
        for (size_t i = 0; i < digits.length && port <= UINT16_MAX; i++) {
            port = digits.data[i] >= '0' && digits.data[i] <= '9' ? port * 10 + (uint32_t)(digits.data[i] - '0')
                                                                  : UINT32_MAX / 16;
        }
        if (port == 0 || port > UINT16_MAX) {
            return false;
        }
        origin->port = (uint16_t)port;
    }
    if (!with_scheme && text_starts_with(origin->host, "*.")) {
        origin->any_below = true;
        origin->host      = cut_front(origin->host, 2);
    }
    return is_host(origin->host);
}

static bool check_origin(Text value, Error *error) {
    Origin origin;
    return parse_origin(value, false, &origin) || error_set(error, "invalid", "check",
                                                            "'%s' is no host such as api.example.com, *.example.com or "
                                                            "http://localhost:8080",
                                                            value.data);
}

static bool same_host(Text a, Text b) {
    return a.length == b.length && _strnicmp(a.data, b.data, a.length) == 0;
}

static bool same_origin(const Origin *a, const Origin *b) {
    return a->is_secure == b->is_secure && a->port == b->port && same_host(a->host, b->host);
}

static bool covers(const Origin *granted, const Origin *origin) {
    Text host = origin->host;
    if (granted->any_below && host.length > granted->host.length + 1) {
        size_t front = host.length - granted->host.length;
        host         = host.data[front - 1] == '.' ? cut_front(host, front) : (Text){};
    } else if (granted->any_below) {
        return false;
    }
    return granted->is_secure == origin->is_secure && granted->port == origin->port && same_host(host, granted->host);
}

// ---- One request

typedef struct {
    Job          job;
    const Grant *grant;
    Text         url, method, body;
    const Value *headers; // name, value, name, value
    size_t       header_count;
    double       timeout;
    uint64_t     deadline;

    // Shared with the threads of Windows
    HANDLE   answered, closed;
    uint32_t error;
    uint32_t count; // Of bytes that were read
} Fetch;

typedef struct {
    Text   url;
    Origin origin;
    Text   path; // With what follows a question mark
} Address;

// Only what may stand in a URL as it is. So nobody can disagree with us about where the host ends
static bool parse_address(Fetch *fetch, Text url, Address *address) {
    bool ok = url.length <= URL_MAX;
    for (size_t i = 0; i < url.length && ok; i++) {
        ok = url.data[i] > ' ' && url.data[i] < 127 && strchr("\"<>\\^`{|}", url.data[i]) == nullptr;
    }
    const char *fragment = ok && url.length > 0 ? memchr(url.data, '#', url.length) : nullptr;
    url.length           = fragment != nullptr ? (size_t)(fragment - url.data) : url.length;
    size_t start = text_starts_with(url, "http://") ? 7 : 8, end = start;
    while (end < url.length && url.data[end] != '/' && url.data[end] != '?') {
        end++;
    }
    *address = (Address){ .url = url };
    if (!ok || url.length < start || !parse_origin((Text){ url.data, end }, true, &address->origin)) {
        return job_fail(&fetch->job, "invalid", "fetch",
                        "a URL must start with https:// or http:// and a host, have %%20 for spaces and the like, and "
                        "no name or password");
    }
    address->path = cut_front(url, end);
    return true;
}

static bool may_ask(Fetch *fetch, const Origin *origin) {
    const Grant *grant = fetch->grant;
    bool         may   = grant != nullptr && grant->is_all;
    for (size_t i = 0; grant != nullptr && i < grant->count && !may; i++) {
        Origin granted;
        may = parse_origin(grant->values[i], false, &granted) && covers(&granted, origin);
    }
    return may ||
           job_fail(&fetch->job, "denied", "fetch", "'%s' in app.toml does not list %s%.*s:%u", HTTP,
                    origin->is_secure ? "" : "http://", (int)origin->host.length, origin->host.data, origin->port);
}

static void CALLBACK note(HINTERNET, DWORD_PTR context, DWORD status, void *information, DWORD length) {
    Fetch *fetch = (Fetch *)context;
    if (fetch == nullptr) {
        return;
    }
    switch (status) {
        case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING: // The last call for this request
            SetEvent(fetch->closed);
            return;
        case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
            fetch->error = ((const WINHTTP_ASYNC_RESULT *)information)->dwError;
            break;
        case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
            fetch->count = length;
            break;
        case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
        case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
            break;
        default:
            return;
    }
    SetEvent(fetch->answered);
}

static bool fail_http(Fetch *fetch, uint32_t os) {
    static const struct {
        uint32_t    os;
        const char *code, *message;
    } KNOWN[] = {
        { ERROR_WINHTTP_NAME_NOT_RESOLVED, "not_found", "there is no host with this name, or no network" },
        { ERROR_WINHTTP_CANNOT_CONNECT, "refused", "the host does not accept the connection" },
        { ERROR_WINHTTP_CONNECTION_ERROR, "closed", "the connection ended too early" },
        { ERROR_WINHTTP_TIMEOUT, "timeout", "the host did not answer in time" },
        { ERROR_WINHTTP_SECURE_FAILURE, "insecure", "the certificate of the host is not valid" },
        { ERROR_WINHTTP_INVALID_SERVER_RESPONSE, "invalid", "the host did not answer as HTTP" },
        { ERROR_WINHTTP_HEADER_SIZE_OVERFLOW, "too_large", "the headers of the answer are too long" },
    };
    for (size_t i = 0; i < sizeof(KNOWN) / sizeof(KNOWN[0]); i++) {
        if (KNOWN[i].os == os) {
            job_fail(&fetch->job, KNOWN[i].code, "fetch", "%s", KNOWN[i].message);
            fetch->job.error.os = os;
            return false;
        }
    }
    if (os >= WINHTTP_ERROR_BASE && os <= WINHTTP_ERROR_LAST) { // Windows keeps their texts elsewhere
        job_fail(&fetch->job, "failed", "fetch", "WinHTTP error %u", os);
        fetch->job.error.os = os;
        return false;
    }
    return job_fail_os(&fetch->job, "fetch", os);
}

// After every function that ends later. `started` is what it returned
static bool await(Fetch *fetch, BOOL started) {
    if (!started) {
        return fail_http(fetch, GetLastError());
    }
    HANDLE   handles[] = { fetch->job.stop, fetch->answered };
    uint64_t now       = GetTickCount64();
    DWORD    wait      = fetch->deadline > now ? (DWORD)(fetch->deadline - now) : 0;
    switch (WaitForMultipleObjects(2, handles, FALSE, wait)) {
        case WAIT_OBJECT_0:
            return job_fail(&fetch->job, "cancelled", "fetch", "nobody waits for it");
        case WAIT_OBJECT_0 + 1:
            return fetch->error == 0 || fail_http(fetch, fetch->error);
        default:
            return job_fail(&fetch->job, "timeout", "fetch", "there was no whole answer within %g seconds",
                            fetch->timeout);
    }
}

// One for the process, which keeps connections open for the next request
static HINTERNET session(void) {
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    static HINTERNET shared;
    BOOL             pending;
    if (InitOnceBeginInitialize(&once, 0, &pending, nullptr) && pending) {
        shared = WinHttpOpen(L"Lunette", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                             WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
        if (shared != nullptr) {
            WinHttpSetStatusCallback(shared, note,
                                     WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0);
        }
        DWORD os = GetLastError();
        InitOnceComplete(&once, shared != nullptr ? 0 : INIT_ONCE_INIT_FAILED, nullptr);
        SetLastError(os);
    }
    return shared;
}

// Those that say how to answer. All others could have secrets, which must not reach another host by a redirect
static bool may_travel(Text name) {
    static const char *const NAMES[] = { "accept", "accept-language", "user-agent" };
    bool                     may     = false;
    for (size_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); i++) {
        may = may || same_host(name, text_of(NAMES[i]));
    }
    return may;
}

static bool add_headers(Fetch *fetch, HINTERNET request, bool is_elsewhere, bool has_body) {
    bool ok = true;
    for (size_t i = 0; i < fetch->header_count && ok; i += 2) {
        Text name = fetch->headers[i].text, value = fetch->headers[i + 1].text;
        bool about_body = name.length > 8 && _strnicmp(name.data, "content-", 8) == 0;
        if ((is_elsewhere && !may_travel(name)) || (about_body && !has_body)) {
            continue;
        }
        const wchar_t *wide_name = job_wide(&fetch->job, name), *wide_value = job_wide(&fetch->job, value);
        const wchar_t *line = wide_name != nullptr && wide_value != nullptr
                                  ? wide_format(&fetch->job.arena, L"%ls: %ls", wide_name, wide_value)
                                  : nullptr;
        ok = line != nullptr ? WinHttpAddRequestHeaders(request, line, (DWORD)-1,
                                                        WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE) ||
                                   fail_http(fetch, GetLastError())
                             : job_fail(&fetch->job, "no_memory", "fetch", "no memory for the headers");
    }
    return ok;
}

static bool set_options(Fetch *fetch, HINTERNET request) {
    // Redirects are followed by us, because each host has to be allowed. Cookies would mix the requests of an app, and
    // the name and password of the user are for nobody
    DWORD     off     = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    DWORD     unpack  = WINHTTP_DECOMPRESSION_FLAG_GZIP; // Its deflate fails with the header that servers send
    DWORD     headers = HEADERS_MAX;
    DWORD_PTR context = (DWORD_PTR)fetch;
    int       wait_ms = (int)(fetch->timeout * 1000) + 1000; // Our own limit comes first
    bool      ok      = WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof(off)) &&
                        WinHttpSetOption(request, WINHTTP_OPTION_MAX_RESPONSE_HEADER_SIZE, &headers, sizeof(headers)) &&
                        WinHttpSetTimeouts(request, wait_ms, wait_ms, wait_ms, wait_ms) &&
                        WinHttpSetOption(request, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context));
    WinHttpSetOption(request, WINHTTP_OPTION_DECOMPRESSION, &unpack, sizeof(unpack)); // Does without, if it cannot
    return ok || fail_http(fetch, GetLastError());
}

// nullptr if there is none, or no memory
static wchar_t *query(Fetch *fetch, HINTERNET request, DWORD what) {
    DWORD size = 0;
    WinHttpQueryHeaders(request, what, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER, &size,
                        WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
        return nullptr;
    }
    wchar_t *text = job_push(&fetch->job, size + sizeof(wchar_t), alignof(wchar_t));
    bool ok = text != nullptr &&
              WinHttpQueryHeaders(request, what, WINHTTP_HEADER_NAME_BY_INDEX, text, &size, WINHTTP_NO_HEADER_INDEX);
    return ok ? text : nullptr;
}

static bool read_body(Fetch *fetch, HINTERNET request, size_t *length) {
    size_t have = 0;
    *length     = 0;
    for (;;) {
        if (*length + PIECE > have) {
            have = have == 0 ? PIECE * 4 : have * 2;
            if (!job_grow(&fetch->job, have)) {
                return false;
            }
        }
        ResetEvent(fetch->answered);
        if (!await(fetch, WinHttpReadData(request, fetch->job.block + *length, PIECE, nullptr))) {
            return false;
        }
        if (fetch->count == 0) {
            return true;
        }
        *length += fetch->count;
        if (*length > BODY_MAX) {
            return job_fail(&fetch->job, "too_large", "fetch", "the answer has more than %zu MB", BODY_MAX >> 20);
        }
    }
}

// "Name: value" on each line after the first, in lower case. Lines with the same name are joined
static bool read_headers(Fetch *fetch, HINTERNET request, Value *result) {
    const wchar_t *raw = query(fetch, request, WINHTTP_QUERY_RAW_HEADERS_CRLF);
    if (raw == nullptr) {
        return job_fail(&fetch->job, "invalid", "fetch", "the answer has no headers");
    }
    Text   rest  = job_text(&fetch->job, raw, wcslen(raw));
    size_t lines = 0, count = 0;
    for (size_t i = 0; i < rest.length; i++) {
        lines += rest.data[i] == '\n';
    }
    Value *entries = job_values(&fetch->job, (lines + 1) * 2);
    if (entries == nullptr || rest.data == nullptr) {
        return false;
    }
    text_cut(&rest, '\n');
    while (rest.length > 0) {
        Text line = text_cut(&rest, '\n');
        line.length -= line.length > 0 && line.data[line.length - 1] == '\r';
        bool has_value = line.length > 0 && memchr(line.data, ':', line.length) != nullptr;
        Text name      = text_cut(&line, ':');
        if (!has_value || name.length == 0) {
            continue;
        }
        for (size_t i = 0; i < name.length; i++) { // In memory of the job
            char *c = (char *)name.data + i;
            *c      = *c >= 'A' && *c <= 'Z' ? (char)(*c + 32) : *c;
        }
        Text   value = text_trim(line);
        size_t i     = 0;
        while (i < count && !text_same(entries[i].text, name)) {
            i += 2;
        }
        if (i < count) {
            Text  old    = entries[i + 1].text;
            char *joined = job_push(&fetch->job, old.length + value.length + 2, 1);
            if (joined == nullptr) {
                return false;
            }
            memcpy(joined, old.data, old.length);
            memcpy(joined + old.length, ", ", 2);
            memcpy(joined + old.length + 2, value.data, value.length);
            value = (Text){ joined, old.length + 2 + value.length };
        }
        entries[i]     = value_text(name);
        entries[i + 1] = value_text(value);
        count += i == count ? 2 : 0;
    }
    *result = value_list(VALUE_MAP, entries, count);
    return true;
}

// How long the body has to be, or 0 if that is not certain: WinHTTP unpacks a body, but leaves the length as it was
static size_t promised_length(const Value *headers) {
    size_t length = 0;
    for (size_t i = 0; i < headers->list.count; i += 2) {
        Text name = headers->list.items[i].text, value = headers->list.items[i + 1].text;
        if (text_equals(name, "content-encoding") || text_equals(name, "transfer-encoding")) {
            return 0;
        }
        for (size_t j = 0; text_equals(name, "content-length") && j < value.length; j++) {
            bool is_digit = value.data[j] >= '0' && value.data[j] <= '9';
            if (!is_digit || length > BODY_MAX) {
                return 0;
            }
            length = length * 10 + (size_t)(value.data[j] - '0');
        }
    }
    return length;
}

static bool is_redirect(DWORD status) {
    return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

// `next` becomes the URL of a redirect, if there is one
static bool ask(Fetch *fetch, HINTERNET request, const Address *address, bool is_elsewhere, Text *next) {
    DWORD status = 0, size = sizeof(status);
    if (!set_options(fetch, request) || !add_headers(fetch, request, is_elsewhere, fetch->body.length > 0)) {
        return false;
    }
    ResetEvent(fetch->answered);
    DWORD length = (DWORD)fetch->body.length;
    if (!await(fetch, WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                         length > 0 ? (void *)fetch->body.data : WINHTTP_NO_REQUEST_DATA, length,
                                         length, (DWORD_PTR)fetch))) {
        return false;
    }
    ResetEvent(fetch->answered);
    if (!await(fetch, WinHttpReceiveResponse(request, nullptr))) {
        return false;
    }
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) {
        return fail_http(fetch, GetLastError());
    }
    const wchar_t *location = is_redirect(status) ? query(fetch, request, WINHTTP_QUERY_LOCATION) : nullptr;
    if (location != nullptr) {
        wchar_t       *full = job_push(&fetch->job, (URL_MAX + 1) * sizeof(wchar_t), alignof(wchar_t));
        const wchar_t *base = job_wide(&fetch->job, address->url);
        DWORD          cap  = URL_MAX + 1;
        if (full == nullptr || base == nullptr ||
            FAILED(UrlCombineW(base, location, full, &cap, URL_ESCAPE_SPACES_ONLY))) {
            return job_fail(&fetch->job, "invalid", "fetch", "the host redirects to something that is no URL");
        }
        *next = job_text(&fetch->job, full, cap);
        if (status == 303 || ((status == 301 || status == 302) && text_equals(fetch->method, "POST"))) {
            fetch->method = text_of("GET");
            fetch->body   = (Text){};
        }
        return next->data != nullptr;
    }
    Value *fields = job_values(&fetch->job, 5);
    size_t body;
    if (fields == nullptr || !read_headers(fetch, request, &fields[3]) || !read_body(fetch, request, &body)) {
        return false;
    }
    if (body < promised_length(&fields[3]) && !text_equals(fetch->method, "HEAD") && status != 304) {
        return fail_http(fetch, ERROR_WINHTTP_CONNECTION_ERROR); // WinHTTP does not mind
    }
    fields[0]         = value_integer(status);
    fields[1]         = value_boolean(status >= 200 && status <= 299);
    fields[2]         = value_text(address->url);
    fields[4]         = job_take_block(&fetch->job, body);
    fetch->job.result = value_list(VALUE_RECORD, fields, 5);
    return true;
}

static bool visit(Fetch *fetch, const Address *address, bool is_elsewhere, Text *next) {
    HINTERNET      all  = session();
    Text           path = address->path.length > 0 ? address->path : text_of("/");
    const wchar_t *host = job_wide(&fetch->job, address->origin.host), *wide_path = job_wide(&fetch->job, path);
    const wchar_t *method = job_wide(&fetch->job, fetch->method);
    if (host == nullptr || wide_path == nullptr || method == nullptr) {
        return false;
    }
    if (path.data[0] == '?') {
        wide_path = wide_format(&fetch->job.arena, L"/%ls", wide_path);
    }
    HINTERNET server  = all != nullptr ? WinHttpConnect(all, host, address->origin.port, 0) : nullptr;
    DWORD     flags   = WINHTTP_FLAG_ESCAPE_DISABLE | (address->origin.is_secure ? WINHTTP_FLAG_SECURE : 0);
    HINTERNET request = server != nullptr && wide_path != nullptr
                            ? WinHttpOpenRequest(server, method, wide_path, nullptr, WINHTTP_NO_REFERER,
                                                 WINHTTP_DEFAULT_ACCEPT_TYPES, flags)
                            : nullptr;
    bool      ok      = false;
    if (request != nullptr) {
        // Without the context, nobody would tell us when the request is gone
        DWORD_PTR context = (DWORD_PTR)fetch;
        bool      is_ours = WinHttpSetOption(request, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context));
        ok = is_ours ? ask(fetch, request, address, is_elsewhere, next) : fail_http(fetch, GetLastError());
        ResetEvent(fetch->closed);
        WinHttpCloseHandle(request);
        if (is_ours) {
            WaitForSingleObject(fetch->closed, INFINITE); // Until then Windows may write to our memory
        }
    } else {
        fail_http(fetch, GetLastError());
    }
    if (server != nullptr) {
        WinHttpCloseHandle(server);
    }
    return ok;
}

static void fetch_work(Job *job) {
    Fetch *fetch    = (Fetch *)job;
    Text   url      = fetch->url;
    Origin first    = {};
    fetch->answered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    fetch->closed   = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    fetch->deadline = GetTickCount64() + (uint64_t)(fetch->timeout * 1000);
    bool ok = (fetch->answered != nullptr && fetch->closed != nullptr) || job_fail_os(job, "fetch", GetLastError());
    for (int i = 0; ok && url.data != nullptr; i++) {
        Address address;
        Text    next = {};
        if (i > REDIRECTS_MAX) {
            job_fail(job, "invalid", "fetch", "the host redirects more than %d times", REDIRECTS_MAX);
            break;
        }
        bool was_secure = i > 0 && first.is_secure;
        ok              = parse_address(fetch, url, &address) && may_ask(fetch, &address.origin);
        first           = i == 0 ? address.origin : first;
        if (ok && was_secure && !address.origin.is_secure) {
            ok = job_fail(job, "insecure", "fetch", "the host redirects from https to http");
        }
        ok  = ok && visit(fetch, &address, i > 0 && !same_origin(&first, &address.origin), &next);
        url = next;
    }
    if (fetch->answered != nullptr) {
        CloseHandle(fetch->answered);
    }
    if (fetch->closed != nullptr) {
        CloseHandle(fetch->closed);
    }
}

// ---- Functions

static bool is_token(Text text) {
    bool ok = text.length > 0 && text.length <= 200;
    for (size_t i = 0; i < text.length && ok; i++) {
        char c = text.data[i];
        ok     = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                 (c != 0 && strchr("!#$%&'*+-.^_`|~", c) != nullptr);
    }
    return ok;
}

// A line break would start another header, or another request. Beyond ASCII, WinHTTP would change it
static bool is_header_value(Text text) {
    bool ok = text.length <= 16'000;
    for (size_t i = 0; i < text.length && ok; i++) {
        ok = (text.data[i] >= ' ' && text.data[i] < 127) || text.data[i] == '\t';
    }
    return ok;
}

enum { OPTION_METHOD, OPTION_HEADERS, OPTION_BODY, OPTION_TIMEOUT };

static bool read_headers_option(Call *call, const Value *headers) {
    for (size_t i = 0; i < headers->list.count; i += 2) {
        Text name = headers->list.items[i].text;
        if (!is_token(name) || !is_header_value(headers->list.items[i + 1].text)) {
            call_misuse(call, "%.*s is no header, or its value has a line break or something else than ASCII",
                        name.length < 50 ? (int)name.length : 50, name.data);
            return false;
        }
        static const char *const OURS[] = { "host", "content-length", "transfer-encoding", "connection" };
        for (size_t j = 0; j < sizeof(OURS) / sizeof(OURS[0]); j++) {
            if (same_host(name, text_of(OURS[j]))) {
                call_misuse(call, "the header %s is set by Lunette", OURS[j]);
                return false;
            }
        }
    }
    return true;
}

static CallStatus net_fetch(Call *call) {
    Value        none[4] = {};
    const Value *option  = call->arguments[1].kind != VALUE_NONE ? call->arguments[1].list.items : none;
    Text         method  = option[OPTION_METHOD].kind != VALUE_NONE ? option[OPTION_METHOD].text : text_of("GET");
    double       timeout = option[OPTION_TIMEOUT].kind != VALUE_NONE ? option[OPTION_TIMEOUT].number : TIMEOUT;
    if (!is_token(method) || text_equals(method, "CONNECT") || text_equals(method, "TRACE")) {
        return call_misuse(call, "%.*s is no method", method.length < 50 ? (int)method.length : 50, method.data);
    }
    if (!(timeout > 0 && timeout <= 3600)) {
        return call_misuse(call, "timeout must be more than 0 and at most 3600 seconds");
    }
    if (option[OPTION_HEADERS].kind != VALUE_NONE && !read_headers_option(call, &option[OPTION_HEADERS])) {
        return CALL_MISUSE;
    }
    Fetch *fetch = job_create(call, sizeof(*fetch), fetch_work);
    if (fetch != nullptr) {
        fetch->grant   = app_grant(call->app, HTTP);
        fetch->timeout = timeout;
        fetch->url     = job_copy(&fetch->job, call->arguments[0].text);
        fetch->method  = job_copy(&fetch->job, method);
        fetch->body =
            option[OPTION_BODY].kind != VALUE_NONE ? job_copy(&fetch->job, option[OPTION_BODY].text) : (Text){};
        size_t count   = option[OPTION_HEADERS].kind != VALUE_NONE ? option[OPTION_HEADERS].list.count : 0;
        Value *headers = job_values(&fetch->job, count);
        for (size_t i = 0; i < count && headers != nullptr; i++) {
            headers[i] = value_text(job_copy(&fetch->job, option[OPTION_HEADERS].list.items[i].text));
        }
        fetch->headers      = headers;
        fetch->header_count = count;
    }
    return job_start(call, fetch != nullptr ? &fetch->job : nullptr);
}

static const Function FUNCTIONS[] = {
    { "fetch", net_fetch, "url: string, options?: FetchOptions", "later Response | error", nullptr,
      "Asks a web server. `net.http` in app.toml has to list its host. An answer such as 404 is no error: see `ok`. "
      "Redirects are followed if their hosts are listed too." },
};
static const RecordType RECORDS[] = {
    { "FetchOptions", "method?: string, headers?: string{}, body?: string, timeout?: number",
      "`method` is GET unless you set it. `timeout` is for everything together, 30 seconds unless you set it." },
    { "Response", "status: integer, ok: boolean, url: string, headers: string{}, body: string",
      "`ok` is true for a status from 200 to 299. `url` is where the answer came from in the end. The names of "
      "`headers` are in lower case. `body` can have up to 64 MB." },
    {},
};
static const Scope SCOPES[] = {
    { HTTP, check_origin,
      "hosts, such as `api.example.com`, `*.example.com` for all below it, `example.com:8443`, or "
      "`http://localhost:8080` "
      "for one without encryption" },
    {},
};

const Module NET_MODULE = {
    .name           = "net",
    .help           = "The web.",
    .records        = RECORDS,
    .scopes         = SCOPES,
    .functions      = FUNCTIONS,
    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]),
};
