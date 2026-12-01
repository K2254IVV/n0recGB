/* N0Rec / GB runtime: состояние CPU, память, хелперы для сгенерированного кода. */
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef uint8_t (*gb_serial_exchange_fn)(uint8_t outgoing, void *user);
/* Serial bridge: callback runs on the emulation thread and must not block. */
void gb_serial_set_exchange(gb_serial_exchange_fn fn, void *user);
/* Camera backend adapter: 128x112 luminance frame, 0=black, 255=white. */
void gb_camera_submit_luma(const uint8_t *pixels, size_t size);
int gb_camera_take_luma(uint8_t *out, size_t size);

/* ---- SM83 registers (flags are separate 0/1 bytes for simpler, faster code generation) ---- */
extern uint8_t RA, RB, RC, RD, RE, RH, RL;
extern uint8_t FZ, FN, FH, FC;
extern uint16_t SP, PC;
extern uint8_t IME, ei_pend;
extern uint8_t IFR, IER; /* FF0F (5 bits), FFFF. */
extern uint32_t rom_bank; /* Effective ROM bank mapped at 4000-7FFF. */

#define BC ((uint16_t)((RB << 8) | RC))
#define DE ((uint16_t)((RD << 8) | RE))
#define HL ((uint16_t)((RH << 8) | RL))
#define AF ((uint16_t)((RA << 8) | (FZ << 7) | (FN << 6) | (FH << 5) | (FC << 4)))
#define SETBC(v) do { uint16_t _v = (v); RB = _v >> 8; RC = (uint8_t)_v; } while (0)
#define SETDE(v) do { uint16_t _v = (v); RD = _v >> 8; RE = (uint8_t)_v; } while (0)
#define SETHL(v) do { uint16_t _v = (v); RH = _v >> 8; RL = (uint8_t)_v; } while (0)
#define SETAF(v) do { uint16_t _v = (v); RA = _v >> 8; FZ = (_v >> 7) & 1; FN = (_v >> 6) & 1; \
                      FH = (_v >> 5) & 1; FC = (_v >> 4) & 1; } while (0)

#ifdef N0REC_TRACE
#define TRACE(a) fprintf(stderr, "%04X AF=%04X BC=%04X DE=%04X HL=%04X SP=%04X\n", (unsigned)(a), AF, BC, DE, HL, SP)
#else
#define TRACE(a) ((void)0)
#endif

/* ---- Memory / timing ---- */
uint8_t rd(uint16_t a);
void wr(uint16_t a, uint8_t v);
void gb_tick(int tcycles);
#define TICK(n) gb_tick(n)

static inline void wr16(uint16_t a, uint16_t v) { wr(a, (uint8_t)v); wr(a + 1, v >> 8); }
static inline void PUSH16(uint16_t v) { wr(--SP, v >> 8); wr(--SP, (uint8_t)v); }
static inline uint16_t POP16(void) { uint16_t lo = rd(SP++); uint16_t hi = rd(SP++); return lo | (hi << 8); }

