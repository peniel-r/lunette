const std = @import("std");
const sdl = @import("build-support/sdl/windows.zig");

const c_flags = &.{ "-std=c23", "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-DUNICODE", "-D_UNICODE", "-DNOMINMAX" };
const cpp_flags = &.{ "-std=c++20", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror", "-DUNICODE", "-D_UNICODE", "-DNOMINMAX" };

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
}
