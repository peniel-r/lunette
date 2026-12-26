// The module fs: what an app can reach on the disk, and what it cannot
#include "modules/fs.h"
#include "platform/path.h"
#include "script_test.h"

// ---- Paths

static void check_paths(void) {
    static const struct {
        const char *path, *expected; // nullptr: refused
    } CASES[] = {
        { "C:/x/y.txt", "C:\\x\\y.txt" },
        { "c:\\x/y\\", "c:\\x\\y" },
        { "C:/", "C:\\" },
        { "C:", "C:\\" },
        { "//server/share/x", "\\\\server\\share\\x" },
        { "\\\\server\\share", "\\\\server\\share" },
        { "app/é/ui.lua", "D:\\apps\\my\\é\\ui.lua" },
        { "app", "D:\\apps\\my" },
        { "app/", "D:\\apps\\my" },
        { "C:/.git/a b.txt", "C:\\.git\\a b.txt" },
        { "", nullptr },
        { "x.txt", nullptr },
        { "/x", nullptr },
        { "./x", nullptr },
        { "C:x", nullptr },
        { "1:/x", nullptr },
        { "App/x", nullptr },
        { "app/../x", nullptr },
        { "app/./x", nullptr },
        { "app//x", nullptr },
        { "C://x", nullptr },
        { "C:/x/..", nullptr },
        { "C:/x/...", nullptr },
        { "C:/x.", nullptr },
        { "C:/x ", nullptr },
        { "C:/x /y", nullptr },
        { "C:/x:stream", nullptr },
        { "C:/x*", nullptr },
        { "C:/x?", nullptr },
        { "C:/a\nb", nullptr },
        { "C:/a\xFF", nullptr },
        { "//server", nullptr },
        { "//", nullptr },
        { "//?/C:/x", nullptr },
        { "//./pipe/x", nullptr },
        { "\\\\?\\C:\\x", nullptr },
        { "//server//share", nullptr },
    };
    static const PathBase BASE = { .app_name = "test", .app_folder = "D:\\apps\\my" };
    Arena                 arena;
    bool                  ok = arena_create(&arena, 1 << 20);
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]) && ok; i++) {
        Error          error = {};
        const wchar_t *full  = path_expand(&arena, &BASE, text_of(CASES[i].path), &error);
        Text           plain = full != nullptr ? path_plain(&arena, full) : (Text){};
        char           what[100];
        snprintf(what, sizeof(what), "the path '%s'", CASES[i].path);
        check(CASES[i].expected != nullptr
                  ? full != nullptr && wcsncmp(full, L"\\\\?\\", 4) == 0 && text_equals(plain, CASES[i].expected)
                  : full == nullptr && error.code != nullptr,
              what, full != nullptr ? plain.data : error.message);
        arena_reset(&arena, 0);
    }
    check(path_is_inside(L"C:\\a\\b", L"c:\\A") && path_is_inside(L"C:\\a", L"C:\\a") &&
              path_is_inside(L"C:\\a", L"C:\\") && !path_is_inside(L"C:\\ab", L"C:\\a") &&
              !path_is_inside(L"C:\\", L"C:\\a") && !path_is_inside(L"C:", L"C:\\a"),
          "a folder holds what is in it", "it does not");
    arena_destroy(&arena);
}

static uint32_t g_random = 12345;

static uint32_t next_random(uint32_t below) {
    g_random = g_random * 1664525 + 1013904223;
    return (g_random >> 8) % below;
}

// Whatever a path is made of, it stays below its root
static void check_random_paths(void) {
    static const char *const PARTS[] = {
        "/", "\\", "..", ".", "a", "app", "C:", ":", "?", " ", "é", "\xC3", "NUL", "$"
    };
    static const PathBase BASE = { .app_name = "test", .app_folder = "D:\\apps\\my" };
    Arena                 arena;
    int                   accepted = 0;
    bool                  ok       = arena_create(&arena, 1 << 20);
    for (int i = 0; i < 200'000 && ok; i++) {
        char text[100] = "app/";
        for (uint32_t parts = next_random(8); parts > 0; parts--) {
            strcat(text, PARTS[next_random(sizeof(PARTS) / sizeof(PARTS[0]))]);
        }
        Error          error = {};
        const wchar_t *full  = path_expand(&arena, &BASE, text_of(text), &error);
        accepted += full != nullptr;
        ok = full != nullptr ? path_is_inside(full, L"\\\\?\\D:\\apps\\my") && wcsstr(full, L"\\..\\") == nullptr
                             : error.code != nullptr;
        arena_reset(&arena, 0);
    }
    check(ok && accepted > 1000, "200,000 random paths stay below their folder or are refused", "one does not");
    arena_destroy(&arena);
}

