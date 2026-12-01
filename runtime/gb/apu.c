/* N0Rec / GB: DMG APU. Four channels, DIV-driven frame sequencer, and stereo mixing averaged over each sample period. */
#include "gb_rt.h"
#include "config.h"
#include <string.h>

typedef struct {
    int on, dac, len, len_en, timer;
    int vol, env_init, env_dir, env_period, env_timer;
    int duty, pos, freq;
    int sw_period, sw_dir, sw_shift, sw_timer, sw_on, sw_shadow, sw_neg;
} Sq;

static Sq c1, c2;
static struct { int on, dac, len, len_en, timer, freq, shift, pos; } c3;
static struct { int on, dac, len, len_en, timer, vol, env_init, env_dir, env_period, env_timer, shift, width, div, lfsr; } c4;
static uint8_t wave[16];
static uint8_t reg[0x30];  /* Raw NRxx register values (FF10..FF3F), retained for reads. */
static int power, fs_next; /* fs_next is the next frame-sequencer step to execute. */
static uint8_t nr50, nr51;

void (*apu_sink)(int16_t l, int16_t r) = NULL;
static int sample_rate = 48000;
static double acc, period_cyc = 4194304.0 / 48000.0;
static double sumL, sumR;
static int nsum;
static float capL, capR;

static const uint8_t DUTY[4] = {0x01, 0x81, 0x87, 0x7E};
static const int DIVT[8] = {8, 16, 32, 48, 64, 80, 96, 112};

