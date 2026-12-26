// The mixer, and the module audio. Nothing can be heard: SDL pretends to have a device
#include "audio/decode.h"
#include "audio/mixer.h"
#include "script_test.h"

#include <SDL3/SDL_hints.h>
#include <lua.h>
#include <math.h>

constexpr double PI = 3.14159265358979323846;

[[gnu::format(printf, 3, 4)]] static void expect(bool ok, const char *what, const char *format, ...) {
    char    detail[200];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(detail, sizeof(detail), format, arguments);
    va_end(arguments);
    check(ok, what, detail);
}

// ---- The mixer

static Mixer g_mixer;
static float g_out[2 * RATE * 2]; // Two seconds
static float g_ones[2 * 1000], g_sine[2 * RATE];

static Voice *play(const float *data, size_t frames) {
    Voice *voice  = mixer_take(&g_mixer);
    voice->data   = data;
    voice->frames = frames;
    return voice;
}

// In pieces of different sizes, as devices ask for them
static void render(size_t frames) {
    static const size_t PIECES[] = { 480, 1, 7, 512, 441, 1024 };
    for (size_t done = 0, i = 0; done < frames; i++) {
        size_t piece = PIECES[i % 6] < frames - done ? PIECES[i % 6] : frames - done;
        mixer_render(&g_mixer, g_out + 2 * done, piece);
        done += piece;
    }
}

static float most(const float *data, size_t from, size_t to) {
    float result = 0;
    for (size_t i = 2 * from; i < 2 * to; i++) {
        result = fmaxf(result, fabsf(data[i]));
    }
    return result;
}

// The largest step from one sample to the next, which one hears as a click
static float step(size_t from, size_t to) {
    float result = 0;
    for (size_t i = from + 1; i < to; i++) {
        result = fmaxf(result, fabsf(g_out[2 * i] - g_out[2 * i - 2]));
    }
    return result;
}

static bool is_near(float a, float b, float distance) {
    return fabsf(a - b) <= distance;
}

static void begin(void) {
    mixer_init(&g_mixer);
    memset(g_out, 0x7f, sizeof(g_out));
}

