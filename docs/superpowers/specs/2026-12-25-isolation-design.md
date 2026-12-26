# Isolation: apps of others (milestone 6)

Status: decided 2026-12-25, without a separate approval, as the user asked to continue to the end of milestone 6.

## Goal

An app that is not trusted cannot open a file it was not granted, even if it finds a mistake in our C code, in Lua, in a codec or in a driver. Until now only our own checks stood between a script and Windows.

## Two ways to run

- `lunette run <folder>`: your own code. As before, in one process, with the checks of the modules.
- `lunette install <folder>` shows what an app may do and copies it. `lunette start <name>` runs it isolated. `lunette run --isolated <folder>` does the same with a folder, to try an app out, or your own.

Trust is therefore chosen with the command, and never by the app.

## The walls

The app runs in an AppContainer without any capability of Windows, in a job that ends with its parent. It can start no programs. It gets a clean environment and only the handles it needs. Tried on the PC: windows, Direct3D 12, sound and the console work in there. Files of the user, the network and the microphone do not. The exe needs no change of permissions.

## The broker

The parent process is the broker, one for each running app. It is not one for each user, as PLAN.md said: a process that serves all apps would need a name that others can take, an end of its own, and a way to tell its clients apart.

- Modules say whether they work outside: `fs`, `net`, `process`, `pipe`, `serial`, `hid`, `power`, `notification`, and the dialogs for files. `bind` sends their calls to the broker, which has the same modules, reads app.toml itself, and checks everything again: capability, kinds and number of the arguments, objects.
- The arguments and results are the values that descriptions already know, so no module needs code of its own for this.
- The rest (`ui`, `gpu`, `audio`, `gamepad`, `clipboard`, `system`, ...) runs inside.
- Files that `gpu` and `audio` load come through the broker as well.
- app.toml and all Lua files are read by the broker and sent once at the start.
- Messages from the app are input from outside: limits for size, number and depth, and tests with damaged ones.

## Files that the user chooses

What the user picks in a dialog may be read and written afterwards without a capability, until the app ends. This holds for both ways to run, so that an app behaves the same.

## Installed apps

`%LOCALAPPDATA%\Lunette Apps\<name>` has `app` (the copy), `pin` (the SHA-256 of all its files, from termica) and `data`. It is another place than the data of your own apps, so an app cannot take over data by using a name. An app whose files have changed does not start. Installing one with the same name again shows which capabilities are new.

`process.run` starts programs outside, as the user. An app that may start `cmd`, `powershell` or any program can do everything, and `install` says so.

## Not part of this

- The clipboard: Windows lets the container use it, and text fields need it. Scripts still need the capability; code that breaks out of our checks would not.
- Signatures, a store, updates by themselves, limits for memory and CPU.
- Less privileged containers (LPAC), which need tests with more graphics drivers.

## Done when

A program inside the walls that uses Windows directly cannot open a file, the network, or the broker, and an app that was granted a folder can read it.
