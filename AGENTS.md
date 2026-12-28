# AGENTS.md

Rules for anyone changing this repository, human or AI. Read [DESIGN.md](DESIGN.md) first: its rules are binding.

Before changing anything the user sees, read `D:\repo\AppDesign\AGENTS.md`. Name the rule when you deviate from one.

- C23 everywhere except `src/render/render.cpp`, which is C++20 without exceptions, RTTI or the standard library.
- Names: `module_action` for functions, `PascalCase` for types, `UPPER_CASE` for constants, `g_` for globals. `constexpr` and `enum` instead of `#define`, `nullptr` instead of `NULL`.
- Text is UTF-8. Convert to UTF-16 only where a Windows function needs it.
- Comments say why, or what the code can't show.
- Before writing a helper, search `src/`, then brim (`D:\repo\brim`) and termica (`C:\sandbox\termica`), which already solve many of the same problems.
- Decide who owns each piece of memory before writing the code that allocates it.
- Input from outside (scripts, files, IPC, devices) needs a test with damaged data. A bug fix comes with a test that fails without it.
- `spikes/` holds prototypes that answer one question each. Record the answer in DESIGN.md. Nothing in `src/` may use them.
- New dependencies need a reason in DESIGN.md and an entry in THIRD_PARTY_NOTICES.md.
- Format with `clang-format -i`. Warnings are errors; never disable one to make something pass.
- After changing the description of a function, run `zig build docs`, and look whether `docs/guide.md` is still right. Its code is checked by `tests/docs_test.c`. A new `.c` or `.h` file also goes into the lists in `build.zig`. Then run `zig build test`, `zig build test -Doptimize=debug` and `zig build test-asan`. After a change of what a canvas draws, `zig build bench`.
- `./build.ps1 check` runs all of these for the processor that a release is built for. A release: raise the version in `build.zig.zon`, run it, then `./build.ps1 -Release`, and publish the zip and its checksum from `dist` under the tag `v<version>`. No hosted builds.
- Commit, push or publish only when asked to.
- Report what you didn't test.
