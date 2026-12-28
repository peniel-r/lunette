#include "kernel/reference.h"
#include "modules/modules.h"
#include "run.h"
#include "store.h"

#include <fcntl.h>
#include <io.h>
#include <windows.h>

// What shaders of apps include
static const char SHADER_FILE[] = {
#embed "gpu/shaders/lunette.hlsli"
};

static const char USAGE[] =
    "lunette run <folder> [arguments]   Runs an app, a folder with app.toml and main.lua\n"
    "lunette run --isolated <folder> [arguments]   The same in a container, as an app that you do not trust\n"
    "lunette install <folder> [--yes]   Copies an app of others, after saying what it may do\n"
    "lunette start <name> [arguments]   Runs an installed app, always in a container\n"
    "lunette list                       Says which apps are installed\n"
    "lunette uninstall <name> [--yes]   Deletes an installed app and its data\n"
    "lunette check <folder>             Looks for mistakes in an app without running it\n"
    "lunette doc reference              Writes what scripts can use, as Markdown\n"
    "lunette doc types                  The same for editors, as types\n"
    "lunette doc shader                 Writes the file that shaders of apps include\n"
    "lunette version                    Says which version this is\n";

// lunette.manifest makes the arguments UTF-8
int main(int argc, char **argv) {
    const char *command = argc > 1 ? argv[1] : "", *what = argc > 2 ? argv[2] : "";
    Error       error = {};
    bool        ok    = false;
    UINT        page  = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
    _setmode(_fileno(stdout), _O_BINARY); // The same bytes everywhere
    bool is_agreed = argc == 4 && strcmp(argv[3], "--yes") == 0;
    if (strcmp(command, "run") == 0 && argc > 3 && strcmp(what, "--isolated") == 0) {
        ok = store_try(argv[3], (const char *const *)argv + 4, argc - 4);
    } else if (strcmp(command, "install") == 0 && (argc == 3 || is_agreed)) {
        ok = store_install(what, is_agreed);
    } else if (strcmp(command, "start") == 0 && argc > 2) {
        ok = store_start(what, (const char *const *)argv + 3, argc - 3);
    } else if (strcmp(command, "list") == 0 && argc == 2) {
        ok = store_list();
    } else if (strcmp(command, "uninstall") == 0 && (argc == 3 || is_agreed)) {
        ok = store_uninstall(what, is_agreed);
    } else if (strcmp(command, "run") == 0 && argc > 2) {
        ok = run_app(what, (const char *const *)argv + 3, argc - 3);
    } else if (strcmp(command, "isolated") == 0 && argc == 4) {
        ok = run_inside(what, argv[3]);
    } else if (strcmp(command, "check") == 0 && argc == 3) {
        ok = run_check(what);
    } else if (strcmp(command, "doc") == 0 && argc == 3 && strcmp(what, "reference") == 0) {
        ok = reference_write_markdown(stdout, MODULES, MODULE_COUNT, &error);
    } else if (strcmp(command, "doc") == 0 && argc == 3 && strcmp(what, "types") == 0) {
        ok = reference_write_types(stdout, MODULES, MODULE_COUNT, &error);
    } else if (strcmp(command, "doc") == 0 && argc == 3 && strcmp(what, "shader") == 0) {
        ok = fwrite(SHADER_FILE, 1, sizeof(SHADER_FILE), stdout) == sizeof(SHADER_FILE);
    } else if (strcmp(command, "version") == 0 && argc == 2) {
        ok = fputs("lunette " LUNETTE_VERSION "\n", stdout) >= 0; // From build.zig.zon
    } else {
        fputs(USAGE, stderr);
    }
    if (error.code != nullptr) {
        fprintf(stderr, "%s: %s\n", error.op, error.message);
    }
    SetConsoleOutputCP(page); // It belongs to the console, which goes on
    return ok ? 0 : 1;
}
