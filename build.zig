const std = @import("std");
const sdl = @import("build-support/sdl/windows.zig");

const c_flags = &.{ "-std=c23", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-DUNICODE", "-D_UNICODE", "-DNOMINMAX" };
const cpp_flags = &.{ "-std=c++20", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror", "-DUNICODE", "-D_UNICODE", "-DNOMINMAX" };

// Without what programs cannot have: io, os, package and debug
const lua_sources: []const []const u8 = &.{
    "lapi.c",     "lauxlib.c", "lbaselib.c", "lcode.c",   "lcorolib.c", "lctype.c",  "ldebug.c",  "ldo.c",
    "ldump.c",    "lfunc.c",   "lgc.c",      "llex.c",    "lmathlib.c", "lmem.c",    "lobject.c", "lopcodes.c",
    "lparser.c",  "lstate.c",  "lstring.c",  "lstrlib.c", "ltable.c",   "ltablib.c", "ltm.c",     "lundump.c",
    "lutf8lib.c", "lvm.c",     "lzio.c",
};

// Everything but src/main.c and the renderer
const lunette_sources: []const []const u8 = &.{
    "src/base/arena.c",
    "src/base/error.c",
    "src/base/log.c",
    "src/platform/file.c",
    "src/kernel/app.c",
    "src/kernel/handle.c",
    "src/kernel/loop.c",
    "src/kernel/module.c",
    "src/kernel/package.c",
    "src/kernel/reference.c",
    "src/bind/bind.c",
    "src/bind/host.c",
    "src/bind/require.c",
    "src/bind/scheduler.c",
    "src/modules/buffer.c",
    "src/modules/log.c",
    "src/modules/time.c",
    "src/run.c",
};
const lunette_headers: []const []const u8 = &.{
    "src/base/arena.h",
    "src/base/error.h",
    "src/base/log.h",
    "src/base/text.h",
    "src/platform/file.h",
    "src/kernel/app.h",
    "src/kernel/handle.h",
    "src/kernel/loop.h",
    "src/kernel/module.h",
    "src/kernel/package.h",
    "src/kernel/reference.h",
    "src/bind/bind.h",
    "src/bind/host.h",
    "src/bind/require.h",
    "src/bind/scheduler.h",
    "src/modules/modules.h",
    "src/run.h",
    "tests/test.h",
};

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.option(std.lang.Optimize, "optimize", "Optimization mode (default: fast)") orelse .fast;
    if (target.result.os.tag != .windows) @panic("Lunette supports Windows only");

    const canvas = b.addExecutable(.{
        .name = "canvas-spike",
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    canvas.root_module.addIncludePath(b.path("src"));
    canvas.root_module.addCSourceFile(.{ .file = b.path("spikes/canvas/main.c"), .flags = c_flags });
    canvas.root_module.addCSourceFile(.{ .file = b.path("src/render/render.cpp"), .flags = cpp_flags });
    canvas.root_module.linkLibrary(sdl.library(b, target, optimize));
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
    toml.root_module.addCSourceFiles(.{ .root = toml_source, .files = &.{"tomlc17.c"}, .flags = &.{"-std=c11"} });

    const lunette = b.addExecutable(.{
        .name = "lunette",
        .win32_manifest = b.path("src/lunette.manifest"),
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    lunette.root_module.addIncludePath(b.path("src"));
    lunette.root_module.addIncludePath(lua_source);
    lunette.root_module.addIncludePath(toml_source);
    lunette.root_module.addCSourceFiles(.{ .files = lunette_sources ++ [_][]const u8{"src/main.c"}, .flags = c_flags });
    lunette.root_module.linkLibrary(lua);
    lunette.root_module.linkLibrary(toml);
    b.installArtifact(lunette);

    const test_step = b.step("test", "Run the tests");
    const asan_step = b.step("test-asan", "Run the tests with AddressSanitizer");
    for ([_][]const u8{ "host", "kernel", "package", "task" }) |name| {
        const source = b.path(b.fmt("tests/{s}_test.c", .{name}));
        const exe = b.addExecutable(.{
            .name = b.fmt("{s}-test", .{name}),
            .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
        });
        exe.root_module.addIncludePath(b.path("src"));
        exe.root_module.addIncludePath(lua_source);
        exe.root_module.addIncludePath(toml_source);
        exe.root_module.addCSourceFiles(.{ .files = lunette_sources, .flags = c_flags });
        exe.root_module.addCSourceFile(.{ .file = source, .flags = c_flags });
        exe.root_module.linkLibrary(lua);
        exe.root_module.linkLibrary(toml);
        exe.root_module.linkSystemLibrary("psapi", .{});
        test_step.dependOn(&b.addRunArtifact(exe).step);
        asan_step.dependOn(addAsanTest(b, name, source, lua_source, toml_source));
    }

    // The program itself, with the example
    const hello = b.addRunArtifact(lunette);
    hello.addArg("run");
    hello.addDirectoryArg(b.path("examples/hello"));
    hello.addArgs(&.{ "Ada", "Zoë" });
    hello.expectStdOutEqual("Hello, Ada!\nHello, Zoë!\n");
    test_step.dependOn(&hello.step);
    const check = b.addRunArtifact(lunette);
    check.addArg("check");
    check.addDirectoryArg(b.path("examples/hello"));
    check.expectStdOutEqual("hello: 2 files are fine\n");
    test_step.dependOn(&check.step);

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

// Zig has no AddressSanitizer for Windows, so this uses LLVM's own Clang
fn addAsanTest(b: *std.Build, name: []const u8, source: std.Build.LazyPath, lua_source: std.Build.LazyPath, toml_source: std.Build.LazyPath) *std.Build.Step {
    const clang = b.addSystemCommand(&.{ "clang", "-g", "-O1", "-fno-omit-frame-pointer", "-fsanitize=address", "-D_CRT_SECURE_NO_WARNINGS" });
    clang.addArgs(c_flags);
    clang.addPrefixedDirectoryArg("-I", b.path("src"));
    clang.addPrefixedDirectoryArg("-isystem", lua_source);
    clang.addPrefixedDirectoryArg("-isystem", toml_source);
    for (lunette_sources) |file| clang.addFileArg(b.path(file));
    clang.addFileArg(source);
    for (lunette_headers) |file| clang.addFileInput(b.path(file));
    clang.addArg("-w"); // The warnings of Lua and tomlc17 are not ours to fix
    for (lua_sources) |file| clang.addFileArg(lua_source.path(b, file));
    clang.addFileArg(toml_source.path(b, "tomlc17.c"));
    clang.addArgs(&.{ "-lpsapi", "-o" });
    const exe = clang.addOutputFileArg(b.fmt("{s}-test-asan.exe", .{name}));
    const run = std.Build.Step.Run.create(b, b.fmt("run {s}-test-asan", .{name}));
    run.addFileArg(exe);
    return &run.step;
}
