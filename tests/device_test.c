// The modules serial and hid. A pipe pretends to be the port. If this PC has a COM1, that is opened too
#include "modules/channel.h"
#include "script_test.h"

// ---- A device that answers

static HANDLE g_far = INVALID_HANDLE_VALUE; // The end of the device

static CallStatus test_port(Call *call) {
    static int count;
    wchar_t    name[80];
    swprintf(name, 80, L"\\\\.\\pipe\\lunette-device-%lu-%d", GetCurrentProcessId(), count++);
    if (g_far != INVALID_HANDLE_VALUE) {
        CloseHandle(g_far);
    }
    g_far = CreateNamedPipeW(name, PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 1 << 16, 1 << 16, 0, nullptr);
    Channel *channel = channel_create(call->app, "port");
    channel->handle =
        CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    return call_return_object(call, &SERIAL_TYPE, channel);
}

static CallStatus test_say(Call *call) {
    Text  text = call->arguments[0].text;
    DWORD done;
    return WriteFile(g_far, text.data, (DWORD)text.length, &done, nullptr) ? CALL_OK : call_misuse(call, "nobody");
}

static CallStatus test_heard(Call *call) {
    static char text[1000];
    DWORD       done = 0;
    ReadFile(g_far, text, sizeof(text), &done, nullptr);
    call->result = value_text((Text){ text, done });
    return CALL_OK;
}

static CallStatus test_unplug(Call *) {
    CloseHandle(g_far);
    g_far = INVALID_HANDLE_VALUE;
    return CALL_OK;
}

static const Function FUNCTIONS[] = {
    { "port", test_port, "", "Serial", nullptr, "." },
    { "say", test_say, "text: string", "", nullptr, "." },
    { "heard", test_heard, "", "string", nullptr, "." },
    { "unplug", test_unplug, "", "", nullptr, "." },
};
static const Module TEST_MODULE = { .name           = "test",
                                    .uses           = (const ObjectType *const[]){ &SERIAL_TYPE, nullptr },
                                    .functions      = FUNCTIONS,
                                    .function_count = sizeof(FUNCTIONS) / sizeof(FUNCTIONS[0]) };

#define SAME                                                                                                           \
    "local function same(a, b) if a ~= b then error(('%q is not %q'):format(tostring(a), tostring(b)), 2) end end\n"   \
    "local function fails(code, value, e) if value then error('it worked', 2) end same(e.code, code) return e end\n"
#define PORT SAME "local p = test.port() "

static const Script SCRIPTS[] = {
    // ---- Serial ports
    { "ports have names and come in order",
      SAME "local all, last = assert(serial.ports()), 0 for _, p in ipairs(all) do "
           "assert(p.name:match '^[%w_.-]+$', p.name) assert(#p.description < 1000) "
           "local n = tonumber(p.name:match '^COM(%d+)$') if n then assert(n > last) last = n end end",
      nullptr },
    { "a port that app.toml does not list",
      SAME "local e = fails('denied', serial.open 'COM1') assert(e.message:find('serial.open', 1, true), e.message) "
           "assert(e.message:find 'COM1')",
      nullptr },
    { "a port that this PC does not have",
      SAME "fails('not_found', serial.open 'COM77') fails('not_found', "
           "serial.open 'com77')",
      nullptr },
    { "names that are no ports",
      SAME "for _, name in ipairs { '', 'C:', 'COM1:', '..\\\\COM1', 'COM/1', '\\\\\\\\.\\\\COM1', 'COM\\0001', "
           "('C'):rep(100) } do fails('invalid', serial.open(name)) end",
      nullptr },
    { "too slow", "serial.open('COM77', { baud = 1 })", "baud must be from 50 to 20000000" },
    { "too many bits", "serial.open('COM77', { data_bits = 9 })", "data_bits must be from 5 to 8" },
    { "a parity that is none", "serial.open('COM77', { parity = 'x' })", "parity must be" },
    { "stop bits that are none", "serial.open('COM77', { stop_bits = 3 })", "stop_bits must be 1, 1.5 or 2" },
    { "stop bits that do not fit", "serial.open('COM77', { stop_bits = 1.5 })", "1.5 stop bits need 5 data bits" },
    { "a flow control that is none", "serial.open('COM77', { flow = 'x' })", "flow must be" },
    { "what arrives",
      PORT "test.say 'abc' same(p:read(), 'abc') test.say 'defg' same(p:read(2), 'de') "
           "same(p:read(100), 'fg')",
      nullptr },
    { "waiting for something", PORT "async.start(function() time.sleep(0.05) test.say '!' end) same(p:read(), '!')",
      nullptr },
    { "all bytes, also zeros and what is no text",
      PORT "local all = {} for i = 0, 255 do all[i + 1] = string.char(i) end all = table.concat(all) test.say(all) "
           "same(p:read(), all)",
      nullptr },
    { "nothing arrives in time",
      PORT "local t = time.now() fails('timeout', p:read(10, 0.05)) assert(time.now() - t < 1) test.say 'late' "
           "same(p:read(), 'late')",
      nullptr },
    { "lines and bytes mixed",
      PORT "test.say 'one\\r\\ntwo\\nthr' same(p:read_line(), 'one') same(p:read(2), 'tw') same(p:read_line(), 'o') "
           "fails('timeout', p:read_line(0.02)) same(p:read(), 'thr')",
      nullptr },
    { "writing", PORT "assert(p:write 'AT\\r\\n') same(test.heard(), 'AT\\r\\n') assert(p:write '')", nullptr },
    { "the device is pulled out",
      PORT "async.start(function() time.sleep(0.03) test.unplug() end) fails('closed', p:read()) "
           "fails('closed', p:write 'x') fails('closed', p:read_line())",
      nullptr },
    { "closing while a task reads",
      PORT "async.start(function() time.sleep(0.03) p:close() end) fails('closed', p:read())", nullptr },
    { "two tasks that read", PORT "async.start(function() p:read(1, 0.2) end) time.sleep(0) p:read()",
      "another task reads from this port already" },
    { "a count that is none", PORT "p:read(0)", "from 1 to" },
    { "a count that is too large", PORT "p:read(1 << 40)", "from 1 to" },
    { "lines of a port that has none", PORT "fails('failed', p:set_line('dtr', true)) p:set_line('x', true)",
      "'dtr', 'rts' or 'break'" },
    { "signals of a port that has none", PORT "local s, e = p:signals() assert(not s and e.code)", nullptr },
    { "a pipe is no port", PORT "same(tostring(p):match 'Serial', 'Serial')", nullptr },

    { "garbage is collected", "collectgarbage() collectgarbage()", nullptr },

    // ---- HID
    { "devices say what they are",
      SAME "for _, d in ipairs(assert(hid.devices())) do assert(d.id:match '^%x%x%x%x:%x%x%x%x$', d.id) "
           "assert(utf8.len(d.name)) assert(d.usage_page >= 0 and d.usage >= 0) assert(d.input_size >= 0 and "
           "d.output_size >= 0 and d.feature_size >= 0) end",
      nullptr },
    { "a device that app.toml does not list",
      SAME "local e = fails('denied', hid.open '1234:5678') assert(e.message:find('hid.open', 1, true))", nullptr },
    { "a device that is not there",
      SAME "fails('not_found', hid.open 'dead:beef') fails('not_found', "
           "hid.open 'DEAD:BEEF') fails('not_found', hid.open('dead:beef', 1, 2))",
      nullptr },
    { "ids that are none",
      SAME "for _, id in ipairs { '', 'dead', 'dead:beeg', 'dead:beef1', 'dead-beef', 'dead:beef\\0' } do "
           "fails('invalid', hid.open(id)) end",
      nullptr },
};

