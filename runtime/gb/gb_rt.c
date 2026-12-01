/* N0Rec / GB runtime: memory + MBC1/3/5, PPU (DMG + GBC, separate BG/sprite layers), timer,
 * joypad, interrupts, HDMA, and double speed. Audio is implemented in apu.c. */
#include "gb_rt.h"
#include <string.h>
#include <stdatomic.h>
#include <time.h>
#include "config.h"

uint8_t RA, RB, RC, RD, RE, RH, RL;
uint8_t FZ, FN, FH, FC;
uint16_t SP, PC;
uint8_t IME, ei_pend;
uint8_t IFR, IER;
uint32_t rom_bank = 1;
int gb_cgb;        /* 1 = GBC mode. */
static int dbl;    /* double speed */

/* ---------- Cartridge ---------- */
static uint8_t *rom;
static size_t rom_size;
static uint32_t nbanks;
static uint8_t *cram;
static uint32_t cram_size;
static int mbc;                 /* 0 none, 1, 2, 3, 5 */
static uint8_t mbc2_ram[512];
static int has_battery;
static uint8_t cram_en;
static uint32_t cram_bank, mbc1_lo = 1, mbc1_hi, mbc1_mode;
static int serial_countdown, serial_bits;
static gb_serial_exchange_fn serial_exchange;
static void *serial_exchange_user;
static uint8_t camera_luma[128 * 112];
static int camera_frame_ready;
static atomic_flag camera_lock = ATOMIC_FLAG_INIT;
static uint32_t rom_off1 = 0x4000;
static char sav_path[1024];

/* ---------- RTC (MBC3) ---------- */
static int has_rtc, rtc_halt, rtc_carry;
static int64_t rtc_zero, rtc_halt_secs;
static uint8_t rtc_sel, rtc_latched[5], rtc_latch_arm;
static int64_t rtc_now_secs(void) { return rtc_halt ? rtc_halt_secs : (int64_t)time(NULL) - rtc_zero; }
static void rtc_regs(uint8_t r[5]) {
    int64_t t = rtc_now_secs();
    if (t < 0) t = 0;
    int64_t days = t / 86400;
    if (days >= 512) rtc_carry = 1;
    days %= 512;
    r[0] = (uint8_t)(t % 60); r[1] = (uint8_t)((t / 60) % 60); r[2] = (uint8_t)((t / 3600) % 24);
    r[3] = (uint8_t)(days & 0xFF);
    r[4] = (uint8_t)(((days >> 8) & 1) | (rtc_halt ? 0x40 : 0) | (rtc_carry ? 0x80 : 0));
}
static void rtc_write(int reg, uint8_t v) {
    uint8_t r[5];
    rtc_regs(r);
    int was_halt = rtc_halt;
    if (reg == 4) { rtc_halt = (v >> 6) & 1; rtc_carry = (v >> 7) & 1; }
    r[reg] = v;
    if (reg == 4) r[4] = v & 1;
    int64_t secs = ((int64_t)(((r[4] & 1) << 8) | r[3])) * 86400 + (r[2] % 24) * 3600 + (r[1] % 60) * 60 + (r[0] % 60);
    if (reg == 4 && was_halt == rtc_halt) { if (rtc_halt) rtc_halt_secs = secs; else rtc_zero = (int64_t)time(NULL) - secs; return; }
    if (rtc_halt) rtc_halt_secs = was_halt ? secs : rtc_now_secs();
    else rtc_zero = (int64_t)time(NULL) - secs;
}

static uint8_t vram[2][0x2000], wram[8][0x1000], oam[0xA0], hram[0x80], io_misc[0x80];
static uint32_t vbk, svbk = 1;

/* ---------- IO ---------- */
static uint8_t LCDC, STAT, SCY, SCX, LY, LYC, BGP, OBP0, OBP1, WY, WX, DMA_;
static uint8_t TIMA, TMA, TAC, SB, SC, joyp_sel, key1;
static uint16_t sysclk;
static uint8_t keys_dir, keys_btn; /* 1 = pressed. */

/* GBC palettes. */
static uint8_t bcps, ocps, bcpd[64], ocpd[64];
static uint32_t cgb_bg[8][4], cgb_ob[8][4];
/* HDMA */
static uint16_t hdma_src, hdma_dst;
static int hdma_blocks, hdma_active;

