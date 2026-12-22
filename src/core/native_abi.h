/* Contract between the program and a recompiled game module.
 *
 * A module is C code that apo_recomp translated from the player's own ROM,
 * built as a shared library. It contains game code, so it is never committed
 * and never built by CI. The program works without one (interpreter). */
#ifndef APO_NATIVE_ABI_H
#define APO_NATIVE_ABI_H
#include <stdint.h>

#define APO_NATIVE_ABI 1

typedef struct ApoCtx {
  uint8_t a, x, y, s, p;
  uint16_t pc;
  int32_t cyc;   /* cycles run since the host last called in */
  int32_t left;  /* no interrupt, frame end or stall can happen before this */
  int32_t stop;  /* set when a hardware write may have changed `left` */
  uint8_t* ram;               /* 2 KB */
  const uint8_t* prg[4];      /* 8 KB windows at $8000 $A000 $C000 $E000 */
  uint8_t (*io_read)(struct ApoCtx*, uint16_t addr);
  void (*io_write)(struct ApoCtx*, uint16_t addr, uint8_t v);
  void* host;
} ApoCtx;

/* Runs from ctx->pc, updates every field above, and returns when control
 * leaves the routine, `left` is close, or a hardware write happened. */
typedef void (*ApoRoutine)(ApoCtx*);

typedef struct ApoEntry {
  uint8_t bank;  /* 8 KB program bank */
  uint16_t addr;
  ApoRoutine fn;
} ApoEntry;

typedef struct ApoNativeModule {
  uint32_t abi;
  const char* sha1; /* of the ROM it was made from */
  uint32_t count;
  const ApoEntry* entries;
} ApoNativeModule;

/* The one symbol a module exports. */
typedef const ApoNativeModule* (*ApoNativeModuleFn)(void);
#define APO_NATIVE_SYMBOL "apo_native_module"

#endif