/* ---- ALU ---- */
static inline void ALU_ADD(uint8_t v) { unsigned r = RA + v; FH = ((RA & 15) + (v & 15)) > 15; FC = r > 255; RA = (uint8_t)r; FZ = !RA; FN = 0; }
static inline void ALU_ADC(uint8_t v) { unsigned c = FC, r = RA + v + c; FH = ((RA & 15) + (v & 15) + c) > 15; FC = r > 255; RA = (uint8_t)r; FZ = !RA; FN = 0; }
static inline void ALU_SUB(uint8_t v) { unsigned r = RA - v; FH = (RA & 15) < (v & 15); FC = RA < v; RA = (uint8_t)r; FZ = !RA; FN = 1; }
static inline void ALU_SBC(uint8_t v) { unsigned c = FC; int r = RA - v - c; FH = (RA & 15) < ((v & 15) + c); FC = (int)RA < (int)v + (int)c; RA = (uint8_t)r; FZ = !RA; FN = 1; }
static inline void ALU_AND(uint8_t v) { RA &= v; FZ = !RA; FN = 0; FH = 1; FC = 0; }
static inline void ALU_XOR(uint8_t v) { RA ^= v; FZ = !RA; FN = 0; FH = 0; FC = 0; }
static inline void ALU_OR(uint8_t v) { RA |= v; FZ = !RA; FN = 0; FH = 0; FC = 0; }
static inline void ALU_CP(uint8_t v) { FH = (RA & 15) < (v & 15); FC = RA < v; FZ = RA == v; FN = 1; }
static inline uint8_t INC8(uint8_t v) { uint8_t r = v + 1; FZ = !r; FN = 0; FH = (r & 15) == 0; return r; }
static inline uint8_t DEC8(uint8_t v) { uint8_t r = v - 1; FZ = !r; FN = 1; FH = (r & 15) == 15; return r; }
static inline void ADD_HL(uint16_t v) { uint32_t h = HL, r = h + v; FN = 0; FH = ((h & 0xFFF) + (v & 0xFFF)) > 0xFFF; FC = r > 0xFFFF; SETHL((uint16_t)r); }
static inline uint16_t sp_add(int8_t e) { FZ = 0; FN = 0; FH = ((SP & 15) + ((uint8_t)e & 15)) > 15; FC = ((SP & 255) + ((uint8_t)e & 255)) > 255; return (uint16_t)(SP + e); }
#define OP_ADDSP(e) do { SP = sp_add(e); } while (0)
#define OP_LDHLSP(e) do { SETHL(sp_add(e)); } while (0)
static inline void OP_RLCA(void) { FC = RA >> 7; RA = (uint8_t)((RA << 1) | FC); FZ = FN = FH = 0; }
static inline void OP_RRCA(void) { FC = RA & 1; RA = (uint8_t)((RA >> 1) | (FC << 7)); FZ = FN = FH = 0; }
static inline void OP_RLA(void) { uint8_t c = FC; FC = RA >> 7; RA = (uint8_t)((RA << 1) | c); FZ = FN = FH = 0; }
static inline void OP_RRA(void) { uint8_t c = FC; FC = RA & 1; RA = (uint8_t)((RA >> 1) | (c << 7)); FZ = FN = FH = 0; }
static inline void OP_DAA(void) {
    if (!FN) { if (FC || RA > 0x99) { RA += 0x60; FC = 1; } if (FH || (RA & 15) > 9) RA += 6; }
    else { if (FC) RA -= 0x60; if (FH) RA -= 6; }
    FZ = !RA; FH = 0;
}
static inline uint8_t X_RLC(uint8_t v) { FC = v >> 7; v = (uint8_t)((v << 1) | FC); FZ = !v; FN = FH = 0; return v; }
static inline uint8_t X_RRC(uint8_t v) { FC = v & 1; v = (uint8_t)((v >> 1) | (FC << 7)); FZ = !v; FN = FH = 0; return v; }
static inline uint8_t X_RL(uint8_t v) { uint8_t c = FC; FC = v >> 7; v = (uint8_t)((v << 1) | c); FZ = !v; FN = FH = 0; return v; }
static inline uint8_t X_RR(uint8_t v) { uint8_t c = FC; FC = v & 1; v = (uint8_t)((v >> 1) | (c << 7)); FZ = !v; FN = FH = 0; return v; }
static inline uint8_t X_SLA(uint8_t v) { FC = v >> 7; v <<= 1; FZ = !v; FN = FH = 0; return v; }
static inline uint8_t X_SRA(uint8_t v) { FC = v & 1; v = (uint8_t)((v >> 1) | (v & 0x80)); FZ = !v; FN = FH = 0; return v; }
static inline uint8_t X_SWAP(uint8_t v) { v = (uint8_t)((v << 4) | (v >> 4)); FZ = !v; FN = FH = FC = 0; return v; }
static inline uint8_t X_SRL(uint8_t v) { FC = v & 1; v >>= 1; FZ = !v; FN = FH = 0; return v; }
#define BIT(n, v) do { FZ = !(((v) >> (n)) & 1); FN = 0; FH = 1; } while (0)

/* ---- Execution control ---- */
void gb_halt(void);
void gb_stop(void);
extern int gb_cgb;
extern int gb_skip_render;
extern const int GEN_TARGET_CGB; /* 0 = gb, 1 = gbc (selected with --target during recompilation). */
void gb_service_irq(void);
void gb_invalid(uint8_t op, uint16_t pc);
void gb_note_interp(uint16_t pc);
void gb_interp_step(void); /* Generated in gb_interp.c. */
void gb_run(void);         /* Generated in game_gen.c. */

#define GB_KEY(pc) ((pc) >= 0x8000 ? 0xFFFFFFFFu : ((pc) >= 0x4000 ? ((rom_bank << 16) | (pc)) : (uint32_t)(pc)))
#define CHK_IRQ(pcv) do { if (IME && (IFR & IER & 0x1F)) { PC = (pcv); gb_service_irq(); pc = PC; goto dispatch; } } while (0)

#define CHK_IRQ_RET(pcv) do { if (IME && (IFR & IER & 0x1F)) { PC = (pcv); gb_service_irq(); return PC; } } while (0)

/* ---- Initialization / platform ---- */
extern const uint32_t GEN_ROM_CRC32;
extern const char *const GEN_ROM_TITLE;
extern const int GEN_NUM_INSTR;
int gb_load_rom(const char *path);
int gb_load_rom_mem(const uint8_t *data, size_t size, const char *sav_path);
void gb_platform_quit(void);
/* APU */
void apu_init(int sample_rate);
void apu_step4(void);
void apu_frame_tick(void);
uint8_t apu_read(uint16_t a);
void apu_write(uint16_t a, uint8_t v);
extern void (*apu_sink)(int16_t l, int16_t r);
void gb_reset(void);
void gb_shutdown(int code);
void gb_save(void); /* Save .sav and seed data without exiting the process. */
extern int gb_max_frames; /* Headless mode: 0 means unlimited frames. */
extern const char *gb_ppm_path;
