#pragma once

/* Minimal portable config.h for libmpeg2 0.5.1 (C fallback, works on i686/x64/WASM). */
#define HAVE_INTTYPES_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define RETSIGTYPE void
#define restrict __restrict__
