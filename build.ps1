<#
.SYNOPSIS
    Build, package, install or test Lunette. Needs Zig 0.17.1. The build itself is described in build.zig.
.PARAMETER Task
    build  Compile to zig-out/release (default)
    test   Run the tests, optimized and with the checks of a debug build
    asan   Run the tests with AddressSanitizer (LLVM Clang)
    bench  Measure what a frame costs
    check  test, asan and bench: run this before a commit
.PARAMETER Release
    Build and write a release zip and its SHA256 file to dist.
.PARAMETER Install
    Build the release package (as -Release), copy it to -InstallDir and add that folder to the user PATH.
.PARAMETER InstallDir
    Install location for -Install. Defaults to %LOCALAPPDATA%\Programs\lunette.
.PARAMETER NoPath
    With -Install: do not add the install directory to the user PATH.
.EXAMPLE
    pwsh -File ./build.ps1 -Release
    pwsh -File ./build.ps1 -Install
    pwsh -File ./build.ps1 check
#>
[CmdletBinding()]
param(
    [ValidateSet('build', 'test', 'asan', 'bench', 'check')]
    [string] $Task = 'build',
    [switch] $Release,
    [switch] $Install,
    [ValidateNotNullOrEmpty()]
    [string] $InstallDir,
    [switch] $NoPath
)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
Set-Location $PSScriptRoot

if (-not $Install -and ($InstallDir -or $NoPath)) { throw '-InstallDir and -NoPath require -Install.' }
$package = $Release -or $Install
if ($package -and $Task -ne 'build') { throw '-Release and -Install cannot be combined with a task.' }

$zigVersion = '0.17.1'
if (-not (Get-Command zig -ErrorAction Ignore) -or (zig version) -ne $zigVersion) {
    throw "Zig $zigVersion must be on PATH: https://ziglang.org/download/"
}
if ($Task -in 'asan', 'check' -and -not (Get-Command clang -ErrorAction Ignore)) {
    throw 'The asan task needs LLVM Clang with its AddressSanitizer runtime on PATH, for example llvm-mingw.'
}

function Invoke-Zig {
    # Without a target, Zig compiles for the processor of this PC, and others may lack its instructions. The tests run
    # what is released
    & zig build -Dtarget=x86_64-windows @args | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "zig build $args failed ($LASTEXITCODE)." }
}

switch ($Task) {
    'build' {
        Invoke-Zig --prefix zig-out/release
        $exe = Join-Path $PSScriptRoot 'zig-out/release/bin/lunette.exe'
        if ($package) {
            $packageArgs = @{ Exe = $exe; Install = $Install; NoPath = $NoPath }
            if ($InstallDir) { $packageArgs.InstallDir = $InstallDir }
            ./tools/package.ps1 @packageArgs
        } else {
            Write-Host "==> Built $exe" -ForegroundColor Green
        }
    }
    { $_ -in 'test', 'check' } { Invoke-Zig test; Invoke-Zig test -Doptimize=debug }
    { $_ -in 'asan', 'check' } { Invoke-Zig test-asan }
    { $_ -in 'bench', 'check' } { Invoke-Zig bench }
}