static void update_banks(void) {
    uint32_t b;
    if (mbc == 1) b = (mbc1_hi << 5) | mbc1_lo;
    else if (mbc == 2 || mbc == 3) b = mbc1_lo;
    else if (mbc == 5) b = (mbc1_hi << 8) | mbc1_lo;
    else b = 1;
    b &= nbanks - 1;
    rom_bank = b;
    rom_off1 = b << 14;
}

int gb_load_rom_mem(const uint8_t *data, size_t size, const char *sav) {
    rom_size = size;
    nbanks = 2;
    while ((size_t)nbanks * 0x4000 < rom_size) nbanks <<= 1;
    rom = calloc(nbanks, 0x4000);
    memcpy(rom, data, size);
    if (size < 0x150) return 0;
    uint8_t t = rom[0x147];
    mbc = (t >= 1 && t <= 3) ? 1 : (t == 5 || t == 6) ? 2 : (t >= 0x0F && t <= 0x13) ? 3 : (t >= 0x19 && t <= 0x1E) ? 5 : 0;
    has_battery = (t == 3 || t == 6 || t == 9 || t == 0x0D || t == 0x0F || t == 0x10 || t == 0x13 || t == 0x1B || t == 0x1E);
    static const uint32_t rs[6] = {0, 0, 0x2000, 0x8000, 0x20000, 0x10000};
    cram_size = mbc == 2 ? 512 : (rom[0x149] < 6 ? rs[rom[0x149]] : 0);
    if (mbc == 1 || mbc == 3 || mbc == 5) { if (!cram_size && (t == 2 || t == 3)) cram_size = 0x2000; }
    cram = calloc(1, cram_size ? cram_size : 1);
    memset(mbc2_ram, 0x0F, sizeof mbc2_ram);
    snprintf(sav_path, sizeof sav_path, "%s", sav);
    if (has_battery && cram_size) {
        FILE *s = fopen(sav_path, "rb");
        if (s) { size_t n = fread(mbc == 2 ? mbc2_ram : cram, 1, cram_size, s); (void)n; fclose(s); }
    }
    /* The recompilation target selects gb or gbc; CGB mode requires the gbc target and a CGB-capable ROM. */
    gb_cgb = GEN_TARGET_CGB && (rom[0x143] & 0x80);
    has_rtc = (t == 0x0F || t == 0x10);
    rtc_zero = (int64_t)time(NULL);
    if (has_battery && cram_size && has_rtc) {
        FILE *s = fopen(sav_path, "rb");
        if (s) {
            fseek(s, (long)cram_size, SEEK_SET);
            int64_t z = 0, h = 0; uint8_t hf = 0, cf = 0;
            if (fread(&z, 8, 1, s) == 1 && fread(&h, 8, 1, s) == 1 && fread(&hf, 1, 1, s) == 1 && fread(&cf, 1, 1, s) == 1) {
                rtc_zero = z; rtc_halt_secs = h; rtc_halt = hf; rtc_carry = cf;
            }
            fclose(s);
        }
    }
    return 1;
}

int gb_load_rom(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "cannot open ROM: %s\n", path); return 0; }
    fseek(f, 0, SEEK_END);
    size_t n = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc(n ? n : 1);
    if (fread(buf, 1, n, f) != n) { fclose(f); free(buf); return 0; }
    fclose(f);
    char sp[1100];
    snprintf(sp, sizeof sp, "%s.sav", path);
    int ok = gb_load_rom_mem(buf, n, sp);
    free(buf);
    return ok;
}

/* ---------- PPU ---------- */
uint32_t gb_fb[144][160];   /* Final frame (background + sprites). */
uint32_t gb_bg[144][160];   /* Background/window layer. */
uint32_t gb_spr[144][160];  /* Sprite layer; 0 is transparent. */
static int ppu_cyc, ppu_mode = 2, win_line, stat_line, off_cyc;
void gb_platform_frame(void);

static uint32_t rgb555(uint16_t c) {
    int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    r = r * 255 / 31; g = g * 255 / 31; b = b * 255 / 31;
    if (gb_cfg.color_correct) {
        int R = (r * 13 + g * 2 + b) >> 4, G = (g * 3 + b) >> 2, B = (r * 3 + g * 2 + b * 11) >> 4;
        r = R > 255 ? 255 : R; g = G > 255 ? 255 : G; b = B > 255 ? 255 : B;
    }
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}
static void pal_refresh(int obj, int idx) {
    uint8_t *d = obj ? ocpd : bcpd;
    uint16_t c = d[idx & ~1] | (d[idx | 1] << 8);
    (obj ? cgb_ob : cgb_bg)[idx >> 3][(idx >> 1) & 3] = rgb555(c);
}