static const uint8_t RMASK[0x30] = {
    /*10*/ 0x80, 0x3F, 0x00, 0xFF, 0xBF, 0xFF, 0x3F, 0x00, 0xFF, 0xBF, 0x7F, 0xFF, 0x9F, 0xFF, 0xBF, 0xFF,
    /*20*/ 0xFF, 0x00, 0x00, 0xBF, 0x00, 0x00, 0x70, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    /*30*/ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

/* ---------------- Helpers ---------------- */
static int sweep_calc(Sq *c) {
    int d = c->sw_shadow >> c->sw_shift;
    int n = c->sw_dir ? c->sw_shadow - d : c->sw_shadow + d;
    if (c->sw_dir) c->sw_neg = 1;
    if (n > 2047) c->on = 0;
    return n;
}

static void sq_trigger(Sq *c, int ch1) {
    if (c->len == 0) { c->len = 64; if (c->len_en && (fs_next & 1)) c->len--; }
    c->on = c->dac;
    c->timer = (2048 - c->freq) * 4;
    c->env_timer = c->env_period ? c->env_period : 8;
    c->vol = c->env_init;
    if (ch1) {
        c->sw_shadow = c->freq;
        c->sw_timer = c->sw_period ? c->sw_period : 8;
        c->sw_on = c->sw_period || c->sw_shift;
        c->sw_neg = 0;
        if (c->sw_shift) sweep_calc(c);
    }
    if (c->len == 0) c->on = 0;
}

static void env_clock(int *vol, int period, int dir, int *timer) {
    if (!period) return;
    if (--*timer <= 0) {
        *timer = period;
        if (dir && *vol < 15) (*vol)++;
        else if (!dir && *vol > 0) (*vol)--;
    }
}

static void frame_step(void) {
    int s = fs_next;
    fs_next = (fs_next + 1) & 7;
    if (!(s & 1)) { /* length */
        if (c1.len_en && c1.len && --c1.len == 0) c1.on = 0;
        if (c2.len_en && c2.len && --c2.len == 0) c2.on = 0;
        if (c3.len_en && c3.len && --c3.len == 0) c3.on = 0;
        if (c4.len_en && c4.len && --c4.len == 0) c4.on = 0;
    }
    if (s == 2 || s == 6) { /* sweep */
        if (--c1.sw_timer <= 0) {
            c1.sw_timer = c1.sw_period ? c1.sw_period : 8;
            if (c1.sw_on && c1.sw_period) {
                int n = sweep_calc(&c1);
                if (n <= 2047 && c1.sw_shift) {
                    c1.freq = c1.sw_shadow = n;
                    reg[0x03] = n & 0xFF;
                    reg[0x04] = (reg[0x04] & 0xF8) | (n >> 8);
                    sweep_calc(&c1);
                }
            }
        }
    }
    if (s == 7) {
        env_clock(&c1.vol, c1.env_period, c1.env_dir, &c1.env_timer);
        env_clock(&c2.vol, c2.env_period, c2.env_dir, &c2.env_timer);
        env_clock(&c4.vol, c4.env_period, c4.env_dir, &c4.env_timer);
    }
}

void apu_frame_tick(void) { if (power) frame_step(); }

static int sq_out(const Sq *c) {
    if (!c->on || !c->dac) return -1; /* -1 means the DAC is disabled. */
    return ((DUTY[c->duty] >> (7 - c->pos)) & 1) ? c->vol : 0;
}

/* ---------------- Clock (called every 4 T-cycles) ---------------- */
void apu_step4(void) {
    if (!power) { /* Output silence while continuing to produce samples. */
        sumL += 0; sumR += 0; nsum++;
    } else {
        Sq *sq[2] = {&c1, &c2};
        for (int i = 0; i < 2; i++) {
            Sq *c = sq[i];
            c->timer -= 4;
            while (c->timer <= 0) { c->timer += (2048 - c->freq) * 4; c->pos = (c->pos + 1) & 7; }
        }
        c3.timer -= 4;
        while (c3.timer <= 0) { c3.timer += (2048 - c3.freq) * 2; c3.pos = (c3.pos + 1) & 31; }
        c4.timer -= 4;
        while (c4.timer <= 0) {
            c4.timer += DIVT[c4.div] << c4.shift;
            if (c4.shift < 14) {
                int x = (c4.lfsr & 1) ^ ((c4.lfsr >> 1) & 1);
                c4.lfsr = (c4.lfsr >> 1) | (x << 14);
                if (c4.width) c4.lfsr = (c4.lfsr & ~0x40) | (x << 6);
            }
        }
        float ch[4];
        int o;
        o = sq_out(&c1); ch[0] = (o < 0 || !gb_cfg.chan[0]) ? 0.f : o / 7.5f - 1.f;
        o = sq_out(&c2); ch[1] = (o < 0 || !gb_cfg.chan[1]) ? 0.f : o / 7.5f - 1.f;
        if (c3.on && c3.dac && gb_cfg.chan[2]) {
            int b = wave[c3.pos >> 1], n = (c3.pos & 1) ? (b & 15) : (b >> 4);
            static const int sh[4] = {4, 0, 1, 2};
            ch[2] = (n >> sh[(reg[0x0C] >> 5) & 3]) / 7.5f - 1.f;
        } else ch[2] = 0.f;
        ch[3] = (c4.on && c4.dac && gb_cfg.chan[3]) ? ((c4.lfsr & 1) ? -1.f : c4.vol / 7.5f - 1.f) : 0.f;
        float l = 0, r = 0;
        for (int i = 0; i < 4; i++) {
            if (nr51 & (0x10 << i)) l += ch[i];
            if (nr51 & (1 << i)) r += ch[i];
        }
        l *= ((nr50 >> 4) & 7) + 1; r *= (nr50 & 7) + 1;
        sumL += l / 32.0; sumR += r / 32.0; nsum++;
    }
    acc += 4;
    if (acc >= period_cyc) {
        acc -= period_cyc;
        float l = nsum ? (float)(sumL / nsum) : 0, r = nsum ? (float)(sumR / nsum) : 0;
        sumL = sumR = 0; nsum = 0;
        float hl = l - capL, hr = r - capR;
        capL = l - hl * 0.996f; capR = r - hr * 0.996f;
        float v = gb_cfg.volume / 100.f * 32000.f;
        int il = (int)(hl * v), ir = (int)(hr * v);
        if (il > 32767) il = 32767; if (il < -32768) il = -32768;
        if (ir > 32767) ir = 32767; if (ir < -32768) ir = -32768;
        if (apu_sink) apu_sink((int16_t)il, (int16_t)ir);
    }
}

/* ---------------- Registers ---------------- */
uint8_t apu_read(uint16_t a) {
    if (a >= 0xFF30) return wave[a & 15];
    if (a == 0xFF26) return 0x70 | (power << 7) | (c1.on) | (c2.on << 1) | (c3.on << 2) | (c4.on << 3);
    if (a < 0xFF10 || a > 0xFF3F) return 0xFF;
    return reg[a - 0xFF10] | RMASK[a - 0xFF10];
}

static void power_off(void) {
    memset(&c1, 0, sizeof c1); memset(&c2, 0, sizeof c2);
    memset(&c3, 0, sizeof c3); memset(&c4, 0, sizeof c4);
    memset(reg, 0, sizeof reg);
    nr50 = nr51 = 0;
    power = 0;
}

void apu_write(uint16_t a, uint8_t v) {
    if (a >= 0xFF30) { wave[a & 15] = v; return; }
    if (a == 0xFF26) {
        if (!(v & 0x80)) { if (power) power_off(); }
        else if (!power) { power = 1; fs_next = 0; }
        return;
    }
    if (a < 0xFF10 || a > 0xFF25) return;
    if (!power) { /* On DMG, length counters can be written while sound is powered off. */
        if (a == 0xFF11) c1.len = 64 - (v & 63);
        else if (a == 0xFF16) c2.len = 64 - (v & 63);
        else if (a == 0xFF1B) c3.len = 256 - v;
        else if (a == 0xFF20) c4.len = 64 - (v & 63);
        return;
    }
    reg[a - 0xFF10] = v;
    int tr = v & 0x80;
    switch (a) {
    case 0xFF10:
        c1.sw_period = (v >> 4) & 7; c1.sw_dir = (v >> 3) & 1; c1.sw_shift = v & 7;
        if (!c1.sw_dir && c1.sw_neg) c1.on = 0;
        break;
    case 0xFF11: c1.duty = v >> 6; c1.len = 64 - (v & 63); break;
    case 0xFF12:
        c1.env_init = v >> 4; c1.env_dir = (v >> 3) & 1; c1.env_period = v & 7;
        c1.dac = (v & 0xF8) != 0; if (!c1.dac) c1.on = 0;
        break;
    case 0xFF13: c1.freq = (c1.freq & 0x700) | v; break;
    case 0xFF14: {
        int was = c1.len_en;
        c1.freq = (c1.freq & 0xFF) | ((v & 7) << 8); c1.len_en = (v >> 6) & 1;
        if (!was && c1.len_en && (fs_next & 1) && c1.len && --c1.len == 0 && !tr) c1.on = 0;
        if (tr) sq_trigger(&c1, 1);
        break; }
    case 0xFF16: c2.duty = v >> 6; c2.len = 64 - (v & 63); break;
    case 0xFF17:
        c2.env_init = v >> 4; c2.env_dir = (v >> 3) & 1; c2.env_period = v & 7;
        c2.dac = (v & 0xF8) != 0; if (!c2.dac) c2.on = 0;
        break;
    case 0xFF18: c2.freq = (c2.freq & 0x700) | v; break;
    case 0xFF19: {
        int was = c2.len_en;
        c2.freq = (c2.freq & 0xFF) | ((v & 7) << 8); c2.len_en = (v >> 6) & 1;
        if (!was && c2.len_en && (fs_next & 1) && c2.len && --c2.len == 0 && !tr) c2.on = 0;
        if (tr) sq_trigger(&c2, 0);
        break; }
    case 0xFF1A: c3.dac = (v >> 7) & 1; if (!c3.dac) c3.on = 0; break;
    case 0xFF1B: c3.len = 256 - v; break;
    case 0xFF1D: c3.freq = (c3.freq & 0x700) | v; break;
    case 0xFF1E: {
        int was = c3.len_en;
        c3.freq = (c3.freq & 0xFF) | ((v & 7) << 8); c3.len_en = (v >> 6) & 1;
        if (!was && c3.len_en && (fs_next & 1) && c3.len && --c3.len == 0 && !tr) c3.on = 0;
        if (tr) {
            if (c3.len == 0) { c3.len = 256; if (c3.len_en && (fs_next & 1)) c3.len--; }
            c3.on = c3.dac; c3.timer = (2048 - c3.freq) * 2 + 6; c3.pos = 0;
        }
        break; }
    case 0xFF20: c4.len = 64 - (v & 63); break;
    case 0xFF21:
        c4.env_init = v >> 4; c4.env_dir = (v >> 3) & 1; c4.env_period = v & 7;
        c4.dac = (v & 0xF8) != 0; if (!c4.dac) c4.on = 0;
        break;
    case 0xFF22: c4.shift = v >> 4; c4.width = (v >> 3) & 1; c4.div = v & 7; break;
    case 0xFF23: {
        int was = c4.len_en;
        c4.len_en = (v >> 6) & 1;
        if (!was && c4.len_en && (fs_next & 1) && c4.len && --c4.len == 0 && !tr) c4.on = 0;
        if (tr) {
            if (c4.len == 0) { c4.len = 64; if (c4.len_en && (fs_next & 1)) c4.len--; }
            c4.on = c4.dac; c4.timer = DIVT[c4.div] << c4.shift; c4.lfsr = 0x7FFF;
            c4.env_timer = c4.env_period ? c4.env_period : 8; c4.vol = c4.env_init;
        }
        break; }
    case 0xFF24: nr50 = v; break;
    case 0xFF25: nr51 = v; break;
    default: break;
    }
}

void apu_init(int rate) {
    sample_rate = rate > 0 ? rate : 48000;
    period_cyc = 4194304.0 / sample_rate;
    power_off();
    power = 1; fs_next = 0;
    /* State after the DMG boot ROM, with the boot sound already silenced. */
    apu_write(0xFF24, 0x77); apu_write(0xFF25, 0xF3);
    apu_write(0xFF11, 0xBF); apu_write(0xFF12, 0xF3); apu_write(0xFF14, 0xBF);
    c1.vol = 0;
    for (int i = 0; i < 16; i++) wave[i] = (i & 1) ? 0xFF : 0x00;
}