static void check_mixer(void) {
    for (int i = 0; i < 2000; i++) {
        g_ones[i] = 0.5f;
    }
    for (int i = 0; i < RATE; i++) {
        g_sine[2 * i] = g_sine[2 * i + 1] = 0.5f * (float)sin(2 * PI * (i % 100) / 100); // 480 for each second
    }
    begin();
    render(2000);
    expect(most(g_out, 0, 2000) == 0, "nothing plays: silence", "there is something");

    begin();
    Voice *voice = play(g_sine, RATE);
    voice_start(voice);
    render(RATE + 1000);
    expect(memcmp(g_out, g_sine, sizeof(g_sine)) == 0 && most(g_out, RATE, RATE + 1000) == 0, "a sound as it is",
           "it was changed");
    expect(voice->state == VOICE_ENDED && voice->played == RATE, "it has ended", "it has not");

    begin();
    voice        = play(g_sine, RATE / 80); // Six waves
    voice->loops = true;
    voice_start(voice);
    render(RATE);
    expect(memcmp(g_out, g_sine, sizeof(g_sine)) == 0 && voice->state == VOICE_PLAYS, "a loop without a seam",
           "one can hear it");

    for (int i = 0; i < 2; i++) { // Twice and half as fast, against the sine that this gives
        double speed = i == 0 ? 2 : 0.5;
        float  worst = 0;
        begin();
        voice        = play(g_sine, RATE / 80);
        voice->loops = true;
        voice->speed = (float)speed;
        voice_start(voice);
        render(RATE);
        for (int j = 4; j < RATE; j++) { // Nothing is known of what was before the first
            worst = fmaxf(worst, fabsf(g_out[2 * j] - 0.5f * (float)sin(2 * PI * 480 * speed * j / RATE)));
        }
        expect(worst < 0.001f, i == 0 ? "twice as fast" : "half as fast", "%g off", (double)worst);
    }

    begin();
    voice      = play(g_ones, 1000);
    voice->pan = -1;
    voice_start(voice);
    render(1000);
    expect(is_near(g_out[1000], 0.5f, 0.001f) && is_near(g_out[1001], 0, 0.001f), "all on the left", "%g and %g",
           (double)g_out[1000], (double)g_out[1001]);

    begin();
    voice        = play(g_sine, RATE / 80);
    voice->loops = true;
    voice_set_volume(voice, 0.5f, 0);
    voice_start(voice);
    render(1000);
    expect(is_near(g_out[2 * 25], g_sine[2 * 25] / 2, 0.0001f), "a volume from the start", "%g", (double)g_out[50]);
    float normal = step(0, 1000);
    voice_set_volume(voice, 1, 0);
    voice->pan = 0.9f;
    render(1000);
    expect(step(0, 1000) < 3 * normal, "louder without a click", "%g", (double)step(0, 1000));
    voice_set_volume(voice, 0, 0.5f);
    render(RATE);
    float half = most(g_out, RATE / 4 - 200, RATE / 4 + 200);
    expect(half > 0.15f && half < 0.35f && most(g_out, RATE / 2 + 500, RATE) < 0.0001f, "a slow fade",
           "%g in the middle", (double)half);

    begin();
    voice        = play(g_ones, 1000);
    voice->loops = true;
    voice_start(voice);
    render(500);
    voice->paused = true;
    render(2000);
    uint64_t played = voice->played;
    expect(step(0, 2000) < 0.01f && most(g_out, 1000, 2000) == 0, "a pause without a click", "%g",
           (double)step(0, 2000));
    render(2000);
    expect(voice->played == played && voice->state == VOICE_PLAYS, "it waits", "it went on");
    voice->paused = false;
    render(2000);
    expect(step(0, 2000) < 0.01f && is_near(g_out[3999], 0.5f, 0.0001f), "going on without a click", "%g",
           (double)step(0, 2000));
    voice_stop(voice, 0);
    render(2000);
    expect(step(0, 2000) < 0.01f && voice->state == VOICE_ENDED && most(g_out, 1000, 2000) == 0,
           "a stop without a click", "%g", (double)step(0, 2000));

    begin();
    voice = play(g_ones, 1000);
    voice_start(voice);
    voice->paused = true;
    voice_stop(voice, 0);
    render(1000);
    expect(voice->state == VOICE_ENDED, "stopped while it pauses", "it is still there");

    begin();
    for (int i = 0; i < VOICES_MAX; i++) {
        voice = play(g_ones, 1000);
        voice_start(voice);
    }
    expect(mixer_take(&g_mixer) == nullptr, "no more than there are places", "one more");
    render(1000);
    expect(most(g_out, 0, 1000) <= 1 && most(g_out, 0, 1000) > 0.95f, "all at once stay below 1", "%g",
           (double)most(g_out, 0, 1000));

    begin();
    static float store[2 * 1000];
    Ring         ring = { .data = store, .size = 2000 };
    voice             = play(nullptr, 0);
    voice->ring       = &ring;
    ring_write(&ring, g_sine, 1600);
    voice_start(voice);
    render(700);
    expect(memcmp(g_out, g_sine, 1400 * sizeof(float)) == 0 && voice->gaps == 0, "a stream", "it differs");
    ring_write(&ring, g_sine + 1600, 1600); // Over its end
    render(900);
    expect(memcmp(g_out, g_sine + 1400, 1600 * sizeof(float)) == 0, "a stream that goes on", "it differs");
    render(500);
    expect(voice->gaps == 1 && voice->state == VOICE_PLAYS && most(g_out, 300, 500) == 0, "a stream that runs dry",
           "%u gaps", voice->gaps);
    ring_write(&ring, g_sine, 2000);
    voice->complete = true;
    render(1200);
    expect(most(g_out, 0, 900) > 0.4f && voice->state == VOICE_ENDED && voice->gaps == 1, "and gets more, then ends",
           "%u gaps, %d", voice->gaps, (int)voice->state);

    begin();
    voice = play(g_ones, 0);
    voice_start(voice);
    render(10);
    expect(voice->state == VOICE_ENDED, "a sound of nothing", "it plays");
}

static DWORD WINAPI render_on(void *user) {
    static float out[2 * 480];
    while (!*(atomic_bool *)user) {
        mixer_render(&g_mixer, out, 480);
        for (int i = 0; i < 960; i++) {
            if (!(fabsf(out[i]) <= 1)) { // Also when it is no number
                return 1;
            }
        }
    }
    return 0;
}