// ---- Scripts. ROOT is the folder of this test, with the folders in/, out/ and read/

#define FAILS(call, code) "do local v, e = " call " assert(v == nil and e.code == '" code "', tostring(e or v)) end\n"

static const Script SCRIPTS[] = {
    { "a file is written and read",
      "assert(fs.write(ROOT .. 'in/a.txt', 'one\\0two') == true)\n"
      "assert(assert(fs.read(ROOT .. 'in/a.txt')) == 'one\\0two')\n"
      "assert(fs.write(ROOT .. 'in/a.txt', '')) assert(fs.read(ROOT .. 'in/a.txt') == '')",
      nullptr },
    { "a large file survives",
      "local text = ('0123456789abcde\\n'):rep(700000) assert(fs.write(ROOT .. 'in/big', text))\n"
      "assert(fs.read(ROOT .. 'in/big') == text and fs.info(ROOT .. 'in/big').size == #text)\n"
      "assert(fs.remove(ROOT .. 'in/big'))",
      nullptr },
    { "nothing is left of writing",
      "for _, f in ipairs(assert(fs.list(ROOT .. 'in'))) do assert(not f.name:find('tmp')) end", nullptr },
    { "text is appended",
      "assert(fs.append(ROOT .. 'in/log.txt', 'a')) assert(fs.append(ROOT .. 'in/log.txt', 'b'))\n"
      "assert(fs.read(ROOT .. 'in/log.txt') == 'ab')",
      nullptr },
    { "many tasks write one file, and it is always whole",
      "local tasks = {} for i = 1, 30 do tasks[i] = async.start(function()\n"
      "fs.write(ROOT .. 'in/same', tostring(i % 10):rep(50000)) local t = fs.read(ROOT .. 'in/same')\n"
      "assert(t == nil or #t == 50000 and t == t:sub(1, 1):rep(50000)) end) end\n"
      "for _, t in ipairs(tasks) do t:wait() end",
      nullptr },
    { "a folder is listed",
      "assert(fs.create_folder(ROOT .. 'in/list/sub/deep')) assert(fs.write(ROOT .. 'in/list/é.txt', 'abc'))\n"
      "local l = assert(fs.list(ROOT .. 'in/list')) assert(#l == 2 and l[1].name == 'sub' and l[1].is_folder)\n"
      "assert(l[2].name == 'é.txt' and l[2].size == 3 and not l[2].is_folder and not l[2].is_link)\n"
      "assert(math.abs(l[2].modified - time.unix()) < 60)",
      nullptr },
    { "a file is described",
      "local i = assert(fs.info(ROOT .. 'in/list/é.txt')) assert(i.name == 'é.txt' and i.size == 3)\n"
      "assert(fs.info(ROOT .. 'in/list').is_folder)",
      nullptr },
    { "folders are created with those above",
      "assert(fs.create_folder(ROOT .. 'in/a/b/c/')) assert(fs.create_folder(ROOT .. 'in/a/b/c'))\n"
      "assert(fs.create_folder(ROOT .. 'in') and fs.info(ROOT .. 'in/a/b/c').is_folder)\n" FAILS(
          "fs.create_folder(ROOT .. 'in/log.txt')", "exists")
          FAILS("fs.create_folder(ROOT .. 'in/log.txt/x')", "not_found"),
      nullptr },
    { "files are moved, copied and removed",
      "assert(fs.write(ROOT .. 'in/x', 'x')) assert(fs.copy(ROOT .. 'in/x', ROOT .. 'in/y'))\n"
      "assert(fs.move(ROOT .. 'in/y', ROOT .. 'in/z') and fs.read(ROOT .. 'in/z') == 'x')\n" FAILS(
          "fs.copy(ROOT .. 'in/x', ROOT .. 'in/z')", "exists")
          FAILS("fs.move(ROOT .. 'in/x', ROOT .. 'in/z')", "exists")
              FAILS("fs.read(ROOT .. 'in/y')", "not_found") "assert(fs.remove(ROOT .. 'in/z'))\n" FAILS(
                  "fs.remove(ROOT .. 'in/z')", "not_found") FAILS("fs.remove(ROOT .. 'in/a')", "not_empty"),
      nullptr },
    { "a folder is moved", "assert(fs.move(ROOT .. 'in/a', ROOT .. 'in/moved') and fs.info(ROOT .. 'in/moved/b/c'))",
      nullptr },
    { "missing files have their own code",
      FAILS("fs.read(ROOT .. 'in/none')", "not_found") FAILS("fs.list(ROOT .. 'in/none')", "not_found")
          FAILS("fs.info(ROOT .. 'in/none/x')", "not_found") FAILS("fs.write(ROOT .. 'in/none/x', 'x')", "not_found"),
      nullptr },
    { "a folder is no file, and a file no folder",
      FAILS("fs.read(ROOT .. 'in')", "invalid") FAILS("fs.write(ROOT .. 'in/moved', 'x')", "denied")
          FAILS("fs.list(ROOT .. 'in/log.txt')", "not_found"),
      nullptr },
    { "the app has a folder of its own",
      "assert(fs.write('data/settings.json', '{}')) assert(fs.read('data/settings.json') == '{}')\n"
      "assert(#fs.list('data') == 1 and fs.create_folder('data')) assert(fs.remove('data/settings.json'))",
      nullptr },
    { "and reads the folder it lies in",
      "assert(fs.read('app/main.lua') == 'x')\n" FAILS("fs.write('app/main.lua', '')", "denied"), nullptr },
    { "Windows gets full paths",
      "assert(fs.path('app/x/y') == fs.path(ROOT .. 'my-app/x/y') and fs.path('C:/x') == 'C:\\\\x')\n"
      "for _, n in ipairs { 'home', 'desktop', 'documents', 'downloads', 'music', 'pictures', 'videos', 'temp' } do\n"
      "assert(assert(fs.path(n)):find('^%a:\\\\.*[^\\\\]$') or fs.path(n):find('^\\\\\\\\'), n) end\n" FAILS(
          "fs.path('x')", "invalid"),
      nullptr },
    { "paths beyond 260 characters",
      "local p = ROOT .. 'in/' for i = 1, 8 do p = p .. ('long '):rep(9) .. i .. '/' end\n"
      "assert(fs.create_folder(p)) assert(fs.write(p .. 'x.txt', 'far')) assert(#p > 350 and fs.read(p .. 'x.txt') == "
      "'far')\n"
      "assert(fs.list(p)[1].name == 'x.txt' and fs.copy(p .. 'x.txt', p .. 'y.txt') and fs.move(p .. 'y.txt', p .. "
      "'z.txt'))\n"
      "assert(fs.remove(p .. 'x.txt') and fs.remove(p .. 'z.txt'))",
      nullptr },

    { "nothing outside can be used",
      FAILS("fs.read(ROOT .. 'out/secret')", "denied") FAILS("fs.write(ROOT .. 'out/x', '')", "denied")
          FAILS("fs.append(ROOT .. 'out/secret', 'x')", "denied") FAILS("fs.list(ROOT .. 'out')", "denied")
              FAILS("fs.info(ROOT .. 'out/secret')", "denied") FAILS("fs.remove(ROOT .. 'out/secret')", "denied")
                  FAILS("fs.create_folder(ROOT .. 'out/x')", "denied")
                      FAILS("fs.move(ROOT .. 'in/x', ROOT .. 'out/x')", "denied")
                          FAILS("fs.move(ROOT .. 'out/secret', ROOT .. 'in/s')", "denied")
                              FAILS("fs.copy(ROOT .. 'in/x', ROOT .. 'out/x')", "denied")
                                  FAILS("fs.copy(ROOT .. 'out/secret', ROOT .. 'in/s')", "denied"),
      nullptr },
    { "nobody learns what exists outside",
      FAILS("fs.read(ROOT .. 'out/none')", "denied") FAILS("fs.info('home')", "denied"), nullptr },
    { "a folder whose name only begins the same is outside", FAILS("fs.read(ROOT .. 'in2/x')", "denied"), nullptr },
    { "the message names the capability",
      "local _, e = fs.read(ROOT .. 'out/secret') assert(e.message:find(\"'fs.read' in app.toml\", 1, true), "
      "e.message)\n"
      "local _, e = fs.write(ROOT .. 'read/x', 'x') assert(e.message:find(\"'fs.write' in app.toml\", 1, true), "
      "e.message)",
      nullptr },
    { "reading does not allow writing",
      "assert(fs.read(ROOT .. 'read/r') == 'r')\n" FAILS("fs.write(ROOT .. 'read/r', '')", "denied")
          FAILS("fs.remove(ROOT .. 'read/r')", "denied") FAILS("fs.move(ROOT .. 'read/r', ROOT .. 'in/r')", "denied"),
      nullptr },
    { "links do not lead out",
      FAILS("fs.read(ROOT .. 'in/link/secret')", "denied") FAILS("fs.list(ROOT .. 'in/link')", "denied") FAILS(
          "fs.write(ROOT .. 'in/link/new', 'x')", "denied") FAILS("fs.append(ROOT .. 'in/link/secret', 'x')", "denied")
          FAILS("fs.remove(ROOT .. 'in/link/secret')", "denied") FAILS("fs.info(ROOT .. 'in/link/secret')", "denied")
              FAILS("fs.create_folder(ROOT .. 'in/link/new')", "denied")
                  FAILS("fs.move(ROOT .. 'in/x', ROOT .. 'in/link/x')", "denied")
                      FAILS("fs.copy(ROOT .. 'in/link/secret', ROOT .. 'in/s')", "denied"),
      nullptr },
    { "a list says what is a link",
      "for _, f in ipairs(fs.list(ROOT .. 'in')) do assert(f.is_link == (f.name == 'link')) end", nullptr },
    { "removing a link keeps what it leads to", "assert(fs.remove(ROOT .. 'in/link'))", nullptr },
    { "the granted folder itself stays",
      FAILS("fs.remove(ROOT .. 'in')", "denied") FAILS("fs.move(ROOT .. 'in', ROOT .. 'in/x2')", "denied")
          FAILS("fs.write(ROOT .. 'in', 'x')", "denied") FAILS("fs.remove('data')", "denied"),
      nullptr },
    { "wrong paths are errors",
      FAILS("fs.read('notes.txt')", "invalid") FAILS("fs.read(ROOT .. 'in/../out/secret')", "invalid")
          FAILS("fs.read(ROOT .. 'in/x:stream')", "invalid") FAILS("fs.write(ROOT .. 'in/a\\0b', '')", "invalid")
              FAILS("fs.read(('C:/x'):rep(9000))", "invalid"),
      nullptr },
    { "a task that is closed while it reads",
      "for i = 1, 50 do local t = async.start(function() fs.read(ROOT .. 'in/same') end) time.sleep(0) t:close() end",
      nullptr },
};