static void hdma_block(void) {
    for (int i = 0; i < 16; i++) vram[vbk][(hdma_dst + i) & 0x1FFF] = rd((uint16_t)(hdma_src + i));
    hdma_src += 16; hdma_dst += 16;
    if (--hdma_blocks == 0) hdma_active = 0;
}

int gb_skip_render; /* 1 skips drawing scanlines for this frame while preserving emulation timing. */

static void render_line(void) {
    int y = LY;
    if (gb_skip_render) { /* The internal window-line counter must advance even when the frame is skipped. */
        if ((LCDC & 0x20) && y >= WY && WX <= 166 && (gb_cgb || (LCDC & 1)) && WX - 7 < 160) win_line++;
        return;
    }
    uint8_t bgi[160], bgp[160];
    uint8_t taken[160];
    memset(taken, 0, sizeof taken);
    uint32_t *brow = gb_bg[y], *srow = gb_spr[y];
    memset(srow, 0, 160 * 4);
    int bg_on = gb_cgb ? 1 : (LCDC & 1);
    for (int x = 0; x < 160; x++) { bgi[x] = 0; bgp[x] = 0; }
    if (!bg_on) {
        for (int x = 0; x < 160; x++) brow[x] = gb_pal[BGP & 3];
    } else {
        uint16_t mbase = (LCDC & 8) ? 0x1C00 : 0x1800;
        int yy = (y + SCY) & 255;
        for (int x = 0; x < 160; x++) {
            int xx = (x + SCX) & 255;
            uint16_t mo = mbase + (yy >> 3) * 32 + (xx >> 3);
            uint8_t tile = vram[0][mo], at = gb_cgb ? vram[1][mo] : 0;
            uint16_t ta = (LCDC & 0x10) ? tile * 16 : 0x1000 + (int8_t)tile * 16;
            int row = yy & 7;
            if (at & 0x40) row = 7 - row;
            uint8_t lo = vram[(at >> 3) & 1][ta + row * 2], hi = vram[(at >> 3) & 1][ta + row * 2 + 1];
            int bit = (at & 0x20) ? (xx & 7) : 7 - (xx & 7);
            int idx = (((hi >> bit) & 1) << 1) | ((lo >> bit) & 1);
            bgi[x] = (uint8_t)idx; bgp[x] = at;
            brow[x] = gb_cgb ? cgb_bg[at & 7][idx] : gb_pal[(BGP >> (idx * 2)) & 3];
        }
        if ((LCDC & 0x20) && y >= WY && WX <= 166 && (gb_cgb || (LCDC & 1))) {
            uint16_t wbase = (LCDC & 0x40) ? 0x1C00 : 0x1800;
            int wx0 = WX - 7, used = 0;
            for (int x = wx0 < 0 ? 0 : wx0; x < 160; x++) {
                int xx = x - wx0, yy2 = win_line;
                uint16_t mo = wbase + (yy2 >> 3) * 32 + (xx >> 3);
                uint8_t tile = vram[0][mo], at = gb_cgb ? vram[1][mo] : 0;
                uint16_t ta = (LCDC & 0x10) ? tile * 16 : 0x1000 + (int8_t)tile * 16;
                int row = yy2 & 7;
                if (at & 0x40) row = 7 - row;
                uint8_t lo = vram[(at >> 3) & 1][ta + row * 2], hi = vram[(at >> 3) & 1][ta + row * 2 + 1];
                int bit = (at & 0x20) ? (xx & 7) : 7 - (xx & 7);
                int idx = (((hi >> bit) & 1) << 1) | ((lo >> bit) & 1);
                bgi[x] = (uint8_t)idx; bgp[x] = at;
                brow[x] = gb_cgb ? cgb_bg[at & 7][idx] : gb_pal[(BGP >> (idx * 2)) & 3];
                used = 1;
            }
            win_line += used;
        }
    }
    if (LCDC & 2) {
        int h = (LCDC & 4) ? 16 : 8, n = 0, list[40];
        int lim = gb_cfg.sprite_limit > 0 && gb_cfg.sprite_limit < 40 ? gb_cfg.sprite_limit : 40;
        for (int i = 0; i < 40 && n < lim; i++) {
            int oy = oam[i * 4] - 16;
            if (y >= oy && y < oy + h) list[n++] = i;
        }
        if (!gb_cgb) { /* DMG priority: lower X wins; lower OAM index breaks ties. */
            for (int i = 1; i < n; i++) {
                int k = list[i], j = i - 1;
                while (j >= 0 && oam[list[j] * 4 + 1] > oam[k * 4 + 1]) { list[j + 1] = list[j]; j--; }
                list[j + 1] = k;
            }
        }
        for (int s = 0; s < n; s++) {
            int i = list[s];
            int oy = oam[i * 4] - 16, ox = oam[i * 4 + 1] - 8;
            uint8_t tile = oam[i * 4 + 2], at = oam[i * 4 + 3];
            int ly = y - oy;
            if (at & 0x40) ly = h - 1 - ly;
            if (h == 16) tile &= 0xFE;
            uint16_t ta = (tile + (ly >> 3)) * 16 + (ly & 7) * 2;
            int bank = gb_cgb ? (at >> 3) & 1 : 0;
            uint8_t lo = vram[bank][ta], hi = vram[bank][ta + 1];
            int pn = (at & 0x10) ? 1 : 0;
            uint8_t pal = pn ? OBP1 : OBP0;
            for (int px = 0; px < 8; px++) {
                int x = ox + px;
                if (x < 0 || x >= 160 || taken[x]) continue;
                int bit = (at & 0x20) ? px : 7 - px;
                int idx = (((hi >> bit) & 1) << 1) | ((lo >> bit) & 1);
                if (!idx) continue;
                taken[x] = 1;
                int behind = gb_cgb ? ((LCDC & 1) && ((at & 0x80) || (bgp[x] & 0x80)))
                                    : (at & 0x80);
                if (behind && bgi[x]) continue;
                srow[x] = gb_cgb ? cgb_ob[at & 7][idx] : gb_pal_obj[pn][(pal >> (idx * 2)) & 3];
            }
        }
    }
    for (int x = 0; x < 160; x++) gb_fb[y][x] = srow[x] ? srow[x] : brow[x];
}