// The main thread changes what it can while the other one renders
static void check_threads(void) {
    static atomic_bool is_over;
    DWORD              result = 2;
    uint32_t           seed   = 1;
    int                count  = 0;
    begin();
    HANDLE thread = CreateThread(nullptr, 0, render_on, &is_over, 0, nullptr);
    for (ULONGLONG end = GetTickCount64() + 300; GetTickCount64() < end; count++) {
        Voice *voice = &g_mixer.voices[(seed = seed * 1103515245 + 12345) >> 16 & (VOICES_MAX - 1)];
        if (voice->state == VOICE_ENDED) {
            voice->state = VOICE_FREE;
        }
        Voice *next = mixer_take(&g_mixer);
        if (next != nullptr) {
            next->data   = g_sine;
            next->frames = seed >> 20;
            next->loops  = seed & 1 << 17;
            next->speed  = (float)(seed >> 24) / 16;
            voice_start(next);
        }
        voice_set_volume(voice, (float)(seed >> 30), (float)(seed >> 28) / 1000);
        voice->pan    = (float)(seed >> 31) - 0.5f;
        voice->paused = seed & 1 << 18;
        if (seed & 1 << 19) {
            voice_stop(voice, 0.001f);
        }
    }
    is_over = true;
    WaitForSingleObject(thread, INFINITE);
    GetExitCodeThread(thread, &result);
    CloseHandle(thread);
    expect(result == 0 && count > 1000, "another thread changes everything", "%lu after %d", result, count);
}

// ---- The module

#define SAME                                                                                                           \
    "local function same(a, b) if a ~= b then error(('%q is not %q'):format(tostring(a), tostring(b)), 2) end end\n"   \
    "local function near(a, b, d) if not (math.abs(a - b) <= d) then error(('%g is not %g'):format(a, b), 2) end end " \
    "local function fails(code, value, e) if value then error('it worked', 2) end same(e.code, code) return e end\n"   \
    "local function sine(n) local b = buffer.new('f32', n) for i = 1, n do b:set(i, math.sin(i * 0.05) / 100) end "    \
    "return b end local function busy(s) local t = time.now() while time.now() - t < s do end end\n"