static void check_scripts(void) {
    static char in[700], read[700], app[700];
    snprintf(in, sizeof(in), "%s/in", g_root);
    snprintf(read, sizeof(read), "%s/read", g_root);
    snprintf(app, sizeof(app), "%s", root_path("my-app", true));
    char  name[64];
    Text  readable[] = { text_of(in), text_of(read) }, writable[] = { text_of(in) };
    Grant grants[] = { { .capability = "fs.read", .values = readable, .count = 2 },
                       { .capability = "fs.write", .values = writable, .count = 1 } };
    snprintf(name, sizeof(name), "test-%lu", GetCurrentProcessId());
    Package package = { .name = name, .folder = app, .grants = grants, .grant_count = 2 };

    bool ok = command("for %%d in (in in2 out read my-app) do @mkdir \"%s%%d\"", root_path("", true)) &&
              root_write("out/secret", "s") && root_write("in2/x", "x") && root_write("read/r", "r") &&
              root_write("my-app/main.lua", "x") &&
              command("mklink /J \"%s\" \"%s\" >nul", root_path("in/link", true), root_path("out", true));
    check(ok, "folders for the tests", "cmd.exe could not create them");

    Running running;
    if (running_start(&running, &package)) {
        lua_State *L = host_state(running.host);
        lua_pushfstring(L, "%s/", g_root);
        lua_setglobal(L, "ROOT");
        running_check(&running, SCRIPTS, sizeof(SCRIPTS) / sizeof(SCRIPTS[0]));
        check(command("if not exist \"%s\" exit 1", root_path("out/secret", true)) &&
                  command("dir /b \"%s\" | find /c /v \"\" | findstr /x 1 >nul", root_path("out", true)),
              "the folder outside is as before", "it is not");
        check(!running_run(&running, "fs.remove('data/x') fs.read()") && running_run(&running, "return"),
              "missing arguments raise", host_error(running.host));
    }
    running_stop(&running);
    command("rmdir \"%%LOCALAPPDATA%%\\Lunette\\%s\"", name); // Only if it is empty, which it should be

    // Without a limit
    Grant all[]                    = { { .capability = "fs.read", .is_all = true },
                                       { .capability = "fs.write", .is_all = true },
                                       { .capability = "fs.drives", .is_all = true } };
    package.grants                 = all;
    package.grant_count            = 3;
    static const Script ANYWHERE[] = {
        { "`true` allows every folder",
          "assert(fs.read(ROOT .. 'out/secret') == 's') assert(fs.write(ROOT .. 'out/new', 'x'))\n"
          "assert(fs.remove(ROOT .. 'out/new') and #fs.list('C:/') > 3 and fs.info('C:/').is_folder)\n" FAILS(
              "fs.write('C:/', 'x')", "invalid"),
          nullptr },
        { "drives, with their sizes",
          "local c for _, d in ipairs(assert(fs.drives())) do assert(d.path:match '^%u:/$' and d.free <= d.size, "
          "d.path)\n"
          "if d.path == 'C:/' then c = d end end assert(c.size > 1e9 and c.free > 0 and c.is_fixed)\n"
          "assert(fs.info(c.path).is_folder)",
          nullptr },
    };
    if (running_start(&running, &package)) {
        lua_State *L = host_state(running.host);
        lua_pushfstring(L, "%s/", g_root);
        lua_setglobal(L, "ROOT");
        running_check(&running, ANYWHERE, 2);
    }
    running_stop(&running);

    // Without any capability
    package.grant_count           = 0;
    static const Script NOWHERE[] = {
        { "without a capability, only its own folders",
          "assert(fs.read('app/main.lua') == 'x' and fs.list('data'))\n" FAILS("fs.read(ROOT .. 'in/x')", "denied"),
          nullptr },
        { "nor drives", "fs.drives()", "needs the capability 'fs.drives'" },
    };
    if (running_start(&running, &package)) {
        lua_State *L = host_state(running.host);
        lua_pushfstring(L, "%s/", g_root);
        lua_setglobal(L, "ROOT");
        running_check(&running, NOWHERE, 2);
    }
    running_stop(&running);
    check(command("rmdir \"%%LOCALAPPDATA%%\\Lunette\\%s\"", name), "the folder for data goes away", "it does not");
}

