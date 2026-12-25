# Pawn 4.2.7717

Vendored source for the Pawn compiler and abstract machine used by the
SteelBasic compiler and script runtime. Pawn is Copyright (c) 1997-2026
CompuPhase and contributors and is licensed under the Apache License 2.0;
see `LICENSE` and `NOTICE`.

- Upstream: <https://codeberg.org/compuphase/pawn>
- Commit: `0a0f0003f366cd1d76aad841044fb477d19079d5` (2026-10-19)
- Version: 4.2.7717 (`compiler/svnrev.h`)
- Source archive: `https://codeberg.org/compuphase/pawn/archive/0a0f0003f366cd1d76aad841044fb477d19079d5.tar.gz`
- Archive SHA-256: `261DFEEB2DA7241063A606EC431766F989F276D153259C8DFA497847DF6A46C3`

Only the compiler, the abstract machine, the debug-info support needed by the
compiler (`amx/amxdbg.h`, `amx/amxdbg.c`) and the standard `.inc` headers are
vendored. Documentation, examples, XML report tools and platform project files
are not. The SteelBasic compiler embeds the Pawn compiler in-process
(`src/compiler/pawn_embed.c`) and supplies `float.inc` and the generated
`steelbasic.inc` from temporary include files; there is no standalone `pawncc`
executable requirement. The AMX runtime executes 32-bit-cell bytecode in
interpreter mode through `src/internal/scripting_pawn.cc`.

## OpenWatcom declaration ordering

`compiler/sc3.c` carries the upstream-compatible declaration-ordering patch
from the Pawn source used for 16-bit/DOS builds: function declarations in
`hier1()` are placed at the top of the function before the `restart:` label so
older C compilers accept the code. This is a no-op for the current desktop and
web builds.

## IEEE-754 float negation fix

`compiler/sc2.c` changes `is_rational()` so that, when `ieee754` is true, only
IEEE-754 float tags are accepted:

```c
if (ieee754 && rational_scale!=0)
  result=false;
```

The upstream condition is inverted (`rational_scale==0`), which makes unary
negation of an IEEE-754 float rational literal negate the raw bit pattern as
an integer instead of swapping the floating-point sign. With
`#pragma rational Float` this produced corrupt negative constants (for
example `-1.25` became `-3.5`). SteelBasic relies on IEEE-754 floats through
`float.inc` and `amxFloat.c`, so the corrected condition is kept in the
vendored copy.

## Build portability fixes

For the Linux, macOS and Emscripten builds, `compiler/sc1.c` defines `stricmp`
as `strcasecmp` on non-Windows targets and provides a no-op `posix_spawnl`
on Emscripten so the embedded compiler does not depend on process spawning for
its optional state-graph report tool. `amx/amx.c` includes `<wchar.h>` on Emscripten, Linux and the other
non-Windows targets so `wcslen()` is declared under modern Clang, and
`compiler/sc1.c` includes `<sys/wait.h>` on Linux for `waitpid()`. `src/compiler/steelbasic_compiler.c` includes
`unistd.h` on non-Windows targets for `rmdir()`. These changes do not alter
Pawn bytecode or the compiler/runtime ABI.