static const Script SCRIPTS[] = {
    // ---- Files
    { "all kinds of files",
      SAME
      "for _, name in ipairs { 'sine.wav', 'sine.mp3', 'sine.flac', 'sine.m4a' } do local s, e = "
      "audio.load('app/sounds/' .. name) if not s then error(name .. ': ' .. e.message) end near(s:seconds(), 0.5, "
      "0.08) end",
      nullptr },
    { "files that are decoded while they play",
      SAME "for _, name in ipairs { 'sine.wav', 'sine.mp3', 'sine.flac', 'sine.m4a' } do local s = "
           "assert(audio.load('app/sounds/' .. name, { stream = true })) near(s:seconds(), 0.5, 0.08) local v = "
           "assert(s:play()) local t = time.now() v:wait() local d = time.now() - t assert(d > 0.4 and d < 1.5, name "
           ".. d) same(v:is_playing(), false) same(v:position(), nil) end",
      nullptr },
    { "files that are no sounds",
      SAME "fails('invalid', audio.load 'app/audio_test.c') fails('not_found', audio.load 'app/sounds/none.wav') "
           "fails('invalid', audio.load('app/audio_test.c', { stream = true })) assert(fs.write(ROOT .. 'empty.wav', "
           "'')) fails('invalid', audio.load(ROOT .. 'empty.wav'))",
      nullptr },

    // ---- Voices
    { "a sound takes its time",
      SAME "local s = assert(audio.sound(sine(9600))) near(s:seconds(), 0.2, 0.001) local v = assert(s:play()) "
           "same(v:is_playing(), true) local t = time.now() v:wait() local d = time.now() - t assert(d > 0.15 and d < "
           "0.8, d) same(v:is_playing(), false) v:set_volume(1) v:set_pan(0) v:set_speed(1) v:pause() v:resume() "
           "v:stop() v:wait()",
      nullptr },
    { "other rates, channels and whole numbers",
      SAME "local s = assert(audio.sound(sine(8000), { rate = 8000, channels = 2 })) near(s:seconds(), 0.5, 0.01) "
           "local b = buffer.new('i16', 2205) b:fill(100) near(assert(audio.sound(b, { rate = 22050 })):seconds(), "
           "0.1, 0.01)",
      nullptr },
    { "twice as fast is over sooner, and slower is not",
      SAME "local s = assert(audio.sound(sine(24000))) local fast, slow = s:play { speed = 4 }, s:play { speed = 0.5, "
           "volume = 0.1, pan = 1 } fast:wait() same(slow:is_playing(), true) local p = slow:position() assert(p > "
           "0.01 and p < 0.4, p) slow:stop() slow:wait()",
      nullptr },
    { "pausing",
      SAME
      "local v = assert(audio.sound(sine(9600))):play() v:pause() same(v:is_playing(), false) time.sleep(0.3) "
      "local p = v:position() assert(p and p < 0.15, p) time.sleep(0.05) same(v:position(), p) v:resume() v:wait() "
      "same(v:position(), nil)",
      nullptr },
    { "a loop goes on until it is stopped",
      SAME "local v = assert(audio.sound(sine(480))):play { loop = true } time.sleep(0.2) same(v:is_playing(), true) "
           "assert(v:position() > 0.05) v:stop(0.05) same(v:is_playing(), false) v:wait()",
      nullptr },
    { "a music file that starts again",
      SAME
      "local v = assert(audio.load('app/sounds/sine.mp3', { stream = true })):play { loop = true } time.sleep(1.3) "
      "same(v:is_playing(), true) assert(v:position() > 0.8, v:position()) same(v:gaps(), 0) v:stop() v:wait()",
      nullptr },
    { "it plays also when nobody keeps it",
      SAME "local v do local s <close> = assert(audio.sound(sine(9600))) v = s:play() end collectgarbage() "
           "same(v:is_playing(), true) v:wait()",
      nullptr },
    { "many at once",
      SAME "local s, all = assert(audio.sound(sine(48000))), {} for i = 1, 64 do all[i] = assert(s:play()) end "
           "fails('busy', s:play()) for _, v in ipairs(all) do v:stop() end all[64]:wait() assert(s:play()):stop() "
           "local m = assert(audio.load('app/sounds/sine.mp3', { stream = true })) for i = 1, 8 do all[i] = "
           "assert(m:play()) end fails('busy', m:play()) for i = 1, 8 do all[i]:stop() end",
      nullptr },
    { "a voice whose place somebody else has",
      SAME "local s = assert(audio.sound(sine(100))) time.sleep(0.3) local old = s:play() old:wait() local new = {} "
           "for i = 1, 64 do "
           "new[i] = assert(s:play { loop = true }) end old:stop() same(old:is_playing(), false) for i = 1, 64 do "
           "same(new[i]:is_playing(), true) new[i]:stop() end",
      nullptr },
    { "all at once in one turn",
      SAME
      "local s = assert(audio.load('app/sounds/sine.mp3', { stream = true })) for i = 1, 40 do local v = s:play() if "
      "v then v:pause() v:stop() v:resume() v:close() end end s:close()",
      nullptr },
    { "a task that waits is closed",
      SAME "local v = assert(audio.sound(sine(480))):play { loop = true } local t = async.start(function() v:wait() "
           "end) time.sleep(0.02) t:close() v:stop() v:wait()",
      nullptr },
    { "the volume of all", "audio.set_volume(0.5) audio.set_volume(1)", nullptr },

    // ---- Streams
    { "a stream has no gaps while Lua is busy",
      SAME "local s = assert(audio.stream { seconds = 1.5 }) local b, v = sine(4800), s:voice() local writer = "
           "async.start(function() for i = 1, 40 do assert(s:write(b)) end s:finish() end) time.sleep(0.3) local p = "
           "v:position() busy(1) local moved = v:position() - p assert(moved > 0.8, moved) writer:wait() "
           "same(v:gaps(), 0)",
      nullptr },
    { "music has no gaps while Lua is busy",
      SAME
      "local v = assert(audio.load('app/sounds/sine.flac', { stream = true })):play { loop = true } time.sleep(0.2) "
      "local p = v:position() busy(1) local moved = v:position() - p assert(moved > 0.8, moved) same(v:gaps(), "
      "0) v:stop()",
      nullptr },
    { "a stream that gets nothing for a while says so",
      SAME "local s = assert(audio.stream { seconds = 0.05 }) assert(s:write(sine(2400))) time.sleep(0.3) "
           "same(s:voice():gaps(), 1) assert(s:write(sine(2400))) s:finish()",
      nullptr },
    { "a short stream is heard as well",
      SAME "local s = assert(audio.stream { rate = 8000, channels = 2 }) assert(s:write(sine(200))) local t = "
           "time.now() assert(s:finish()) assert(time.now() - t < 1)",
      nullptr },
    { "a stream that is closed while a task writes",
      SAME "local s = assert(audio.stream { seconds = 0.1 }) async.start(function() time.sleep(0.05) s:close() end) "
           "fails('closed', s:write(sine(48000)))",
      nullptr },
    { "a stream that was never used", "audio.stream():close() audio.stream()", nullptr },
    { "writing after the end", SAME "local s = audio.stream() s:finish() s:write(sine(10))", "the stream is finished" },
    { "two tasks that write",
      SAME "local s <close> = audio.stream { seconds = 0.1 } async.start(function() s:write(sine(48000)) end) "
           "time.sleep(0) s:write(sine(10))",
      "another task writes" },

    // ---- Recording
    { "recording",
      SAME "local r = assert(audio.record { rate = 16000, channels = 2 }) local b = assert(r:read(3200)) "
           "same(b:count(), 3200) same(r:lost(), 0) local t = time.now() assert(r:read(6400)) assert(time.now() - t "
           "< 2) r:close()",
      nullptr },
    { "closing while a task reads",
      SAME "local r = assert(audio.record()) async.start(function() time.sleep(0.05) r:close() end) fails('closed', "
           "r:read(480000))",
      nullptr },
    { "a count that does not fit", "audio.record({ channels = 2 }):read(3)", "the same for each channel" },
    { "more than it keeps", "audio.record():read(480001)", "from 1 to 480000" },

    // ---- WAV
    { "a WAV file",
      SAME "local b = buffer.new('f32', 4) b:set(1, 1) b:set(2, -2) b:set(3, 0 / 0) b:set(4, 0.5) local w = "
           "assert(audio.wav(b, { rate = 8000, channels = 2 })) same(#w, 52) same(w:sub(1, 4), 'RIFF') "
           "same(string.unpack('<I4', w, 5), 44) local kind, channels, rate = string.unpack('<I2I2I4', w, 21) "
           "same(kind, 1) same(channels, 2) same(rate, 8000) local a, b, c, d = string.unpack('<i2i2i2i2', w, 45) "
           "same(a, 32767) same(b, -32767) same(c, -32767) same(d, 16383)",
      nullptr },
    { "and back again",
      SAME "local w = assert(audio.wav(sine(4800))) assert(fs.write(ROOT .. 'made.wav', w)) "
           "near(assert(audio.load(ROOT .. 'made.wav')):seconds(), 0.1, 0.001)",
      nullptr },

    // ---- What is wrong
    { "too loud", "audio.sound(buffer.new('f32', 1)):play { volume = 5 }", "from 0 to 4" },
    { "no number", "audio.sound(buffer.new('f32', 1)):play { volume = 0 / 0 }", "from 0 to 4" },
    { "too far left", "audio.sound(buffer.new('f32', 1)):play { pan = -2 }", "from -1 to 1" },
    { "too slow", "audio.sound(buffer.new('f32', 1)):play { speed = 0 }", "from 0.05 to 16" },
    { "a fade that never ends", "audio.sound(buffer.new('f32', 1)):play():stop(1e9)", "from 0 to 600" },
    { "a buffer of something else", "audio.sound(buffer.new('u8', 1))", "f32 or i16" },
    { "half a frame", "audio.sound(buffer.new('f32', 3), { channels = 2 })", "not the same number" },
    { "a rate that is none", "audio.sound(buffer.new('f32', 3), { rate = 1 })", "the rate must be" },
    { "too many channels", "audio.stream { channels = 9 }", "channels from 1 to 8" },
    { "a stream that is too long", "audio.stream { seconds = 11 }", "from 0.02 to 10" },
    { "samples that are no numbers",
      SAME "local b = buffer.new('f32', 4800) b:fill(0 / 0) assert(audio.sound(b)):play():wait() b:fill(1 / 0) "
           "assert(audio.sound(b)):play():wait()",
      nullptr },
    { "a sound of nothing", SAME "fails('invalid', audio.sound(buffer.new('f32', 0)))", nullptr },
    { "garbage is collected", "collectgarbage() collectgarbage()", nullptr },
};

