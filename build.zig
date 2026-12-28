const std = @import("std");
const sdl = @import("build-support/sdl/windows.zig");
const version = @import("build.zig.zon").version;

const c_flags = &.{ "-std=c23", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-DUNICODE", "-D_UNICODE", "-DNOMINMAX" };
const cpp_flags = &.{ "-std=c++20", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror", "-DUNICODE", "-D_UNICODE", "-DNOMINMAX" };

// Without what programs cannot have: io, os, package and debug
const lua_sources: []const []const u8 = &.{
    "lapi.c",     "lauxlib.c", "lbaselib.c", "lcode.c",   "lcorolib.c", "lctype.c",  "ldebug.c",  "ldo.c",
    "ldump.c",    "lfunc.c",   "lgc.c",      "llex.c",    "lmathlib.c", "lmem.c",    "lobject.c", "lopcodes.c",
    "lparser.c",  "lstate.c",  "lstring.c",  "lstrlib.c", "ltable.c",   "ltablib.c", "ltm.c",     "lundump.c",
    "lutf8lib.c", "lvm.c",     "lzio.c",
};

// Everything but src/main.c and render_source
const lunette_sources: []const []const u8 = &.{
    "src/base/arena.c",
    "src/base/error.c",
    "src/base/log.c",
    "src/base/wide.c",
    "src/platform/backdrop.c",
    "src/platform/container.c",
    "src/platform/file.c",
    "src/platform/gamepads.c",
    "src/platform/hash.c",
    "src/platform/meter.c",
    "src/platform/path.c",
    "src/platform/sdl.c",
    "src/platform/winrt.c",
    "src/kernel/app.c",
    "src/kernel/broker.c",
    "src/kernel/event.c",
    "src/kernel/handle.c",
    "src/kernel/job.c",
    "src/kernel/loop.c",
    "src/kernel/module.c",
    "src/kernel/package.c",
    "src/kernel/reference.c",
    "src/kernel/remote.c",
    "src/kernel/wire.c",
    "src/bind/bind.c",
    "src/bind/host.c",
    "src/bind/json.c",
    "src/bind/require.c",
    "src/bind/scheduler.c",
    "src/audio/decode.c",
    "src/audio/mixer.c",
    "src/audio/player.c",
    "src/audio/recorder.c",
    "src/gpu/decode.c",
    "src/gpu/draw.c",
    "src/gpu/glyphs.c",
    "src/gpu/driver.c",
    "src/gpu/gpu.c",
    "src/gpu/polygon.c",
    "src/gpu/shader.c",
    "src/ui/accessible.c",
    "src/ui/arrange.c",
    "src/ui/canvas.c",
    "src/ui/canvas_boxes.c",
    "src/ui/canvas_input.c",
    "src/ui/clock.c",
    "src/ui/keys.c",
    "src/ui/control.c",
    "src/ui/draw.c",
    "src/ui/edit.c",
    "src/ui/icon.c",
    "src/ui/input.c",
    "src/ui/layout.c",
    "src/ui/menu.c",
    "src/ui/parts.c",
    "src/ui/style.c",
    "src/ui/tip.c",
    "src/ui/window.c",
    "src/modules/audio.c",
    "src/modules/buffer.c",
    "src/modules/channel.c",
    "src/modules/clipboard.c",
    "src/modules/dialog.c",
    "src/modules/fs.c",
    "src/modules/gamepad.c",
    "src/modules/gpu.c",
    "src/modules/hid.c",
    "src/modules/log.c",
    "src/modules/net.c",
    "src/modules/notification.c",
    "src/modules/painter_layout.c",
    "src/modules/pipe.c",
    "src/modules/power.c",
    "src/modules/process.c",
    "src/modules/program.c",
    "src/modules/serial.c",
    "src/modules/system.c",
    "src/modules/time.c",
    "src/modules/ui.c",
    "src/run.c",
    "src/store.c",
};
const lunette_headers: []const []const u8 = &.{
    "src/base/arena.h",
    "src/base/color.h",
    "src/base/error.h",
    "src/base/log.h",
    "src/base/text.h",
    "src/base/wide.h",
    "src/platform/backdrop.h",
    "src/platform/container.h",
    "src/platform/file.h",
    "src/platform/gamepads.h",
    "src/platform/hash.h",
    "src/platform/meter.h",
    "src/platform/path.h",
    "src/platform/sdl.h",
    "src/platform/winrt.h",
    "src/kernel/app.h",
    "src/kernel/broker.h",
    "src/kernel/event.h",
    "src/kernel/handle.h",
    "src/kernel/job.h",
    "src/kernel/loop.h",
    "src/kernel/module.h",
    "src/kernel/package.h",
    "src/kernel/reference.h",
    "src/kernel/remote.h",
    "src/kernel/wire.h",
    "src/bind/bind.h",
    "src/bind/host.h",
    "src/bind/json.h",
    "src/bind/require.h",
    "src/bind/scheduler.h",
    "src/audio/decode.h",
    "src/audio/mixer.h",
    "src/audio/player.h",
    "src/audio/recorder.h",
    "src/audio/ring.h",
    "src/gpu/decode.h",
    "src/gpu/draw.h",
    "src/gpu/glyphs.h",
    "src/gpu/picture.h",
    "src/gpu/driver.h",
    "src/gpu/gpu.h",
    "src/gpu/polygon.h",
    "src/gpu/shader.h",
    "assets/lunette.png",
    "src/gpu/shaders/canvas_pixel.dxil",
    "src/gpu/shaders/canvas_vertex.dxil",
    "src/render/render.h",
    "src/ui/accessible.h",
    "src/ui/arrange.h",
    "src/ui/canvas.h",
    "src/ui/clock.h",
    "src/ui/keys.h",
    "src/ui/motion.h",
    "src/ui/edit.h",
    "src/ui/ui.h",
    "src/modules/channel.h",
    "src/modules/dialog.h",
    "src/modules/buffer.h",
    "src/modules/fs.h",
    "src/modules/modules.h",
    "src/modules/painter.h",
    "src/modules/program.h",
    "src/run.h",
    "src/store.h",
    "tests/pixels.h",
    "tests/script_test.h",
    "tests/test.h",
    "tests/window_test.h",
};

// The Windows Runtime, which has another name in the libraries of the Windows SDK
const winrt_libraries: []const []const u8 = &.{ "api-ms-win-core-winrt-l1-1-0", "api-ms-win-core-winrt-string-l1-1-0" };
const lunette_libraries: []const []const u8 = &.{
    "advapi32", "bcrypt", "d2d1",  "d3d11", "dcomp",    "dwmapi",   "dwrite",   "dxgi",    "dxguid",  "gdi32",  "hid",     "iphlpapi",
    "imm32",    "mfuuid", "ntdll", "ole32", "oleaut32", "powrprof", "setupapi", "shell32", "shlwapi", "user32", "userenv", "uuid",
    "winhttp",
};
const render_source = "src/render/render.cpp";

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.option(std.lang.Optimize, "optimize", "Optimization mode (default: fast)") orelse .fast;
    if (target.result.os.tag != .windows) @panic("Lunette supports Windows only");

    const sdl_library = sdl.library(b, target, optimize);
    const canvas = b.addExecutable(.{
        .name = "canvas-spike",
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    canvas.root_module.addIncludePath(b.path("src"));
    canvas.root_module.addCSourceFile(.{ .file = b.path("spikes/canvas/main.c"), .flags = c_flags });
    canvas.root_module.addCSourceFile(.{ .file = b.path("src/render/render.cpp"), .flags = cpp_flags });
    canvas.root_module.addWin32ResourceFile(.{ .file = b.path("src/lunette.rc") });
    canvas.root_module.linkLibrary(sdl_library);
    for ([_][]const u8{ "d2d1", "d3d11", "dcomp", "dwmapi", "dwrite", "dxgi", "dxguid", "gdi32", "ole32", "psapi", "user32", "uuid" }) |name|
        canvas.root_module.linkSystemLibrary(name, .{});
    b.installArtifact(canvas);

    const run = b.addRunArtifact(canvas);
    run.addPassthruArgs();
    b.step("spike-canvas", "Check an SDL_GPU canvas inside a Direct2D window (shows a small window for a few seconds)").dependOn(&run.step);

    const lua_source = b.dependency("lua", .{}).path("src");
    const lua = b.addLibrary(.{
        .name = "lua",
        .linkage = .static,
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true, .sanitize_c = .off }),
    });
    lua.root_module.addCSourceFiles(.{ .root = lua_source, .files = lua_sources, .flags = &.{"-std=c99"} });

    const toml_source = b.dependency("tomlc17", .{}).path("src");
    const toml = b.addLibrary(.{
        .name = "toml",
        .linkage = .static,
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    const clay_source = b.dependency("clay", .{}).path(""); // One header, for src/ui/arrange.c
    toml.root_module.addCSourceFiles(.{ .root = toml_source, .files = &.{"tomlc17.c"}, .flags = &.{"-std=c11"} });

    // Everything but main, compiled once for the program and all tests
    const core = b.addLibrary(.{
        .name = "lunette-core",
        .linkage = .static,
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    core.root_module.addIncludePath(b.path("src"));
    core.root_module.addIncludePath(lua_source);
    core.root_module.addIncludePath(toml_source);
    core.root_module.addSystemIncludePath(clay_source);
    core.root_module.addSystemIncludePath(b.path("build-support/clay"));
    core.root_module.addCSourceFiles(.{ .files = lunette_sources, .flags = c_flags });
    core.root_module.addCSourceFile(.{ .file = b.path(render_source), .flags = cpp_flags });
    core.root_module.linkLibrary(lua);
    core.root_module.linkLibrary(toml);
    core.root_module.linkLibrary(sdl_library);
    for (lunette_libraries ++ winrt_libraries) |name| core.root_module.linkSystemLibrary(name, .{});

    const lunette = b.addExecutable(.{
        .name = "lunette",
        .win32_manifest = b.path("src/lunette.manifest"),
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    lunette.root_module.addIncludePath(b.path("src"));
    lunette.root_module.addCSourceFile(.{ .file = b.path("src/main.c"), .flags = c_flags });
    lunette.root_module.addCMacro("LUNETTE_VERSION", "\"" ++ version ++ "\"");
    lunette.root_module.addWin32ResourceFile(.{ .file = b.path("src/lunette.rc") });
    lunette.root_module.linkLibrary(core);
    b.installArtifact(lunette);

    const only = b.option([]const u8, "test", "Run only the tests in tests/<name>_test.c");
    var found = only == null;
    const test_step = b.step("test", "Run the tests");
    const asan_step = b.step("test-asan", "Run the tests with AddressSanitizer");
    const asan = Asan.init(b, lua_source, toml_source, clay_source, sdl_library);
    for ([_][]const u8{ "accessible", "arrange", "audio", "canvas", "device", "docs", "draw", "edit", "event", "fs", "gamepad", "gpu", "host", "icon", "isolation", "kernel", "look", "net", "package", "process", "system", "task", "ui" }) |name| {
        if (only != null and !std.mem.eql(u8, only.?, name)) continue;
        found = true;
        const source = b.path(b.fmt("tests/{s}_test.c", .{name}));
        const exe = b.addExecutable(.{
            .name = b.fmt("{s}-test", .{name}),
            .win32_manifest = b.path("src/lunette.manifest"),
            .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
        });
        exe.root_module.addIncludePath(b.path("src"));
        exe.root_module.addIncludePath(lua_source);
        exe.root_module.addIncludePath(toml_source);
        exe.root_module.addCSourceFile(.{ .file = source, .flags = c_flags });
        exe.root_module.addWin32ResourceFile(.{ .file = b.path("src/lunette.rc") });
        exe.root_module.linkLibrary(core);
        exe.root_module.linkLibrary(lua); // Its headers and those of SDL
        exe.root_module.linkLibrary(sdl_library);
        for ([_][]const u8{ "psapi", "ws2_32" }) |library| exe.root_module.linkSystemLibrary(library, .{});
        b.step(b.fmt("{s}-exe", .{name}), b.fmt("Build zig-out/bin/{s}-test.exe, whose argument chooses tests", .{name})).dependOn(&b.addInstallArtifact(exe, .{}).step);
        test_step.dependOn(&b.addRunArtifact(exe).step);
        asan_step.dependOn(asan.addTest(name, source));
    }

    if (!found) @panic("there are no tests with this name");

    const bench = b.addExecutable(.{
        .name = "frame-bench",
        .win32_manifest = b.path("src/lunette.manifest"),
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    bench.root_module.addIncludePath(b.path("src"));
    bench.root_module.addIncludePath(lua_source);
    bench.root_module.addIncludePath(toml_source);
    bench.root_module.addCSourceFile(.{ .file = b.path("bench/frame.c"), .flags = c_flags });
    bench.root_module.addWin32ResourceFile(.{ .file = b.path("src/lunette.rc") });
    bench.root_module.linkLibrary(core);
    bench.root_module.linkLibrary(lua);
    bench.root_module.linkLibrary(sdl_library);
    bench.root_module.linkSystemLibrary("psapi", .{});
    const run_bench = b.addRunArtifact(bench);
    run_bench.has_side_effects = true;
    b.step("bench", "Measure what a frame with 1,000 shapes costs").dependOn(&run_bench.step);

    // The program itself, with the example
    const hello = b.addRunArtifact(lunette);
    hello.addArg("run");
    hello.addDirectoryArg(b.path("examples/hello"));
    hello.addArgs(&.{ "Ada", "Zoë" });
    hello.expectStdOutEqual("Hello, Ada!\nHello, Zoë!\n");
    test_step.dependOn(&hello.step);
    const says_version = b.addRunArtifact(lunette);
    says_version.addArg("version");
    says_version.expectStdOutEqual("lunette " ++ version ++ "\n");
    test_step.dependOn(&says_version.step);
    for ([_][2][]const u8{ .{ "beats", "2 files are" }, .{ "board", "2 files are" }, .{ "comets", "1 file is" }, .{ "focus", "1 file is" }, .{ "hello", "2 files are" }, .{ "merchant", "1 file is" }, .{ "navidrome", "7 files are" }, .{ "notes", "1 file is" }, .{ "pc", "1 file is" }, .{ "pixels", "2 files are" }, .{ "processes", "1 file is" }, .{ "settings", "1 file is" }, .{ "synth", "1 file is" }, .{ "water", "1 file is" }, .{ "weather", "1 file is" }, .{ "widgets", "6 files are" }, .{ "wmstack", "1 file is" } }) |example| {
        const check = b.addRunArtifact(lunette);
        check.addArg("check");
        check.addDirectoryArg(b.path(b.fmt("examples/{s}", .{example[0]})));
        check.expectStdOutEqual(b.fmt("{s}: {s} fine\n", .{ example[0], example[1] }));
        test_step.dependOn(&check.step);
    }

    // The reference is written from the descriptions of the modules
    const docs_step = b.step("docs", "Write docs/reference.md and docs/types.lua");
    const docs = b.addUpdateSourceFiles();
    docs_step.dependOn(&docs.step);
    for ([_][2][]const u8{ .{ "reference", "docs/reference.md" }, .{ "types", "docs/types.lua" } }) |doc| {
        const write = b.addRunArtifact(lunette);
        write.addArgs(&.{ "doc", doc[0] });
        const written = write.captureStdOut(.{});
        docs.addCopyFileToSource(written, doc[1]);
        const compare = b.addSystemCommand(&.{ "git", "diff", "--no-index", "--exit-code", "--ignore-cr-at-eol" });
        compare.addFileArg(b.path(doc[1]));
        compare.addFileArg(written);
        compare.expectExitCode(0);
        test_step.dependOn(&compare.step);
    }
    const calls = b.addExecutable(.{
        .name = "calls-spike",
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    calls.root_module.addIncludePath(b.path("src"));
    calls.root_module.addIncludePath(lua_source);
    calls.root_module.addCSourceFiles(.{ .files = &.{ "src/bind/host.c", "spikes/calls/main.c" }, .flags = c_flags });
    calls.root_module.linkLibrary(lua);
    calls.root_module.linkSystemLibrary("psapi", .{});
    b.step("spike-calls", "Measure calls between Lua and C").dependOn(&b.addRunArtifact(calls).step);
}

// Zig has no AddressSanitizer for Windows, so this uses LLVM's own Clang. Each file is compiled once for all tests
const Asan = struct {
    b: *std.Build,
    includes: [6]std.Build.LazyPath,
    objects: []std.Build.LazyPath,
    sdl_library: *std.Build.Step.Compile,

    fn init(b: *std.Build, lua_source: std.Build.LazyPath, toml_source: std.Build.LazyPath, clay_source: std.Build.LazyPath, sdl_library: *std.Build.Step.Compile) Asan {
        var self: Asan = .{
            .b = b,
            .includes = .{ b.path("src"), lua_source, toml_source, clay_source, b.path("build-support/clay"), b.dependency("sdl", .{}).path("include") },
            .objects = b.allocator.alloc(std.Build.LazyPath, lunette_sources.len + lua_sources.len + 3) catch @panic("OOM"),
            .sdl_library = sdl_library,
        };
        for (lunette_sources, 0..) |file, i| self.objects[i] = self.compile(b.path(file), c_flags);
        for (lua_sources, lunette_sources.len..) |file, i| self.objects[i] = self.compile(lua_source.path(b, file), &.{ "-std=c99", "-w" });
        const rest = self.objects[lunette_sources.len + lua_sources.len ..];
        rest[0] = self.compile(toml_source.path(b, "tomlc17.c"), &.{ "-std=c11", "-w" });
        rest[1] = self.compile(b.path(render_source), cpp_flags);

        // Without the manifest, Windows gives the program an old comctl32, which has no dialogs for questions
        const files = b.addWriteFiles();
        _ = files.addCopyFile(b.path("src/lunette.manifest"), "lunette.manifest");
        _ = files.addCopyFile(b.path("assets/lunette.ico"), "lunette.ico");
        const windres = b.addSystemCommand(&.{ "windres", "-O", "coff" });
        windres.addPrefixedDirectoryArg("-I", files.getDirectory());
        windres.addFileArg(files.add("manifest.rc", "1 24 \"lunette.manifest\"\n1 ICON \"lunette.ico\"\n"));
        rest[2] = windres.addOutputFileArg("manifest.o");
        return self;
    }

    fn compile(self: Asan, source: std.Build.LazyPath, flags: []const []const u8) std.Build.LazyPath {
        const clang = self.b.addSystemCommand(&.{ "clang", "-c", "-g", "-O1", "-fno-omit-frame-pointer", "-fsanitize=address", "-D_CRT_SECURE_NO_WARNINGS", "-D_WIN32_WINNT=0x0A00" });
        clang.addArgs(flags);
        clang.addPrefixedDirectoryArg("-I", self.includes[0]);
        for (self.includes[1..]) |include| clang.addPrefixedDirectoryArg("-isystem", include);
        clang.addFileArg(source);
        for (lunette_headers) |file| clang.addFileInput(self.b.path(file));
        clang.addArg("-o");
        return clang.addOutputFileArg("object.o");
    }

    fn addTest(self: Asan, name: []const u8, source: std.Build.LazyPath) *std.Build.Step {
        const b = self.b;
        const link = b.addSystemCommand(&.{ "clang", "-g", "-fsanitize=address" });
        link.addFileArg(self.compile(source, c_flags));
        for (self.objects) |object| link.addFileArg(object);
        link.addArtifactArg(self.sdl_library); // Without AddressSanitizer, which still checks what it gets from us
        for (lunette_libraries) |library| link.addArg(b.fmt("-l{s}", .{library}));
        link.addArgs(&.{ "-lruntimeobject", "-lpsapi", "-lws2_32", "-lversion", "-lwinmm", "-o" });
        const exe = link.addOutputFileArg(b.fmt("{s}-test-asan.exe", .{name}));
        const run = std.Build.Step.Run.create(b, b.fmt("run {s}-test-asan", .{name}));
        run.addFileArg(exe);
        return &run.step;
    }
};