static void stat_update(void) {
    int line = ((LY == LYC) && (STAT & 0x40)) || (ppu_mode == 0 && (STAT & 8)) ||
               (ppu_mode == 1 && (STAT & 0x10)) || (ppu_mode == 2 && (STAT & 0x20));
    if (line && !stat_line) IFR |= 2;
    stat_line = line;
}

static void ppu_advance(int cyc) {
    ppu_cyc += cyc;
    for (;;) {
        if (LY < 144) {
            if (ppu_mode == 2 && ppu_cyc >= 80) ppu_mode = 3;
            if (ppu_mode == 3 && ppu_cyc >= 252) {
                ppu_mode = 0; render_line();
                if (hdma_active && !(hdma_blocks == 0)) hdma_block();
            }
        }
        if (ppu_cyc >= 456) {
            ppu_cyc -= 456;
            LY++;
            if (LY == 144) { ppu_mode = 1; IFR |= 1; gb_platform_frame(); }
            else if (LY == 154) { LY = 0; ppu_mode = 2; win_line = 0; }
            else if (LY < 144) ppu_mode = 2;
            continue;
        }
        break;
    }
    stat_update();
}

/* ---------- Timer ---------- */
static const uint16_t tmask[4] = {512, 8, 32, 128};
static void tima_inc(void) { if (++TIMA == 0) { TIMA = TMA; IFR |= 4; } }
static int half;