static const Script FORBIDDEN[] = {
    { "playing needs a capability", "audio.sound(buffer.new('f32', 1)):play()", "'audio.play'" },
    { "so does a stream", "audio.stream()", "'audio.play'" },
    { "and recording", "audio.record()", "'audio.record'" },
    { "garbage is collected", "collectgarbage() collectgarbage()", nullptr },
};

static const Script SILENT[] = {
    { "without a device time passes as well",
      SAME "local v = assert(audio.sound(sine(9600))):play() local t = time.now() v:wait() local d = time.now() - t "
           "assert(d > 0.1 and d < 1, d) local e = fails('failed', audio.record()) assert(e.message:find 'nothing can "
           "be recorded')",
      nullptr },
    { "garbage is collected", "collectgarbage() collectgarbage()", nullptr },
};

// Files with a few bytes that are wrong must not harm us, whatever is heard
static void check_damaged(void) {
    static const char *const NAMES[] = { "sine.wav", "sine.mp3", "sine.flac", "sine.m4a" };
    static float             out[2 * 4800];
    uint32_t                 seed  = 7;
    int                      taken = 0;
    for (int i = 0; i < 240; i++) {
        char path[200];
        snprintf(path, sizeof(path), "tests/sounds/%s", NAMES[i % 4]);
        FILE *file = fopen(path, "rb");
        if (file == nullptr) {
            expect(false, "damaged files", "%s is missing", path);
            return;
        }
        static char data[1 << 16];
        size_t      size = fread(data, 1, sizeof(data), file);
        fclose(file);
        char *copy = malloc(size); // So that AddressSanitizer sees its end
        memcpy(copy, data, size);
        for (int j = 0; j < 1 + i % 20; j++) {
            seed                                          = seed * 1103515245 + 12345;
            copy[(seed >> 8) % (i % 3 == 0 ? 100 : size)] = (char)(seed >> 24);
        }
        size             = i % 5 == 0 ? size / 2 : size;
        Error    error   = {};
        Decoder *decoder = decoder_open(copy, size, &error);
        size_t   frames  = 0;
        for (size_t count = 4800; decoder != nullptr && count == 4800 && frames < 10 * RATE; frames += count) {
            count = decoder_read(decoder, out, 4800);
        }
        taken += decoder != nullptr;
        decoder_close(decoder);
        free(copy);
    }
    expect(taken > 0 && taken < 240, "damaged files", "%d of 240 were taken", taken);
}

