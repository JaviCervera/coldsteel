#if defined(_WIN32)
#include <stdio.h>
#ifndef ftello
#define ftello ftell
#endif
#ifndef fseeko
#define fseeko fseek
#endif
#endif

#define main pawncc_standalone_main
#include "../../lib/pawn/compiler/sc1.c"
#undef main