void gb_tick(int cyc) {
    for (int i = 0; i < cyc; i += 4) {
        if ((SC & 0x81) == 0x81 && serial_countdown > 0) {
            serial_countdown -= 4;
            if (serial_countdown <= 0) {
                serial_bits++;
                if (serial_bits >= 8) {
                    uint8_t incoming = serial_exchange ? serial_exchange(SB, serial_exchange_user) : 0xFF;
                    if (!serial_exchange && getenv("N0REC_SERIAL_STDOUT")) { putchar(SB); fflush(stdout); }
                    SB = incoming; SC &= (uint8_t)~0x80; IFR |= 8; serial_bits = 0;
                } else serial_countdown = (gb_cgb && (SC & 2)) ? 16 : 512;
            }
        }
        uint16_t old = sysclk;
        sysclk += 4;
        uint16_t fsm = dbl ? 0x2000 : 0x1000;
        if ((old & fsm) && !(sysclk & fsm)) apu_frame_tick();
        if (!dbl || (half ^= 1)) apu_step4();
        if ((TAC & 4) && (old & tmask[TAC & 3]) && !(sysclk & tmask[TAC & 3])) tima_inc();
    }
    int pc = dbl ? cyc >> 1 : cyc;
    if (!(LCDC & 0x80)) {
        off_cyc += pc;
        if (off_cyc >= 70224) {
            off_cyc -= 70224;
            memset(gb_fb, 0xFF, sizeof gb_fb); memset(gb_bg, 0xFF, sizeof gb_bg); memset(gb_spr, 0, sizeof gb_spr);
            gb_platform_frame();
        }
        return;
    }
    ppu_advance(pc);
}

/* STOP: GBC speed switching. */
void gb_stop(void) {
    if (gb_cgb && (key1 & 1)) { dbl ^= 1; key1 = (uint8_t)((key1 & ~1) | 0); sysclk = 0; }
}

/* ---------- Interrupts / HALT ---------- */
void gb_service_irq(void) {
    uint8_t p = IFR & IER & 0x1F;
    for (int i = 0; i < 5; i++) {
        if (p & (1 << i)) {
            IFR &= ~(1 << i);
            IME = 0;
            PUSH16(PC);
            PC = 0x40 + 8 * i;
            gb_tick(20);
            return;
        }
    }
}

void gb_halt(void) {
    while (!(IFR & IER & 0x1F)) gb_tick(4);
}

void gb_invalid(uint8_t op, uint16_t pc) {
    fprintf(stderr, "invalid opcode %02X at address %04X (bank %u)\n", op, pc, rom_bank);
    gb_shutdown(2);
}

/* ---------- Interpreter address tracing -> seeds ---------- */
static uint8_t *seen;
void gb_note_interp(uint16_t pc) {
    if (pc >= 0x8000) return;
    if (!seen) seen = calloc(nbanks * 0x4000, 1);
    uint32_t idx = pc < 0x4000 ? pc : (rom_bank << 14) | (pc & 0x3FFF);
    if (idx < nbanks * 0x4000) seen[idx] = 1;
}

/* ---------- Bus ---------- */
static uint8_t io_rd(uint16_t a) {
    switch (a) {
    case 0xFF00: {
        uint8_t v = 0xCF | (joyp_sel & 0x30);
        if (!(joyp_sel & 0x10)) v &= ~keys_dir;
        if (!(joyp_sel & 0x20)) v &= ~keys_btn;
        return v;
    }
    case 0xFF04: return sysclk >> 8;
    case 0xFF05: return TIMA;
    case 0xFF06: return TMA;
    case 0xFF07: return TAC | 0xF8;
    case 0xFF01: return SB;
    case 0xFF02: return (uint8_t)(SC | (gb_cgb ? 0x7C : 0x7E));
    case 0xFF0F: return IFR | 0xE0;
    case 0xFF40: return LCDC;
    case 0xFF41: return 0x80 | (STAT & 0x78) | (LY == LYC ? 4 : 0) | ((LCDC & 0x80) ? ppu_mode : 0);
    case 0xFF42: return SCY;
    case 0xFF43: return SCX;
    case 0xFF44: return LY;
    case 0xFF45: return LYC;
    case 0xFF46: return DMA_;
    case 0xFF47: return BGP;
    case 0xFF48: return OBP0;
    case 0xFF49: return OBP1;
    case 0xFF4A: return WY;
    case 0xFF4B: return WX;
    case 0xFF4D: return gb_cgb ? (uint8_t)(0x7E | (dbl << 7) | (key1 & 1)) : 0xFF;
    case 0xFF4F: return gb_cgb ? (uint8_t)(0xFE | vbk) : 0xFF;
    case 0xFF55: return gb_cgb ? (hdma_active ? (uint8_t)(hdma_blocks - 1) : 0xFF) : 0xFF;
    case 0xFF68: return gb_cgb ? (uint8_t)(bcps | 0x40) : 0xFF;
    case 0xFF69: return gb_cgb ? bcpd[bcps & 0x3F] : 0xFF;
    case 0xFF6A: return gb_cgb ? (uint8_t)(ocps | 0x40) : 0xFF;
    case 0xFF6B: return gb_cgb ? ocpd[ocps & 0x3F] : 0xFF;
    case 0xFF70: return gb_cgb ? (uint8_t)(0xF8 | svbk) : 0xFF;
    default:
        if (a >= 0xFF10 && a <= 0xFF3F) return apu_read(a);
        return io_misc[a & 0x7F];
    }
}