// ---- What the user chooses. This takes the place of the dialog

typedef struct {
    Job           job;
    Text          path;
    bool          is_folder;
    const Choice *choice;
} ChooseJob;

static void choose_work(Job *base) {
    ChooseJob *job = (ChooseJob *)base;
    job->choice    = fs_choose(base, job->path, job->is_folder);
}

static CallStatus choose_finish(Job *base, Call *call) {
    const ChooseJob *job = (ChooseJob *)base;
    return fs_keep_choice(call->app, job->choice) ? CALL_OK : call_fail(call, "no_memory", "choose", "no memory");
}

static CallStatus choose(Call *call) {
    ChooseJob *job = job_create(call, sizeof(*job), choose_work);
    if (job != nullptr) {
        job->path       = job_copy(&job->job, call->arguments[0].text);
        job->is_folder  = call->arguments[1].boolean;
        job->job.finish = choose_finish;
    }
    return job_start(call, job != nullptr ? &job->job : nullptr);
}

static const Function CHOOSE[]    = { { "choose", choose, "path: string, is_folder: boolean", "later error", nullptr,
                                        "Acts as the user in a dialog." } };
static const Module   USER_MODULE = { .name = "user", .help = "The user.", .functions = CHOOSE, .function_count = 1 };

static void check_choices(void) {
    static const Module *const MODULES_HERE[] = { &FS_MODULE, &USER_MODULE };
    static const Script        SCRIPTS[]      = {
        { "a file is out of reach before it is chosen", FAILS("fs.read(ROOT .. 'pick/a.txt')", "denied"), nullptr },
        { "a chosen file can be read and written",
          "assert(user.choose(ROOT .. 'pick/a.txt', false)) local a = ROOT .. 'pick/a.txt'\n"
          "assert(fs.read(a) == 'a') assert(fs.write(a, 'new')) assert(fs.append(a, 'er')) assert(fs.read(a) == "
          "'newer')\n"
          "assert(fs.info(a).size == 5)",
          nullptr },
        { "but nothing beside or around it",
          FAILS("fs.read(ROOT .. 'pick/b.txt')", "denied") FAILS("fs.write(ROOT .. 'pick/a.txt2', '')", "denied")
              FAILS("fs.list(ROOT .. 'pick')", "denied") FAILS("fs.write(ROOT .. 'pick/a.txt/x', '')", "denied")
                  FAILS("fs.move(ROOT .. 'pick/a.txt', ROOT .. 'pick/c.txt')", "denied"),
          nullptr },
        { "a new file that was chosen for saving",
          "local n = ROOT .. 'pick/new.txt' assert(user.choose(n, false)) assert(fs.write(n, 'n')) assert(fs.read(n) "
          "== 'n')"
          " assert(fs.write(n, 'm') and fs.read(n) == 'm')",
          nullptr },
        { "a chosen folder with all that is in it",
          "local f = ROOT .. 'folder' assert(user.choose(f, true)) assert(#fs.list(f) == 1)\n"
          "assert(fs.write(f .. '/x', 'x') and fs.create_folder(f .. '/sub') and fs.write(f .. '/sub/y', 'y'))\n"
          "assert(fs.read(f .. '/sub/y') == 'y')\n" FAILS("fs.remove(f)", "denied")
              FAILS("fs.read(ROOT .. 'folder2/z')", "denied"),
          nullptr },
        { "a link in a chosen folder leads nowhere else",
          "local f = ROOT .. 'folder' " FAILS("fs.read(f .. '/link/b.txt')", "denied")
              FAILS("fs.write(f .. '/link/b.txt', '')", "denied"),
          nullptr },
        { "a folder that is replaced by a link after its file was chosen",
          "assert(user.choose(ROOT .. 'swap/b.txt', false) and fs.read(ROOT .. 'swap/b.txt') == 's')", nullptr },
    };
    static const Script AFTER[] = {
        { "is not followed",
          FAILS("fs.read(ROOT .. 'swap/b.txt')", "denied") FAILS("fs.write(ROOT .. 'swap/b.txt', 'x')", "denied"),
          nullptr },
    };
    Package package = { .name = "test-choices" };
    Running running;
    bool    ok = command("for %%d in (pick folder folder2 swap) do @mkdir \"%s%%d\"", root_path("", true)) &&
                 root_write("pick/a.txt", "a") && root_write("pick/b.txt", "b") && root_write("folder2/z", "z") &&
                 root_write("swap/b.txt", "s") &&
                 command("mklink /J \"%s\" \"%s\" >nul", root_path("folder/link", true), root_path("pick", true));
    check(ok, "files for choosing", "cmd.exe could not create them");
    if (running_start_with(&running, &package, MODULES_HERE, 2)) {
        lua_State *L = host_state(running.host);
        lua_pushfstring(L, "%s/", g_root);
        lua_setglobal(L, "ROOT");
        running_check(&running, SCRIPTS, sizeof(SCRIPTS) / sizeof(SCRIPTS[0]));
        ok = command("rmdir /s /q \"%s\" && mklink /J \"%s\" \"%s\" >nul", root_path("swap", true),
                     root_path("swap", true), root_path("pick", true));
        check(ok, "a link takes the place of the folder", "cmd.exe could not create it");
        running_check(&running, AFTER, 1);
    }
    running_stop(&running);
}

int main(void) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    check_paths();
    check_random_paths();
    if (root_create()) {
        check_scripts();
        check_choices();
        root_remove();
    } else {
        check(false, "a folder for the tests", "Windows refuses to create it");
    }
    return test_end();
}
