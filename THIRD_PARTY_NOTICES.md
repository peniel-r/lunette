# Third-party notices

| Component | Version | License | Used for |
| --- | --- | --- | --- |
| [SDL](https://github.com/libsdl-org/SDL) | 3.4.20 (`f00dc91`) | zlib | GPU, audio, gamepads. Downloaded by the build |
| [Lua](https://www.lua.org) | 5.5.1 | MIT, Copyright (C) 1994-2026 Lua.org, PUC-Rio | The language. Downloaded by the build. `resume` and `wrap` in `src/bind/host.c` follow its `lcorolib.c` |
| [tomlc17](https://github.com/cktan/tomlc17) | R261116 | MIT, Copyright (c) 2024-2026, CK Tan | Reads `app.toml`. Downloaded by the build |
| [Clay](https://github.com/nicbarker/clay) | main of 2026-05-20 (`e6cc369`), after 0.14 | zlib, Copyright (c) 2024 Nic Barker | Finds the places of boxes in a canvas. Downloaded by the build, which compiles it in double precision with `build-support/clay/clay_double.h` |
| [allyourcodebase/SDL](https://github.com/allyourcodebase/SDL) | `20fa050` | MIT, in `build-support/sdl/LICENSE-SDL-build` | The recipe in `build-support/sdl`, adapted, by way of termica |

`src/render`, and `edit`, `accessible` and `icon` in `src/ui`, come from [brim](https://github.com/peniel-r/brim), under the same license and copyright as Lunette.