static inline uint8_t *wram_ptr(uint16_t a) {
    uint16_t o = a & 0xFFF;
    return ((a & 0x1000) ? &wram[svbk][o] : &wram[0][o]);
}

uint8_t rd(uint16_t a) {
    switch (a >> 12) {
    case 0: case 1: case 2: case 3: return rom[a];
    case 4: case 5: case 6: case 7: return rom[rom_off1 + (a & 0x3FFF)];
    case 8: case 9: return vram[vbk][a & 0x1FFF];
    case 0xA: case 0xB:
        if (mbc == 2) return cram_en ? (uint8_t)(0xF0 | (mbc2_ram[a & 0x01FF] & 0x0F)) : 0xFF;
        if (cram_en && rtc_sel) return rtc_latched[rtc_sel - 8];
        if (cram_en && cram_size) return cram[((cram_bank << 13) | (a & 0x1FFF)) % cram_size];
        return 0xFF;
    case 0xC: case 0xD: case 0xE: return *wram_ptr(a);
    default:
        if (a < 0xFE00) return *wram_ptr(a);
        if (a < 0xFEA0) return oam[a - 0xFE00];
        if (a < 0xFF00) return 0xFF;
        if (a < 0xFF80) return io_rd(a);
        if (a == 0xFFFF) return IER;
        return hram[a & 0x7F];
    }
}

static void io_wr(uint16_t a, uint8_t v) {
    switch (a) {
    case 0xFF00: joyp_sel = v & 0x30; break;
    case 0xFF01: SB = v; break;
    case 0xFF02:
        SC = (uint8_t)(v & (gb_cgb ? 0x83 : 0x81));
        if (SC & 0x80) { serial_bits = 0; serial_countdown = (gb_cgb && (SC & 2)) ? 16 : 512; }
        break;
    case 0xFF04:
        if ((TAC & 4) && (sysclk & tmask[TAC & 3])) tima_inc();
        if (sysclk & (dbl ? 0x2000 : 0x1000)) apu_frame_tick();
        sysclk = 0;
        break;
    case 0xFF05: TIMA = v; break;
    case 0xFF06: TMA = v; break;
    case 0xFF07: TAC = v & 7; break;
    case 0xFF0F: IFR = v & 0x1F; break;
    case 0xFF40:
        if ((v & 0x80) && !(LCDC & 0x80)) { ppu_cyc = 0; ppu_mode = 2; LY = 0; win_line = 0; }
        if (!(v & 0x80) && (LCDC & 0x80)) { ppu_cyc = 0; ppu_mode = 0; LY = 0; off_cyc = 0; }
        LCDC = v;
        break;
    case 0xFF41: STAT = v & 0x78; break;
    case 0xFF42: SCY = v; break;
    case 0xFF43: SCX = v; break;
    case 0xFF45: LYC = v; break;
    case 0xFF46:
        DMA_ = v;
        for (int i = 0; i < 0xA0; i++) oam[i] = rd((uint16_t)((v << 8) + i));
        break;
    case 0xFF47: BGP = v; break;
    case 0xFF48: OBP0 = v; break;
    case 0xFF49: OBP1 = v; break;
    case 0xFF4A: WY = v; break;
    case 0xFF4B: WX = v; break;
    case 0xFF4D: if (gb_cgb) key1 = (key1 & 0x80) | (v & 1); break;
    case 0xFF4F: if (gb_cgb) vbk = v & 1; break;
    case 0xFF51: hdma_src = (uint16_t)((hdma_src & 0x00FF) | (v << 8)); break;
    case 0xFF52: hdma_src = (uint16_t)((hdma_src & 0xFF00) | (v & 0xF0)); break;
    case 0xFF53: hdma_dst = (uint16_t)((hdma_dst & 0x00FF) | ((v & 0x1F) << 8)); break;
    case 0xFF54: hdma_dst = (uint16_t)((hdma_dst & 0xFF00) | (v & 0xF0)); break;
    case 0xFF55:
        if (!gb_cgb) break;
        if (hdma_active && !(v & 0x80)) { hdma_active = 0; break; } /* Stop HBlank DMA. */
        hdma_blocks = (v & 0x7F) + 1;
        if (v & 0x80) hdma_active = 1;
        else { while (hdma_blocks) hdma_block(); hdma_active = 0; }
        break;
    case 0xFF68: bcps = v & 0xBF; break;
    case 0xFF69:
        if (!gb_cgb) break;
        bcpd[bcps & 0x3F] = v; pal_refresh(0, bcps & 0x3F);
        if (bcps & 0x80) bcps = (uint8_t)(0x80 | ((bcps + 1) & 0x3F));
        break;
    case 0xFF6A: ocps = v & 0xBF; break;
    case 0xFF6B:
        if (!gb_cgb) break;
        ocpd[ocps & 0x3F] = v; pal_refresh(1, ocps & 0x3F);
        if (ocps & 0x80) ocps = (uint8_t)(0x80 | ((ocps + 1) & 0x3F));
        break;
    case 0xFF70: if (gb_cgb) { svbk = v & 7; if (!svbk) svbk = 1; } break;
    default:
        if (a >= 0xFF10 && a <= 0xFF3F) apu_write(a, v);
        else io_misc[a & 0x7F] = v;
        break;
    }
}

