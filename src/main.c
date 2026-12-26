#include "kernel/reference.h"
#include "modules/modules.h"
#include "run.h"

#include <fcntl.h>
#include <io.h>
#include <windows.h>

// What shaders of apps include
static const char SHADER_FILE[] = {
#embed "gpu/shaders/lunette.hlsli"
};

static const char USAGE[] = "lunette run <folder> [arguments]   Runs an app, a folder with app.toml and main.lua\n"
                            "lunette check <folder>             Looks for mistakes in an app without running it\n"
                            "lunette doc reference              Writes what scripts can use, as Markdown\n"
                            "lunette doc types                  The same for editors, as types\n"
                            "lunette doc shader                 Writes the file that shaders of apps include\n";

// lunette.manifest makes the arguments UTF-8
int main(int argc, char **argv) {
    const char *command = argc > 1 ? argv[1] : "", *what = argc > 2 ? argv[2] : "";
    Error       error = {};
    bool        ok    = false;
    UINT        page  = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
    _setmode(_fileno(stdout), _O_BINARY); // The same bytes everywhere
    if (strcmp(command, "run") == 0 && argc > 2) {
        ok = run_app(what, (const char *const *)argv + 3, argc - 3);
    } else if (strcmp(command, "check") == 0 && argc == 3) {
        ok = run_check(what);
    } else if (strcmp(command, "doc") == 0 && argc == 3 && strcmp(what, "reference") == 0) {
        ok = reference_write_markdown(stdout, MODULES, MODULE_COUNT, &error);
    } else if (strcmp(command, "doc") == 0 && argc == 3 && strcmp(what, "types") == 0) {
        ok = reference_write_types(stdout, MODULES, MODULE_COUNT, &error);
    } else if (strcmp(command, "doc") == 0 && argc == 3 && strcmp(what, "shader") == 0) {
        ok = fwrite(SHADER_FILE, 1, sizeof(SHADER_FILE), stdout) == sizeof(SHADER_FILE);
    } else {
        fputs(USAGE, stderr);
    }
    if (error.code != nullptr) {
        fprintf(stderr, "%s: %s\n", error.op, error.message);
    }
    SetConsoleOutputCP(page); // It belongs to the console, which goes on
    return ok ? 0 : 1;
}
