// The module net, against a server of our own on this PC
#include <winsock2.h>

#include "script_test.h"

#include <ws2tcpip.h>

// ---- A server that answers by what the path says

static uint16_t      g_ports[2]; // The same server, but another origin
static volatile LONG g_connections;

static void answer(SOCKET client, const char *format, ...) {
    static __thread char text[20'000];
    va_list              arguments;
    va_start(arguments, format);
    int length = vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    static const char CLOSE[] = "Connection: close\r\n"; // Or the client would use the connection again
    char             *line    = strncmp(text, "HTTP/1.1 ", 9) == 0 ? strstr(text, "\r\n") + 2 : nullptr;
    if (line != nullptr) {
        memmove(line + sizeof(CLOSE) - 1, line, (size_t)(text + length - line));
        memcpy(line, CLOSE, sizeof(CLOSE) - 1);
        length += (int)sizeof(CLOSE) - 1;
    }
    send(client, text, length, 0);
}

static void answer_text(SOCKET client, const char *text) {
    answer(client, "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\nX-Test: a\r\nx-test: b\r\nEmpty:\r\n\r\n%s", strlen(text),
           text);
}

static bool goes_to(const char *request, const char *path) {
    const char *found = strchr(request, ' ');
    return found != nullptr && strncmp(found + 1, path, strlen(path)) == 0;
}

static void serve(SOCKET client, char *request, size_t length, size_t cap) {
    static char big[1 << 20];
    const char *end  = strstr(request, "\r\n\r\n");
    const char *have = strstr(request, "Content-Length: ");
    size_t      body = have != nullptr && have < end ? strtoul(have + 16, nullptr, 10) : 0;
    size_t      all  = (size_t)(end - request) + 4 + body;
    while (length < all && length < cap) {
        int more = recv(client, request + length, (int)(cap - length), 0);
        if (more <= 0) {
            return;
        }
        length += (size_t)more;
    }
    request[length] = 0;
    if (goes_to(request, "/echo")) {
        answer_text(client, request);
    } else if (goes_to(request, "/zeros")) {
        send(client, "HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\na\0b", 41 + 3, 0);
    } else if (goes_to(request, "/packed")) {
        static const unsigned char PACKED[] = { 31,  139, 8,   0,   0,  0,  0,   0,   0,  255, 43, 205, 43,  72, 76,
                                                206, 78,  77,  81,  40, 29, 101, 140, 50, 70,  25, 163, 140, 81, 198,
                                                40,  35,  111, 196, 49, 0,  235, 27,  9,  34,  8,  7,   0,   0 };
        answer(client, "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nContent-Length: %zu\r\n\r\n", sizeof(PACKED));
        send(client, (const char *)PACKED, sizeof(PACKED), 0);
    } else if (goes_to(request, "/chosen")) { // As servers do that like deflate better, with the header of zlib
        static const unsigned char DEFLATED[] = { 120, 156, 43,  205, 43, 72, 76,  206, 78, 77,
                                                  81,  40,  197, 96,  0,  0,  148, 35,  10, 66 };
        if (strstr(request, "deflate") != nullptr) {
            answer(client, "HTTP/1.1 200 OK\r\nContent-Encoding: deflate\r\nContent-Length: %zu\r\n\r\n",
                   sizeof(DEFLATED));
            send(client, (const char *)DEFLATED, sizeof(DEFLATED), 0);
        } else {
            answer_text(client, strstr(request, "gzip") != nullptr ? "gzip is asked for" : "nothing is");
        }
    } else if (goes_to(request, "/missing")) {
        answer(client, "HTTP/1.1 404 Not Found\r\nContent-Length: 4\r\n\r\ngone");
    } else if (goes_to(request, "/empty")) {
        answer(client, "HTTP/1.1 204 No Content\r\n\r\n");
    } else if (goes_to(request, "/chunks")) {
        answer(client, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n");
        Sleep(50);
        answer(client, "2\r\nde\r\n0\r\n\r\n");
    } else if (goes_to(request, "/big")) {
        answer(client, "HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n", 5 << 20);
        for (int i = 0; i < 5; i++) {
            i = strncmp(request, "HEAD", 4) == 0 ? 5 : i;
            send(client, big, i < 5 ? sizeof(big) : 0, 0);
        }
    } else if (goes_to(request, "/endless")) {
        answer(client, "HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n", 200 << 20);
        while (send(client, big, sizeof(big), 0) > 0) {}
    } else if (goes_to(request, "/slow")) {
        answer(client, "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\nabc");
        Sleep(3'000);
    } else if (goes_to(request, "/silent")) {
        Sleep(3'000);
    } else if (goes_to(request, "/cut")) {
        answer(client, "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\nabc");
    } else if (goes_to(request, "/nonsense")) {
        answer(client, "what?\r\n\r\n");
    } else if (goes_to(request, "/loop")) {
        answer(client, "HTTP/1.1 302 Found\r\nLocation: /loop\r\nContent-Length: 0\r\n\r\n");
    } else if (goes_to(request, "/near")) {
        answer(client, "HTTP/1.1 302 Found\r\nLocation: echo?q=1\r\nContent-Length: 0\r\n\r\n");
    } else if (goes_to(request, "/keep")) {
        answer(client, "HTTP/1.1 307 Temporary Redirect\r\nLocation: /echo\r\nContent-Length: 0\r\n\r\n");
    } else if (goes_to(request, "/far")) {
        answer(client, "HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1:%u/echo\r\nContent-Length: 0\r\n\r\n",
               g_ports[1]);
    } else if (goes_to(request, "/out")) {
        answer(client, "HTTP/1.1 302 Found\r\nLocation: http://localhost:%u/echo\r\nContent-Length: 0\r\n\r\n",
               g_ports[0]);
    } else if (goes_to(request, "/file")) {
        answer(client, "HTTP/1.1 302 Found\r\nLocation: file:///C:/Windows/win.ini\r\nContent-Length: 0\r\n\r\n");
    } else if (goes_to(request, "/login")) {
        answer(client,
               "HTTP/1.1 401 Unauthorized\r\nWWW-Authenticate: NTLM\r\nSet-Cookie: a=b\r\nContent-Length: 0\r\n\r\n");
    } else {
        answer_text(client, "home");
    }
}

static DWORD WINAPI talk(void *user) {
    SOCKET client = (SOCKET)user;
    size_t cap = 4 << 20, length = 0;
    char  *request = calloc(1, cap + 1);
    InterlockedIncrement(&g_connections);
    for (int more; (more = recv(client, request + length, (int)(cap - length), 0)) > 0;) {
        length += (size_t)more;
        request[length] = 0;
        if (strstr(request, "\r\n\r\n") != nullptr) {
            serve(client, request, length, cap);
            break; // One answer for each connection
        }
    }
    shutdown(client, SD_SEND);
    char ignored[1000];
    while (recv(client, ignored, sizeof(ignored), 0) > 0) {}
    closesocket(client);
    free(request);
    return 0;
}

static DWORD WINAPI listen_for_ever(void *user) {
    for (SOCKET client; (client = accept((SOCKET)user, nullptr, nullptr)) != INVALID_SOCKET;) {
        CloseHandle(CreateThread(nullptr, 0, talk, (void *)client, 0, nullptr));
    }
    return 0;
}

static bool start_server(uint16_t *port) {
    SOCKET             server  = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    struct sockaddr_in address = { .sin_family = AF_INET, .sin_addr = { .s_addr = htonl(INADDR_LOOPBACK) } };
    int                size    = sizeof(address);
    bool               ok = bind(server, (struct sockaddr *)&address, size) == 0 && listen(server, SOMAXCONN) == 0 &&
                            getsockname(server, (struct sockaddr *)&address, &size) == 0;
    *port                 = ntohs(address.sin_port);
    CloseHandle(CreateThread(nullptr, 0, listen_for_ever, (void *)server, 0, nullptr));
    return ok;
}

// ---- Scripts. URL is the server

#define FAILS(call, code) "do local v, e = " call " assert(v == nil and e.code == '" code "', tostring(e or v)) end\n"

static const Script SCRIPTS[] = {
    { "an answer",
      "local r = assert(net.fetch(URL)) assert(r.status == 200 and r.ok and r.body == 'home' and r.url == URL)\n"
      "assert(r.headers['content-length'] == '4' and r.headers['x-test'] == 'a, b' and r.headers.empty == '')",
      nullptr },
    { "path, method, headers and body arrive",
      "local r = assert(net.fetch(URL .. '/echo/%20x?a=b&c=%C3%A9#part', { method = 'PUT', body = 'b\\0dy', headers = "
      "{ ['X-Key'] = 'e 1', accept = 'text/x' } }))\n"
      "assert(r.body:find('PUT /echo/%20x?a=b&c=%C3%A9 HTTP/1.1', 1, true) and r.body:find('X-Key: e 1', 1, true), "
      "r.body)\n"
      "assert(r.body:lower():find('accept: text/x', 1, true) and r.body:find('User-Agent: Lunette', 1, true), r.body)",
      nullptr },
    { "a query without a path", "assert(net.fetch(URL .. '?x').body == 'home')", nullptr },
    { "a large body goes out",
      "local b = ('x'):rep(3 << 20) local r = assert(net.fetch(URL .. '/', { method = 'POST', body = b })) "
      "assert(r.ok)",
      nullptr },
    { "404 is an answer",
      "local r = assert(net.fetch(URL .. '/missing')) assert(r.status == 404 and not r.ok and r.body == 'gone')",
      nullptr },
    { "zeros in the body", "assert(net.fetch(URL .. '/zeros').body == 'a\\0b')", nullptr },
    { "no body", "local r = net.fetch(URL .. '/empty') assert(r.status == 204 and r.body == '')", nullptr },
    { "a body in pieces", "assert(net.fetch(URL .. '/chunks').body == 'abcde')", nullptr },
    { "a large answer", "assert(#net.fetch(URL .. '/big').body == 5 << 20)", nullptr },
    { "an answer without end", FAILS("net.fetch(URL .. '/endless')", "too_large"), nullptr },
    { "a slow answer",
      "local t = time.now()\n" FAILS("net.fetch(URL .. '/slow', { timeout = 0.3 })", "timeout")
          FAILS("net.fetch(URL .. '/silent', { timeout = 0.3 })", "timeout") "assert(time.now() - t < 2)",
      nullptr },
    { "an answer that is cut off", FAILS("net.fetch(URL .. '/cut')", "closed"), nullptr },
    { "an answer that is no HTTP", FAILS("net.fetch(URL .. '/nonsense')", "invalid"), nullptr },
    { "a port where nobody listens", FAILS("net.fetch('http://127.0.0.1:1')", "refused"), nullptr },
    { "a host that does not exist", FAILS("net.fetch('https://none.invalid')", "not_found"), nullptr },
    { "redirects are followed",
      "local r = assert(net.fetch(URL .. '/near')) assert(r.url == URL .. '/echo?q=1' and r.body:find('^GET /echo%?q=1 "
      "'))",
      nullptr },
    { "a redirect turns POST into GET",
      "local r = assert(net.fetch(URL .. '/near', { method = 'POST', body = 'secret', headers = { ['Content-Type'] = "
      "'text/x' } }))\n"
      "assert(r.body:find('^GET ') and not r.body:find('secret') and not r.body:find('text/x'), r.body)",
      nullptr },
    { "unless it says otherwise",
      "local r = assert(net.fetch(URL .. '/keep', { method = 'POST', body = 'kept' })) assert(r.body:find('^POST ') "
      "and r.body:find('kept'))",
      nullptr },
    { "headers go along on the same host",
      "local r = assert(net.fetch(URL .. '/near', { headers = { Authorization = 'token' } })) "
      "assert(r.body:find('token'))",
      nullptr },
    { "but not to another one",
      "local r = assert(net.fetch(URL .. '/far', { headers = { Authorization = 'token', ['X-Api-Key'] = 'key', Accept "
      "= 'text/x' } }))\n"
      "assert(r.url == OTHER .. '/echo' and not r.body:find('token') and not r.body:find('key') and "
      "r.body:find('text/x'), r.body)",
      nullptr },
    { "a redirect without end", FAILS("net.fetch(URL .. '/loop')", "invalid"), nullptr },
    { "a redirect to a host that is not listed", FAILS("net.fetch(URL .. '/out')", "denied"), nullptr },
    { "a redirect to a file", FAILS("net.fetch(URL .. '/file')", "invalid"), nullptr },
    { "nobody logs in by himself, and cookies are forgotten",
      "local r = assert(net.fetch(URL .. '/login')) assert(r.status == 401 and r.headers['set-cookie'] == 'a=b')\n"
      "assert(not net.fetch(URL .. '/echo').body:lower():find('cookie'))",
      nullptr },
    { "hosts that are not listed",
      FAILS("net.fetch('https://example.com')", "denied") FAILS("net.fetch('https://127.0.0.1')", "denied")
          FAILS("net.fetch('http://localhost')", "denied") FAILS("net.fetch('https://below.invalid')", "denied") FAILS(
              "net.fetch('https://xbelow.invalid')", "denied") FAILS("net.fetch('http://a.below.invalid')", "denied")
              FAILS("net.fetch('https://a.below.invalid')", "not_found")
                  FAILS("net.fetch('https://A.B.BELOW.invalid')",
                        "not_found") "local _, e = net.fetch('https://example.com') assert(e.message == \"'net.http' "
                                     "in app.toml does not list example.com:443\", e.message)",
      nullptr },
    { "what is no URL",
      "for _, url in ipairs { '', 'x', 'https://', 'https:///x', 'ftp://none.invalid', 'file:///C:/x', "
      "'https://none.invalid:0', "
      "'https://none.invalid:99999', 'https://none.invalid:x', 'https://none.invalid/a b', 'https://none.invalid/é', "
      "'https://a@none.invalid', "
      "'https://example.com\\\\@none.invalid', 'https://none..invalid', 'HTTPS://none.invalid', "
      "'https://none.invalid/\\n', 'https://[::1]', "
      "'https://none.invalid/' .. ('x'):rep(9000) } do local v, e = net.fetch(url) assert(v == nil and e.code == "
      "'invalid', url) end",
      nullptr },
    { "a header with a line break", "net.fetch(URL, { headers = { a = 'b\\r\\nc: d' } })",
      "its value has a line break" },
    { "a header beyond ASCII", "net.fetch(URL, { headers = { a = 'é' } })", "something else than ASCII" },
    { "an answer that is packed",
      "local r = assert(net.fetch(URL .. '/packed')) assert(r.body == ('unpacked '):rep(200), #r.body)", nullptr },
    { "an answer from a server that packs in another way",
      "local r = assert(net.fetch(URL .. '/chosen')) assert(r.body == 'gzip is asked for', r.body)", nullptr },
    { "only the headers",
      "local r = assert(net.fetch(URL .. '/big', { method = 'HEAD' })) assert(r.ok and r.body == '')", nullptr },
    { "a header that is none", "net.fetch(URL, { headers = { ['a b'] = '' } })", "a b is no header" },
    { "a header that is ours", "net.fetch(URL, { headers = { Host = 'x' } })", "the header host is set by Lunette" },
    { "a method that is none", "net.fetch(URL, { method = 'GET /' })", "GET / is no method" },
    { "a time limit that is none", "net.fetch(URL, { timeout = 0/0 })", "timeout must be" },
    { "many at the same time",
      "local tasks = {} for i = 1, 40 do tasks[i] = async.start(net.fetch, URL .. '/echo/' .. i) end\n"
      "for i, t in ipairs(tasks) do assert(assert(t:wait()).body:find('^GET /echo/' .. i .. ' ')) end",
      nullptr },
    { "tasks that are closed meanwhile",
      "for i = 1, 40 do local t = async.start(net.fetch, URL .. '/slow') time.sleep(i % 5 / 100) t:close() end",
      nullptr },
};

int main(void) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    WSADATA data;
    bool    ok = WSAStartup(MAKEWORD(2, 2), &data) == 0 && start_server(&g_ports[0]) && start_server(&g_ports[1]);
    check(ok, "a server", "Windows refuses to start it");
    char urls[2][64];
    for (int i = 0; i < 2; i++) {
        snprintf(urls[i], sizeof(urls[i]), "http://127.0.0.1:%u", g_ports[i]);
    }
    Text    hosts[]  = { text_of(urls[0]), text_of(urls[1]), text_of("http://127.0.0.1:1"), text_of("none.invalid"),
                         text_of("*.below.invalid") };
    Grant   grants[] = { { .capability = "net.http", .values = hosts, .count = 5 } };
    Package package  = { .name = "test", .grants = grants, .grant_count = 1 };
    Running running;
    if (running_start(&running, &package)) {
        for (int i = 0; i < 2; i++) {
            lua_pushstring(host_state(running.host), urls[i]);
            lua_setglobal(host_state(running.host), i == 0 ? "URL" : "OTHER");
        }
        running_check(&running, SCRIPTS, sizeof(SCRIPTS) / sizeof(SCRIPTS[0]));
    }
    running_stop(&running);

    static const char *const WRONG[] = { "",        "*",  "*.", "https://", "a b",  "example.com/x", "example.com:",
                                         "ftp://x", ".x", "x.", "**.x",     "a.*.x" };
    static const char *const RIGHT[] = { "example.com",           "*.example.com", "localhost",
                                         "http://localhost:8080", "https://x.de",  "x:1" };
    bool                     right   = true;
    for (size_t i = 0; i < sizeof(WRONG) / sizeof(WRONG[0]); i++) {
        Error error;
        right = right && !NET_MODULE.scopes[0].check(text_of(WRONG[i]), &error);
    }
    for (size_t i = 0; i < sizeof(RIGHT) / sizeof(RIGHT[0]); i++) {
        Error error;
        right = right && NET_MODULE.scopes[0].check(text_of(RIGHT[i]), &error);
    }
    check(right, "hosts in app.toml are checked", "a wrong one is accepted, or a right one refused");
    return test_end();
}