void wr(uint16_t a, uint8_t v) {
    switch (a >> 12) {
    case 0: case 1:
        if (mbc == 2) { if (!(a & 0x0100)) cram_en = (v & 0x0F) == 0x0A; }
        else if (mbc) cram_en = (v & 0x0F) == 0x0A;
        return;
    case 2: case 3:
        if (mbc == 2) { if (a & 0x0100) { mbc1_lo = v & 0x0F; if (!mbc1_lo) mbc1_lo = 1; } }
        else if (mbc == 1) { mbc1_lo = v & 0x1F; if (!mbc1_lo) mbc1_lo = 1; }
        else if (mbc == 3) { mbc1_lo = v & 0x7F; if (!mbc1_lo) mbc1_lo = 1; }
        else if (mbc == 5) { if (a < 0x3000) mbc1_lo = v; else mbc1_hi = v & 1; }
        else return;
        update_banks();
        return;
    case 4: case 5:
        if (mbc == 1) { mbc1_hi = v & 3; cram_bank = mbc1_mode ? mbc1_hi : 0; update_banks(); }
        else if (mbc == 3) { if (has_rtc && v >= 8 && v <= 0x0C) rtc_sel = v; else { rtc_sel = 0; cram_bank = v & 3; } }
        else if (mbc == 5) cram_bank = v & 0x0F;
        return;
    case 6: case 7:
        if (mbc == 1) { mbc1_mode = v & 1; cram_bank = mbc1_mode ? mbc1_hi : 0; }
        else if (mbc == 3 && has_rtc) {
            if (v == 0) rtc_latch_arm = 1;
            else { if (v == 1 && rtc_latch_arm) rtc_regs(rtc_latched); rtc_latch_arm = 0; }
        }
        return;
    case 8: case 9: vram[vbk][a & 0x1FFF] = v; return;
    case 0xA: case 0xB:
        if (mbc == 2) { if (cram_en) mbc2_ram[a & 0x01FF] = v & 0x0F; return; }
        if (cram_en && rtc_sel) { rtc_write(rtc_sel - 8, v); return; }
        if (cram_en && cram_size) cram[((cram_bank << 13) | (a & 0x1FFF)) % cram_size] = v;
        return;
    case 0xC: case 0xD: case 0xE: *wram_ptr(a) = v; return;
    default:
        if (a < 0xFE00) *wram_ptr(a) = v;
        else if (a < 0xFEA0) oam[a - 0xFE00] = v;
        else if (a < 0xFF00) {}
        else if (a < 0xFF80) io_wr(a, v);
        else if (a == 0xFFFF) IER = v;
        else hram[a & 0x7F] = v;
    }
}

