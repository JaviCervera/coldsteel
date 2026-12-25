![icon](logo.png)

A 3D game engine for Windows 95, macOS, Linux and the web (using Emscripten) released under the GPL3 license. Scripted with SteelBasic and based on Irrlicht, SoLoud and Lua.

## Features

- **SteelBasic scripting** - modern, strictly typed Basic compiled to Lua bytecode (Lua 5.1 by default, optional LuaJIT)
- **Built-in editor** - syntax highlighting, completion, symbol browser (`F8`), help viewer, run, build and package actions
- **3D rendering** - hardware-accelerated via Irrlicht (OpenGL, Direct3D)
- **Audio** - positional sound and music via SoLoud
- **GUI** - built-in UI controls (buttons, edit boxes, lists, etc.)
- **Sprites & particles** - billboard sprites, terrain, water, lightmaps
- **Builder SDK** - generated C header for engine integrations
- **Cross-platform** - Windows, Linux, macOS, **Web** (Emscripten)
- **Haxe bindings** - use the engine API from Haxe

## SteelBasic

Scripts use the `.sb` extension and modern/strict Blitz-style syntax:

```basic
Const MESSAGE$ = "Hello, world!"

OpenScreen 640, 480, DesktopDepth(), SCREEN_RESIZABLE
Local font:Font = LoadFont("greenscr_12.xml")
Local textX# = 2.0

While Not ScreenShouldClose() And Not KeyHit(KEY_ESC)
    ClearScreen COLOR_DARKGRAY
    DrawText font, MESSAGE$, Int(textX#), 20, COLOR_WHITE
    textX# = textX# + 100.0 * DeltaTime()
    RefreshScreen
Wend
```

- `'` line comments and `/* ... */` block comments
- `;` separates statements on one line
- Type tags: `#` float (IEEE-754), `$` string, `:Type` opaque/custom types, optional `%` integer
- Single-word closers: `EndIf`, `ElseIf`, `EndFunction`, `EndType`, `EndSelect`
- `.` accesses fields; `\` and spaced closers are rejected
- Strict declarations: first assignment declares a local; reading an undeclared or unassigned variable is an error
- Strongly typed values: integers widen to floats automatically, but floats require `Int()` to narrow and number/string conversions require explicit calls (`Str`, `StrF`, `Val`, `ValF`)
- Built-in `Type` objects and lists, `Dim` arrays, `Data`/`Read`, functions, loops and `End` program termination
- Engine API and constants are generated from the C headers; language extras such as `Int`, `Float`, `Str`, `Abs`, `Sgn` and `Pi` remain intrinsics

Source files are compiled in-process to Lua source and then to precompiled Lua bytecode. The runtime executes the bytecode with Lua 5.1 by default, or LuaJIT when built with `--luajit`. No Lua standard library is exposed to scripts; SteelBasic uses only its engine bindings and a private runtime helper module. Lua 5.1 bytecode is portable across platforms; LuaJIT bytecode is not interchangeable with Lua 5.1 bytecode, so packages built by a LuaJIT build require the matching LuaJIT runtime.

## Running and building scripts

```bash
# Compile and run a script (working directory becomes the script directory)
steelbasic run path/to/game.sb

# Build a standalone path/to/game.exe (or .app) plus path/to/game.bcd (no data.bin)
steelbasic build path/to/game.sb

# Package path/to/game.sb and its assets as path/to/game.exe (or .app) plus path/to/data.bin
steelbasic package path/to/game.sb

# Package a web bundle into path/to/game.build/
steelbasic build-web path/to/game.sb

# Open the editor on one or more files
steelbasic edit path/to/game.sb
```

A standalone executable loads the matching `<program>.bcd` file next to it (`game.exe` loads `game.bcd`). A packaged application contains its assets and the matching `<program>.bcd` in `data.bin`; other `.sb` and `.bcd` files in the project directory are not included. Starting the executable without arguments loads `data.bin` from the working directory, or from the executable directory as a fallback. Starting `steelbasic` without arguments opens the editor unless a `data.bin` or matching `.bcd` file is available.

## Building

### Windows

```
build.bat
```

Requires MinGW (tdm-gcc), SWIG, CMake, Haxe, Python and Doxygen. When [Emscripten](https://emscripten.org) is available the web build runs automatically. Use `build.bat --emscripten` to build only the web runtime, `build.bat --luajit` to build the desktop runtime with LuaJIT instead of Lua 5.1, and `build.bat --all-drivers` to enable all Irrlicht drivers.

### Linux / macOS

```
./build.sh
```

Requires g++/clang++, SWIG, CMake, Haxe, Python 3 and Doxygen. When [Emscripten](https://emscripten.org) is available the web build runs automatically. Use `./build.sh --emscripten` to build only the web runtime, `./build.sh --luajit` to build the desktop runtime with LuaJIT instead of Lua 5.1, and `./build.sh --all-drivers` to enable all Irrlicht drivers.

Build outputs go to `_build/`. Generated sources include:

- `steelbasic.xml` from `swig -xml -xmllite -c++ steelbasic.i`
- `_build/sdk/sdk.h` and `src/internal/get_sdk_impl.h` from `SdkBuilder`
- `src/compiler/blitz/steelbasic_api.c` and `src/lua_wrapper.cc` from `LuaWrapperBuilder`
- `_build/help` and `_build/help/symbols.txt` from Doxygen plus `gen_doc.py`

## Examples

The `_build/examples` directory contains complete `.sb` examples covering rendering, lighting, lightmaps, CSG, shaders, terrain, particles, sprites, sound, input and procedural geometry. Build or run an example with its `main.sb`, for example:

```bash
steelbasic run _build/examples/box/main.sb
```

## Tests

The CMake build produces two console test executables on desktop platforms:

```bash
_CMAKE/_STEELBASIC/compiler_tests
_CMAKE/_STEELBASIC/editor_tests
```

`compiler_tests` covers modern syntax, strict analysis, IEEE-754 float semantics, binding metadata, Lua code generation and end-to-end Lua execution. It also accepts `--check file.sb...` to compile scripts and print diagnostics. `editor_tests` covers the document model, SteelBasic highlighting, symbols, completion, file utilities, package paths and display configuration.
