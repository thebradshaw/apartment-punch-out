/* Helpers used by generated code. Every routine keeps the 6502 registers in
 * locals so the compiler can put them in real registers and drop flag work
 * nobody reads. N is bit 7 of `n`; Z is set when `z` is 0. */
#ifndef APO_NATIVE_RT_H
#define APO_NATIVE_RT_H
#include "core/native_abi.h"

#if defined(__GNUC__)
#define APO_UNUSED __attribute__((unused))
#else
#define APO_UNUSED
#endif

#define ENTER                                                            \
  uint8_t* const ram = c->ram;                                           \
  uint8_t A = c->a, X = c->x, Y = c->y, S = c->s;                        \
  uint8_t n = c->p & 0x80, z = (uint8_t)(~c->p & 2), C = c->p & 1;       \
  uint8_t V = (c->p >> 6) & 1, ID = c->p & 0x0C;                         \
  int32_t cy = c->cyc;                                                   \
  const int32_t left = c->left;                                          \
  uint16_t ad APO_UNUSED; uint8_t m APO_UNUSED; unsigned t APO_UNUSED;   \
  int32_t px APO_UNUSED;                                                 \
  (void)ram;

#define PACK_P() (uint8_t)((n & 0x80) | (V << 6) | 0x20 | ID | (z ? 0 : 2) | C)
#define UNPACK_P(v)                                                      \
  (m = (v), n = m & 0x80, z = (uint8_t)(~m & 2), C = m & 1, V = (m >> 6) & 1, ID = m & 0x0C)

#define EXIT(addr)                                                       \
  do {                                                                   \
    c->a = A; c->x = X; c->y = Y; c->s = S; c->p = PACK_P();             \
    c->pc = (uint16_t)(addr); c->cyc = cy;                               \
    return;                                                              \
  } while (0)

/* Start of a block: leave if an event could fall inside it. */
#define BLOCK(addr, max) if (cy + (max) > left) EXIT(addr)

#define NZ(v) (n = z = (v))
#define PUSH(v) (ram[0x100 | S] = (uint8_t)(v), S--)
#define POP() (S++, ram[0x100 | S])
#define ZW(a) (uint16_t)(ram[(uint8_t)(a)] | (ram[(uint8_t)((a) + 1)] << 8))
#define ROM(a) (c->prg[((a) >> 13) & 3][(a) & 0x1FFF])
#define CROSS(base, a) ((((base) ^ (a)) & 0xFF00) != 0)

static inline uint8_t apo_io_read(ApoCtx* c, uint16_t a, int32_t cy) {
  c->cyc = cy;
  return c->io_read(c, a);
}
static inline uint8_t apo_read(ApoCtx* c, uint16_t a, int32_t cy) {
  if (a < 0x2000) return c->ram[a & 0x7FF];
  if (a >= 0x8000) return ROM(a);
  return apo_io_read(c, a, cy);
}
static inline void apo_io_write(ApoCtx* c, uint16_t a, uint8_t v, int32_t cy) {
  c->cyc = cy;
  c->stop = 1;
  c->io_write(c, a, v);
}
#define IOR(a) apo_io_read(c, (a), cy)
#define RD(a) apo_read(c, (a), cy)
#define IOW(a, v) apo_io_write(c, (a), (v), cy)

#define ADC(v)                                                           \
  (m = (v), t = (unsigned)A + m + C, V = (uint8_t)(((~(A ^ m) & (A ^ t)) >> 7) & 1), \
   C = (uint8_t)(t > 0xFF), A = (uint8_t)t, NZ(A))
#define CMP(r, v) (m = (v), C = (r) >= m, NZ((uint8_t)((r) - m)))
#define BIT(v) (m = (v), z = A & m, n = m, V = (m >> 6) & 1)
#define ASL(v) (C = (v) >> 7, NZ((uint8_t)((v) << 1)))
#define LSR(v) (C = (v) & 1, NZ((uint8_t)((v) >> 1)))
#define ROL(v) (t = C, C = (v) >> 7, NZ((uint8_t)(((v) << 1) | t)))
#define ROR(v) (t = C, C = (v) & 1, NZ((uint8_t)(((v) >> 1) | (t << 7))))
#define INC(v) NZ((uint8_t)((v) + 1))
#define DEC(v) NZ((uint8_t)((v) - 1))

#endif