static const Script OPEN_ALL[] = {
    { "a real port, if there is one",
      SAME "local all = serial.ports() if not all[1] then return end local p, e = serial.open(all[1].name) if not p "
           "then assert(e.code == 'busy' or e.code == 'denied', e.message) return end fails('timeout', p:read(1, "
           "0.05)) local s = assert(p:signals()) for _, name in ipairs { 'cts', 'dsr', 'ring', 'carrier' } do "
           "same(type(s[name]), 'boolean') end assert(p:set_line('dtr', false)) assert(p:set_line('break', false)) "
           "fails('busy', serial.open(all[1].name)) p:close() local again <close> = assert(serial.open(all[1].name, { "
           "baud = 9600, data_bits = 7, parity = 'even', stop_bits = 2, flow = 'xonxoff' }))",
      nullptr },
    { "every device that Windows lets us open",
      SAME "for _, d in ipairs(hid.devices()) do local h, e = hid.open(d.id, d.usage_page, d.usage) if h then local "
           "report, e = h:read(0.01) assert(report and #report <= d.input_size or e.code == 'timeout' or d.input_size "
           "== 0, e and e.message) local ok, e = h:write(('x'):rep(d.output_size + 1)) same(ok, nil) same(e.code, "
           "'invalid') h:close() else assert(e.code == 'denied' or e.code == 'not_found' or e.code == 'busy', "
           "e.message) end end",
      nullptr },
};

int main(void) {
    static const Module *const ALL[]   = { &ASYNC_MODULE, &HID_MODULE, &SERIAL_MODULE, &TEST_MODULE, &TIME_MODULE };
    static Text                ports[] = { { "COM77", 5 } }, devices[] = { { "dead:beef", 9 } };
    static const Grant         some[]  = { { .capability = "serial.open", .values = ports, .count = 1 },
                                           { .capability = "hid.open", .values = devices, .count = 1 } };
    static const Grant         every[] = { { .capability = "serial.open", .is_all = true },
                                           { .capability = "hid.open", .is_all = true } };
    static const Package       PACKAGE = { .name = "test", .grants = some, .grant_count = 2 };
    static const Package       MAY_ALL = { .name = "test", .grants = every, .grant_count = 2 };
    Running                    running;
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (running_start_with(&running, &PACKAGE, ALL, 5)) {
        running_check(&running, SCRIPTS, sizeof(SCRIPTS) / sizeof(SCRIPTS[0]));
    }
    running_stop(&running);
    if (running_start_with(&running, &MAY_ALL, ALL, 5)) {
        running_check(&running, OPEN_ALL, sizeof(OPEN_ALL) / sizeof(OPEN_ALL[0]));
    }
    running_stop(&running);
    Error error = {};
    check(!HID_MODULE.scopes[0].check((Text){ "046D", 4 }, &error) && error.message[0] != 0 &&
              HID_MODULE.scopes[0].check((Text){ "046D:c52b", 9 }, &error) &&
              !SERIAL_MODULE.scopes[0].check((Text){ "C:/x", 4 }, &error) &&
              SERIAL_MODULE.scopes[0].check((Text){ "COM3", 4 }, &error),
          "app.toml lists ports and ids", error.message);
    return test_end();
}
