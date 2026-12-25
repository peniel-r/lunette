const std = @import("std");
const sdl = @import("build-support/sdl/windows.zig");

const c_flags = &.{ "-std=c23", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-DUNICODE", "-D_UNICODE", "-DNOMINMAX" };
const cpp_flags = &.{ "-std=c++20", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror", "-DUNICODE", "-D_UNICODE", "-DNOMINMAX" };

// Without what programs cannot have: io, os, package and debug
const lua_sources = &.{
    "lapi.c",     "lauxlib.c", "lbaselib.c", "lcode.c",   "lcorolib.c", "lctype.c",  "ldebug.c",  "ldo.c",
    "ldump.c",    "lfunc.c",   "lgc.c",      "llex.c",    "lmathlib.c", "lmem.c",    "lobject.c", "lopcodes.c",
    "lparser.c",  "lstate.c",  "lstring.c",  "lstrlib.c", "ltable.c",   "ltablib.c", "ltm.c",     "lundump.c",
    "lutf8lib.c", "lvm.c",     "lzio.c",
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

    const host_test = b.addExecutable(.{
        .name = "host-test",
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    host_test.root_module.addIncludePath(b.path("src"));
    host_test.root_module.addIncludePath(lua_source);
    host_test.root_module.addCSourceFiles(.{ .files = &.{ "src/bind/host.c", "tests/host_test.c" }, .flags = c_flags });
    host_test.root_module.linkLibrary(lua);
    host_test.root_module.linkSystemLibrary("psapi", .{});
    b.step("test", "Run the tests").dependOn(&b.addRunArtifact(host_test).step);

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

    // Zig has no AddressSanitizer for Windows, so this uses LLVM's own Clang
    const clang = b.addSystemCommand(&.{ "clang", "-g", "-O1", "-fno-omit-frame-pointer", "-fsanitize=address", "-D_CRT_SECURE_NO_WARNINGS" });
    clang.addArgs(c_flags);
    clang.addPrefixedDirectoryArg("-I", b.path("src"));
    clang.addPrefixedDirectoryArg("-isystem", lua_source);
    clang.addFileArg(b.path("src/bind/host.c"));
    clang.addFileArg(b.path("tests/host_test.c"));
    clang.addFileInput(b.path("src/bind/host.h"));
    clang.addArg("-w"); // Lua's own warnings are not ours to fix
    inline for (lua_sources) |name| clang.addFileArg(lua_source.path(b, name));
    clang.addArgs(&.{ "-lpsapi", "-o" });
    const asan_test = clang.addOutputFileArg("host-test-asan.exe");
    const run_asan = std.Build.Step.Run.create(b, "run host-test-asan");
    run_asan.addFileArg(asan_test);
    b.step("test-asan", "Run the tests with AddressSanitizer").dependOn(&run_asan.step);
}