static void run_scripts(const Script *scripts, size_t count, const Grant *grants, size_t grant_count,
                        const char *filter) {
    static wchar_t wide[500];
    static char    folder[1500];
    GetFullPathNameW(L"tests", 500, wide, nullptr);
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, folder, sizeof(folder), nullptr, nullptr);
    Package package = { .name = "audio-test", .folder = folder, .grants = grants, .grant_count = grant_count };
    Running running;
    if (running_start(&running, &package)) {
        lua_State *L = host_state(running.host);
        lua_pushfstring(L, "%s/", g_root);
        lua_setglobal(L, "ROOT");
        for (size_t i = 0; i < count; i++) {
            if (filter != nullptr && strstr(scripts[i].what, filter) == nullptr) {
                continue;
            }
            bool        ok    = running_run(&running, scripts[i].code);
            const char *error = ok ? "no error" : host_error(running.host);
            check(scripts[i].error == nullptr ? ok : !ok && strstr(error, scripts[i].error) != nullptr, scripts[i].what,
                  error);
        }
        while (loop_next(running.app.loop, true) != nullptr) {}
    }
    running_stop(&running);
    check(running.app.memory == 0, "no memory is left", "there is some");
}

int main(int argc, char **argv) {
    const char *filter = argc > 1 ? argv[1] : nullptr;
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (filter == nullptr) {
        check_mixer();
        check_threads();
        check_damaged();
    }
    if (!root_create()) {
        check(false, "a folder for the tests", "there is none");
        return test_end();
    }
    Text  folder  = text_of(g_root);
    Grant every[] = { { .capability = "audio.play", .is_all = true },
                      { .capability = "audio.record", .is_all = true },
                      { .capability = "fs.read", .values = &folder, .count = 1 },
                      { .capability = "fs.write", .values = &folder, .count = 1 } };
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    run_scripts(SCRIPTS, sizeof(SCRIPTS) / sizeof(SCRIPTS[0]), every, 4, filter);
    run_scripts(FORBIDDEN, sizeof(FORBIDDEN) / sizeof(FORBIDDEN[0]), nullptr, 0, filter);
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "none that exists");
    run_scripts(SILENT, sizeof(SILENT) / sizeof(SILENT[0]), every, 4, filter);
    root_remove();
    return test_end();
}
