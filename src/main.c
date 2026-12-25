#include "kernel/reference.h"
#include "modules/modules.h"

#include <fcntl.h>
#include <io.h>

int main(int argc, char **argv) {
    Error error = {};
    bool  ok    = false;
    _setmode(_fileno(stdout), _O_BINARY); // The same bytes everywhere
    if (argc == 3 && strcmp(argv[1], "doc") == 0 && strcmp(argv[2], "reference") == 0) {
        ok = reference_write_markdown(stdout, MODULES, MODULE_COUNT, &error);
    } else if (argc == 3 && strcmp(argv[1], "doc") == 0 && strcmp(argv[2], "types") == 0) {
        ok = reference_write_types(stdout, MODULES, MODULE_COUNT, &error);
    } else {
        error_set(&error, "usage", "lunette", "use `lunette doc reference` or `lunette doc types`");
    }
    if (!ok) {
        fprintf(stderr, "%s: %s\n", error.op, error.message);
    }
    return ok ? 0 : 1;
}
