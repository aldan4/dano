// SPDX-FileCopyrightText: 2026 Andrei Ilin <ortfero@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

const std = @import("std");

// doctest's REQUIRE family aborts the current test case by throwing, so the test target
// needs exceptions; RTTI comes along because doctest catches by type.
const cxx_test_flags: []const []const u8 = &.{ "-std=c++23", "-Wall", "-Wextra", "-Wpedantic" };
// Release builds: full optimization plus debug info for profiling/crash analysis.
const release_extra: []const []const u8 = &.{ "-O3", "-g" };

fn concat(b: *std.Build, parts: []const []const []const u8) []const []const u8 {
    return std.mem.concat(b.allocator, []const u8, parts) catch @panic("OOM");
}

fn flagsFor(b: *std.Build, base: []const []const u8, optimize: std.builtin.OptimizeMode) []const []const u8 {
    return if (optimize == .Debug) base else concat(b, &.{ base, release_extra });
}

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});

    const doctest = b.dependency("doctest", .{});

    // Unit tests (doctest); the tests themselves live inline in the headers.
    const tests = b.addExecutable(.{
        .name = "dano-test",
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libcpp = true,
            .strip = false,
        }),
    });
    const mod = tests.root_module;
    mod.addIncludePath(b.path("include"));
    mod.addIncludePath(doctest.path(""));
    mod.addCSourceFiles(.{
        .files = &.{"test/test.cpp"},
        .flags = flagsFor(b, cxx_test_flags, optimize),
    });
    b.installArtifact(tests);

    const test_cmd = b.addRunArtifact(tests);
    if (b.args) |args| test_cmd.addArgs(args);
    const test_step = b.step("test", "Build and run unit tests");
    test_step.dependOn(&test_cmd.step);
}
