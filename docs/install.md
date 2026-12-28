# Install and build

## From the zip

1. Get `lunette-<version>-windows-x86_64.zip` from the [latest release](https://github.com/peniel-r/lunette/releases/latest) and extract it anywhere. `lunette.exe` needs none of the other files.
2. Open a terminal in that folder and try an example: `./lunette run examples/settings`.
3. Optional: add the folder to your `PATH`, so that `lunette` works everywhere.

Lunette is not signed, so Windows may warn you the first time. The `.sha256` file next to the zip lets you check the download.

It needs 64-bit Windows, and is developed and tested on Windows 11.

## From the source

Needs PowerShell 7, git and [Zig 0.17.1](https://ziglang.org/download/). The first build compiles SDL, which takes a minute or two.

```powershell
./build.ps1           # build zig-out/release/bin/lunette.exe
./build.ps1 -Install  # or install it
```

`-Install` copies Lunette to `%LOCALAPPDATA%\Programs\lunette` and adds that folder to your user `PATH`. Run it again to update; close your apps first. Choose another folder with `-InstallDir`, and leave `PATH` alone with `-NoPath`.

## Remove

Delete the folder and its entry in `PATH`. `lunette uninstall <name>` deletes an app that you have installed. What is left are the data of your own apps in `%LOCALAPPDATA%\Lunette`, and the installed apps in `%LOCALAPPDATA%\Lunette Apps`.

## Work on it

```powershell
./build.ps1 check    # all of the following; needs LLVM's Clang
./build.ps1 test     # tests, optimized and as a debug build
./build.ps1 asan     # tests with AddressSanitizer
./build.ps1 bench    # what a frame costs
./build.ps1 -Release # write a zip and its checksum to dist
```

`zig build` alone compiles for the processor of your PC, and is quicker while you work. `build.ps1` compiles for every 64-bit PC.