/* ---------- Startup / shutdown ---------- */
void gb_reset(void) {
    serial_countdown = serial_bits = 0; SC = 0; SB = 0; camera_frame_ready = 0;
    if (gb_cgb) { RA = 0x11; FZ = 1; FN = 0; FH = 0; FC = 0; RB = 0x00; RC = 0x00; RD = 0xFF; RE = 0x56; RH = 0x00; RL = 0x0D; }
    else { RA = 0x01; FZ = 1; FN = 0; FH = 1; FC = 1; RB = 0x00; RC = 0x13; RD = 0x00; RE = 0xD8; RH = 0x01; RL = 0x4D; }
    SP = 0xFFFE; PC = 0x0100; IME = 0; ei_pend = 0;
    memset(io_misc, 0xFF, sizeof io_misc);
    LCDC = 0x91; STAT = 0; BGP = 0xFC; OBP0 = OBP1 = 0xFF; IFR = 0x01; IER = 0;
    sysclk = 0xABCC; ppu_cyc = 0; ppu_mode = 2; LY = 0;
    if (gb_cgb) {
        for (int i = 0; i < 64; i += 2) { bcpd[i] = 0xFF; bcpd[i + 1] = 0x7F; ocpd[i] = 0xFF; ocpd[i + 1] = 0x7F; pal_refresh(0, i); pal_refresh(1, i); }
    }
    memset(gb_fb, 0xFF, sizeof gb_fb); memset(gb_bg, 0xFF, sizeof gb_bg);
    update_banks();
    apu_init(gb_cfg.sample_rate);
}

void gb_set_keys(uint8_t dir, uint8_t btn) {
    if (((dir & ~keys_dir) | (btn & ~keys_btn)) & 0xF) IFR |= 0x10;
    keys_dir = dir; keys_btn = btn;
}

void gb_save(void) {
    if (has_battery && cram_size) {
        FILE *s = fopen(sav_path, "wb");
        if (s) {
            if (mbc == 2) fwrite(mbc2_ram, 1, sizeof mbc2_ram, s);
            else fwrite(cram, 1, cram_size, s);
            if (has_rtc) {
                uint8_t hf = (uint8_t)rtc_halt, cf = (uint8_t)rtc_carry;
                fwrite(&rtc_zero, 8, 1, s); fwrite(&rtc_halt_secs, 8, 1, s); fwrite(&hf, 1, 1, s); fwrite(&cf, 1, 1, s);
            }
            fclose(s);
        }
    }
    const char *sp = getenv("N0REC_SEEDS");
    if (sp && seen) {
        FILE *f = fopen(sp, "w");
        if (f) {
            fprintf(f, "# bank:addr, addresses executed by the interpreter\n");
            for (uint32_t i = 0; i < nbanks * 0x4000; i++)
                if (seen[i]) {
                    if (i < 0x4000) fprintf(f, "00:%04x\n", i);
                    else fprintf(f, "%02x:%04x\n", i >> 14, 0x4000 | (i & 0x3FFF));
                }
            fclose(f);
        }
    }
}

void gb_shutdown(int code) {
    gb_save();
    gb_platform_quit();
    exit(code);
}

static uint32_t crc_table[256];
uint32_t gb_rom_crc32(void) {
    for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1; crc_table[i] = c; }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < rom_size; i++) c = crc_table[(c ^ rom[i]) & 255] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

/* Optional peripheral bridges. Callbacks run on the emulation thread and must not block. */
void gb_serial_set_exchange(gb_serial_exchange_fn fn, void *user) { serial_exchange = fn; serial_exchange_user = user; }
void gb_camera_submit_luma(const uint8_t *pixels, size_t size) {
    while (atomic_flag_test_and_set_explicit(&camera_lock, memory_order_acquire)) {}
    if (!pixels || size != sizeof camera_luma) camera_frame_ready = 0;
    else { memcpy(camera_luma, pixels, sizeof camera_luma); camera_frame_ready = 1; }
    atomic_flag_clear_explicit(&camera_lock, memory_order_release);
}
int gb_camera_take_luma(uint8_t *out, size_t size) {
    if (!out || size < sizeof camera_luma) return 0;
    while (atomic_flag_test_and_set_explicit(&camera_lock, memory_order_acquire)) {}
    int ready = camera_frame_ready;
    if (ready) { memcpy(out, camera_luma, sizeof camera_luma); camera_frame_ready = 0; }
    atomic_flag_clear_explicit(&camera_lock, memory_order_release);
    return ready;
}
