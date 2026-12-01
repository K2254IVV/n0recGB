#include "nes.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct Nes {
    uint8_t *prg;
    size_t prg_size;
    uint8_t chr[8192];
    int chr_ram;
    uint8_t prg_ram[8192], ram[2048], nametable[2048], palette[32], oam[256];
    uint8_t ctrl, mask, status, oam_addr, scroll_x, scroll_y, ppu_latch, ppu_data_buffer;
    uint16_t ppu_addr;
    uint8_t controller, controller_shift, controller_strobe;
    uint8_t a, x, y, p, sp;
    uint16_t pc;
    uint64_t cycles, frames;
    uint32_t fb[NES_WIDTH * NES_HEIGHT];
    NesTraceCallback trace_callback;
    void *trace_user_data;
    int mapper;
    int vertical_mirroring;
};

enum { C=1, Z=2, I=4, D=8, B=16, U=32, V=64, N=128 };
static const uint32_t colors[64] = {
    0x666666,0x002A88,0x1412A7,0x3B00A4,0x5C007E,0x6E0040,0x6C0700,0x561D00,
    0x333500,0x0B4800,0x005200,0x004F08,0x00404D,0x000000,0x000000,0x000000,
    0xADADAD,0x155FD9,0x4240FF,0x7527FE,0xA01ACC,0xB71E7B,0xB53120,0x994E00,
    0x6B6D00,0x388700,0x0C9300,0x008F32,0x007C8D,0x000000,0x000000,0x000000,
    0xFFFEFF,0x64B0FF,0x9290FF,0xC676FF,0xF36AFF,0xFE6ECC,0xFE8170,0xEA9E22,
    0xBCBE00,0x88D800,0x5CE430,0x45E082,0x48CDDE,0x4F4F4F,0x000000,0x000000,
    0xFFFEFF,0xC0DFFF,0xD3D2FF,0xE8C8FF,0xFBC2FF,0xFEC4EA,0xFECCC5,0xF7D8A5,
    0xE4E594,0xCFEF96,0xBDF4AB,0xB3F3CC,0xB5EBF2,0xB8B8B8,0x000000,0x000000
};
static uint8_t rd(Nes *n, uint16_t a);
static void wr(Nes *n, uint16_t a, uint8_t v);
static uint8_t pr(Nes *n, uint16_t a) {
    a &= 0x3fff;
    if (a < 0x2000) return n->chr[a];
    if (a < 0x3f00) {
        uint16_t t = (a - 0x2000) & 0x0fff;
        unsigned table = t >> 10, off = t & 0x3ff;
        table = n->vertical_mirroring ? (table & 1) : (table >> 1);
        return n->nametable[table * 0x400 + off];
    }
    unsigned p = (a - 0x3f00) & 31;
    if ((p & 0x13) == 0x10) p &= 0x0f;
    return n->palette[p] & 0x3f;
}
static void pw(Nes *n, uint16_t a, uint8_t v) {
    a &= 0x3fff;
    if (a < 0x2000) { if (n->chr_ram) n->chr[a] = v; return; }
    if (a < 0x3f00) {
        uint16_t t = (a - 0x2000) & 0x0fff;
        unsigned table = t >> 10, off = t & 0x3ff;
        table = n->vertical_mirroring ? (table & 1) : (table >> 1);
        n->nametable[table * 0x400 + off] = v; return;
    }
    unsigned p = (a - 0x3f00) & 31;
    if ((p & 0x13) == 0x10) p &= 0x0f;
    n->palette[p] = v & 0x3f;
}
static uint8_t rd(Nes *n, uint16_t a) {
    if (a < 0x2000) return n->ram[a & 0x7ff];
    if (a < 0x4000) {
        uint8_t r = 0;
        switch (0x2000 | (a & 7)) {
        case 0x2002: r = (n->status & 0xe0) | (n->ppu_data_buffer & 0x1f); n->status &= ~0x80; n->ppu_latch = 0; return r;
        case 0x2004: return n->oam[n->oam_addr];
        case 0x2007: { uint16_t a = n->ppu_addr & 0x3fff; r = n->ppu_data_buffer; n->ppu_data_buffer = pr(n, a); if (a >= 0x3f00) r = n->ppu_data_buffer; n->ppu_addr += (n->ctrl & 4) ? 32 : 1; return r; }
        default: return 0;
        }
    }
    if (a == 0x4016) {
        uint8_t bit = n->controller_shift & 1;
        if (!n->controller_strobe) n->controller_shift = (n->controller_shift >> 1) | 0x80;
        return bit | 0x40;
    }
    if (a >= 0x6000 && a < 0x8000) return n->prg_ram[a - 0x6000];
    if (a >= 0x8000 && n->prg_size) return n->prg[(a - 0x8000) % n->prg_size];
    return 0;
}
static void wr(Nes *n, uint16_t a, uint8_t v) {
    if (a < 0x2000) { n->ram[a & 0x7ff] = v; return; }
    if (a < 0x4000) {
        switch (0x2000 | (a & 7)) {
        case 0x2000: n->ctrl = v; break;
        case 0x2001: n->mask = v; break;
        case 0x2003: n->oam_addr = v; break;
        case 0x2004: n->oam[n->oam_addr++] = v; break;
        case 0x2005: if (!n->ppu_latch) n->scroll_x = v; else n->scroll_y = v; n->ppu_latch ^= 1; break;
        case 0x2006: if (!n->ppu_latch) n->ppu_addr = (uint16_t)((v & 0x3f) << 8); else n->ppu_addr = (uint16_t)((n->ppu_addr & 0xff00) | v); n->ppu_latch ^= 1; break;
        case 0x2007: pw(n, n->ppu_addr, v); n->ppu_addr += (n->ctrl & 4) ? 32 : 1; break;
        }
        return;
    }
    if (a == 0x4014) {
        uint16_t base = (uint16_t)v << 8;
        for (unsigned i = 0; i < 256; ++i) n->oam[n->oam_addr++] = rd(n, base + i);
        n->cycles += 513; return;
    }
    if (a == 0x4016) { n->controller_strobe = v & 1; if (n->controller_strobe) n->controller_shift = n->controller; return; }
    if (a >= 0x6000 && a < 0x8000) n->prg_ram[a - 0x6000] = v;
}
static void flags(Nes *n, uint8_t v) { n->p = (n->p & ~(N|Z)) | (v ? 0 : Z) | (v & N) | U; }
static uint8_t fetch(Nes *n) { return rd(n, n->pc++); }
static uint16_t word(Nes *n) { uint8_t l = fetch(n), h = fetch(n); return (uint16_t)(l | (h << 8)); }
static void push(Nes *n, uint8_t v) { wr(n, 0x100 | n->sp--, v); }
static uint8_t pop(Nes *n) { return rd(n, 0x100 | ++n->sp); }
static void push16(Nes *n, uint16_t v) { push(n, v >> 8); push(n, v); }
static uint16_t pop16(Nes *n) { uint8_t l = pop(n), h = pop(n); return (uint16_t)(l | (h << 8)); }
static uint16_t zp(Nes *n) { return fetch(n); }
static uint16_t zpx(Nes *n) { return (uint8_t)(fetch(n) + n->x); }
static uint16_t zpy(Nes *n) { return (uint8_t)(fetch(n) + n->y); }
static uint16_t absx(Nes *n) { return (uint16_t)(word(n) + n->x); }
static uint16_t absy(Nes *n) { return (uint16_t)(word(n) + n->y); }
static uint16_t indx(Nes *n) { uint8_t p = (uint8_t)(fetch(n) + n->x); return (uint16_t)(rd(n,p) | (rd(n,(uint8_t)(p+1)) << 8)); }
static uint16_t indy(Nes *n) { uint8_t p = fetch(n); return (uint16_t)((rd(n,p) | (rd(n,(uint8_t)(p+1)) << 8)) + n->y); }
static void branch(Nes *n, int take) { int8_t d = (int8_t)fetch(n); if (take) { n->pc = (uint16_t)(n->pc + d); n->cycles += 1; } }
static void adc(Nes *n, uint8_t v) {
    unsigned sum = n->a + v + ((n->p & C) != 0);
    uint8_t r = (uint8_t)sum;
    n->p = (n->p & ~(C|V)) | (sum > 255 ? C : 0) | ((~(n->a ^ v) & (n->a ^ r) & 0x80) ? V : 0);
    n->a = r; flags(n, r);
}
static void cmp(Nes *n, uint8_t a, uint8_t v) { uint8_t r = (uint8_t)(a - v); n->p = (n->p & ~C) | (a >= v ? C : 0); flags(n, r); }
static void render(Nes *n) {
    unsigned bg = (n->ctrl >> 4) & 1;
    for (unsigned y = 0; y < 240; ++y) for (unsigned x = 0; x < 256; ++x) {
        unsigned sx = (x + n->scroll_x) & 511, sy = (y + n->scroll_y) % 480;
        unsigned nt = (sx >> 8) | ((sy / 240) << 1);
        unsigned nt_page = n->vertical_mirroring ? (nt & 1) : (nt >> 1);
        unsigned tx = (sx & 255) >> 3, ty = (sy % 240) >> 3;
        unsigned tile = n->nametable[nt_page * 0x400 + ty * 32 + tx];
        unsigned row = sy & 7, col = sx & 7;
        unsigned pat = tile * 16 + row;
        uint8_t lo = pr(n, bg * 0x1000 + pat), hi = pr(n, bg * 0x1000 + pat + 8);
        unsigned bit = 7 - col, pix = ((lo >> bit) & 1) | (((hi >> bit) & 1) << 1);
        unsigned pal = 0;
        if (pix) {
            unsigned attr = n->nametable[nt_page * 0x400 + 0x3c0 + (ty >> 2) * 8 + (tx >> 2)];
            unsigned shift = ((ty & 2) << 1) | (tx & 2);
            pal = (attr >> shift) & 3;
        }
        uint8_t ci = pr(n, 0x3f00 + pal * 4 + pix);
        n->fb[y * 256 + x] = 0xff000000u | colors[ci & 63];
    }
}
static int step(Nes *n) {
    uint8_t op = fetch(n), v, r; uint16_t a;
    switch (op) {
    case 0xEA: return 2; /* NOP */
    case 0xA9: n->a=fetch(n); flags(n,n->a); return 2;
    case 0xA5: n->a=rd(n,zp(n)); flags(n,n->a); return 3;
    case 0xB5: n->a=rd(n,zpx(n)); flags(n,n->a); return 4;
    case 0xAD: n->a=rd(n,word(n)); flags(n,n->a); return 4;
    case 0xBD: n->a=rd(n,absx(n)); flags(n,n->a); return 4;
    case 0xB9: n->a=rd(n,absy(n)); flags(n,n->a); return 4;
    case 0xA1: n->a=rd(n,indx(n)); flags(n,n->a); return 6;
    case 0xB1: n->a=rd(n,indy(n)); flags(n,n->a); return 5;
    case 0xA2: n->x=fetch(n); flags(n,n->x); return 2;
    case 0xA6: n->x=rd(n,zp(n)); flags(n,n->x); return 3;
    case 0xB6: n->x=rd(n,zpy(n)); flags(n,n->x); return 4;
    case 0xAE: n->x=rd(n,word(n)); flags(n,n->x); return 4;
    case 0xBE: n->x=rd(n,absy(n)); flags(n,n->x); return 4;
    case 0xA0: n->y=fetch(n); flags(n,n->y); return 2;
    case 0xA4: n->y=rd(n,zp(n)); flags(n,n->y); return 3;
    case 0xB4: n->y=rd(n,zpx(n)); flags(n,n->y); return 4;
    case 0xAC: n->y=rd(n,word(n)); flags(n,n->y); return 4;
    case 0xBC: n->y=rd(n,absx(n)); flags(n,n->y); return 4;
    case 0x85: wr(n,zp(n),n->a); return 3;
    case 0x95: wr(n,zpx(n),n->a); return 4;
    case 0x8D: wr(n,word(n),n->a); return 4;
    case 0x9D: wr(n,absx(n),n->a); return 5;
    case 0x99: wr(n,absy(n),n->a); return 5;
    case 0x81: wr(n,indx(n),n->a); return 6;
    case 0x91: wr(n,indy(n),n->a); return 6;
    case 0x86: wr(n,zp(n),n->x); return 3;
    case 0x96: wr(n,zpy(n),n->x); return 4;
    case 0x8E: wr(n,word(n),n->x); return 4;
    case 0x84: wr(n,zp(n),n->y); return 3;
    case 0x94: wr(n,zpx(n),n->y); return 4;
    case 0x8C: wr(n,word(n),n->y); return 4;
    case 0xAA: n->x=n->a; flags(n,n->x); return 2;
    case 0x8A: n->a=n->x; flags(n,n->a); return 2;
    case 0xA8: n->y=n->a; flags(n,n->y); return 2;
    case 0x98: n->a=n->y; flags(n,n->a); return 2;
    case 0xBA: n->x=n->sp; flags(n,n->x); return 2;
    case 0x9A: n->sp=n->x; return 2;
    case 0xE8: ++n->x; flags(n,n->x); return 2;
    case 0xCA: --n->x; flags(n,n->x); return 2;
    case 0xC8: ++n->y; flags(n,n->y); return 2;
    case 0x88: --n->y; flags(n,n->y); return 2;
    case 0x69: adc(n,fetch(n)); return 2;
    case 0x65: adc(n,rd(n,zp(n))); return 3;
    case 0x75: adc(n,rd(n,zpx(n))); return 4;
    case 0x6D: adc(n,rd(n,word(n))); return 4;
    case 0x7D: adc(n,rd(n,absx(n))); return 4;
    case 0x79: adc(n,rd(n,absy(n))); return 4;
    case 0x61: adc(n,rd(n,indx(n))); return 6;
    case 0x71: adc(n,rd(n,indy(n))); return 5;
    case 0xE9: case 0xEB: adc(n,(uint8_t)~fetch(n)); return 2;
    case 0xE5: adc(n,(uint8_t)~rd(n,zp(n))); return 3;
    case 0xF5: adc(n,(uint8_t)~rd(n,zpx(n))); return 4;
    case 0xED: adc(n,(uint8_t)~rd(n,word(n))); return 4;
    case 0xFD: adc(n,(uint8_t)~rd(n,absx(n))); return 4;
    case 0xF9: adc(n,(uint8_t)~rd(n,absy(n))); return 4;
    case 0xE1: adc(n,(uint8_t)~rd(n,indx(n))); return 6;
    case 0xF1: adc(n,(uint8_t)~rd(n,indy(n))); return 5;
    case 0x29: n->a &= fetch(n); flags(n,n->a); return 2;
    case 0x25: n->a &= rd(n,zp(n)); flags(n,n->a); return 3;
    case 0x35: n->a &= rd(n,zpx(n)); flags(n,n->a); return 4;
    case 0x2D: n->a &= rd(n,word(n)); flags(n,n->a); return 4;
    case 0x3D: n->a &= rd(n,absx(n)); flags(n,n->a); return 4;
    case 0x39: n->a &= rd(n,absy(n)); flags(n,n->a); return 4;
    case 0x21: n->a &= rd(n,indx(n)); flags(n,n->a); return 6;
    case 0x31: n->a &= rd(n,indy(n)); flags(n,n->a); return 5;
    case 0x09: n->a |= fetch(n); flags(n,n->a); return 2;
    case 0x05: n->a |= rd(n,zp(n)); flags(n,n->a); return 3;
    case 0x15: n->a |= rd(n,zpx(n)); flags(n,n->a); return 4;
    case 0x0D: n->a |= rd(n,word(n)); flags(n,n->a); return 4;
    case 0x1D: n->a |= rd(n,absx(n)); flags(n,n->a); return 4;
    case 0x19: n->a |= rd(n,absy(n)); flags(n,n->a); return 4;
    case 0x01: n->a |= rd(n,indx(n)); flags(n,n->a); return 6;
    case 0x11: n->a |= rd(n,indy(n)); flags(n,n->a); return 5;
    case 0x49: n->a ^= fetch(n); flags(n,n->a); return 2;
    case 0x45: n->a ^= rd(n,zp(n)); flags(n,n->a); return 3;
    case 0x55: n->a ^= rd(n,zpx(n)); flags(n,n->a); return 4;
    case 0x4D: n->a ^= rd(n,word(n)); flags(n,n->a); return 4;
    case 0x5D: n->a ^= rd(n,absx(n)); flags(n,n->a); return 4;
    case 0x59: n->a ^= rd(n,absy(n)); flags(n,n->a); return 4;
    case 0x41: n->a ^= rd(n,indx(n)); flags(n,n->a); return 6;
    case 0x51: n->a ^= rd(n,indy(n)); flags(n,n->a); return 5;
    case 0xC9: cmp(n,n->a,fetch(n)); return 2;
    case 0xC5: cmp(n,n->a,rd(n,zp(n))); return 3;
    case 0xD5: cmp(n,n->a,rd(n,zpx(n))); return 4;
    case 0xCD: cmp(n,n->a,rd(n,word(n))); return 4;
    case 0xDD: cmp(n,n->a,rd(n,absx(n))); return 4;
    case 0xD9: cmp(n,n->a,rd(n,absy(n))); return 4;
    case 0xC1: cmp(n,n->a,rd(n,indx(n))); return 6;
    case 0xD1: cmp(n,n->a,rd(n,indy(n))); return 5;
    case 0xE0: cmp(n,n->x,fetch(n)); return 2;
    case 0xE4: cmp(n,n->x,rd(n,zp(n))); return 3;
    case 0xEC: cmp(n,n->x,rd(n,word(n))); return 4;
    case 0xC0: cmp(n,n->y,fetch(n)); return 2;
    case 0xC4: cmp(n,n->y,rd(n,zp(n))); return 3;
    case 0xCC: cmp(n,n->y,rd(n,word(n))); return 4;
    case 0x24: v=rd(n,zp(n)); n->p=(n->p&~(N|V|Z))|(v&(N|V))|((n->a&v)?0:Z); return 3;
    case 0x2C: v=rd(n,word(n)); n->p=(n->p&~(N|V|Z))|(v&(N|V))|((n->a&v)?0:Z); return 4;
    case 0xE6: a=zp(n); v=rd(n,a)+1; wr(n,a,v); flags(n,v); return 5;
    case 0xF6: a=zpx(n); v=rd(n,a)+1; wr(n,a,v); flags(n,v); return 6;
    case 0xEE: a=word(n); v=rd(n,a)+1; wr(n,a,v); flags(n,v); return 6;
    case 0xFE: a=absx(n); v=rd(n,a)+1; wr(n,a,v); flags(n,v); return 7;
    case 0xC6: a=zp(n); v=rd(n,a)-1; wr(n,a,v); flags(n,v); return 5;
    case 0xD6: a=zpx(n); v=rd(n,a)-1; wr(n,a,v); flags(n,v); return 6;
    case 0xCE: a=word(n); v=rd(n,a)-1; wr(n,a,v); flags(n,v); return 6;
    case 0xDE: a=absx(n); v=rd(n,a)-1; wr(n,a,v); flags(n,v); return 7;
    case 0x4C: n->pc=word(n); return 3;
    case 0x6C: a=word(n); n->pc=(uint16_t)(rd(n,a) | (rd(n,(a & 0xff00) | ((a+1)&255)) << 8)); return 5;
    case 0x20: a=word(n); push16(n,n->pc-1); n->pc=a; return 6;
    case 0x60: n->pc=pop16(n)+1; return 6;
    case 0x40: n->p=(pop(n)&~B)|U; n->pc=pop16(n); return 6;
    case 0x00: n->pc+=1; push16(n,n->pc); push(n,n->p|B|U); n->p|=I; n->pc=(uint16_t)(rd(n,0xfffe)|(rd(n,0xffff)<<8)); return 7;
    case 0x48: push(n,n->a); return 3;
    case 0x68: n->a=pop(n); flags(n,n->a); return 4;
    case 0x08: push(n,n->p|B|U); return 3;
    case 0x28: n->p=(pop(n)&~B)|U; return 4;
    case 0x10: branch(n,!(n->p&N)); return 2;
    case 0x30: branch(n,n->p&N); return 2;
    case 0x50: branch(n,!(n->p&V)); return 2;
    case 0x70: branch(n,n->p&V); return 2;
    case 0x90: branch(n,!(n->p&C)); return 2;
    case 0xB0: branch(n,n->p&C); return 2;
    case 0xD0: branch(n,!(n->p&Z)); return 2;
    case 0xF0: branch(n,n->p&Z); return 2;
    case 0x18: n->p&=~C; return 2;
    case 0x38: n->p|=C; return 2;
    case 0x58: n->p&=~I; return 2;
    case 0x78: n->p|=I; return 2;
    case 0xB8: n->p&=~V; return 2;
    case 0xD8: n->p&=~D; return 2;
    case 0xF8: n->p|=D; return 2;
    case 0x0A: v=n->a; r=(uint8_t)(v<<1); n->p=(n->p&~C)|(v>>7); n->a=r; flags(n,r); return 2;
    case 0x06: a=zp(n); v=rd(n,a); n->p=(n->p&~C)|(v>>7); r=(uint8_t)(v<<1); wr(n,a,r); flags(n,r); return 5;
    case 0x16: a=zpx(n); v=rd(n,a); n->p=(n->p&~C)|(v>>7); r=(uint8_t)(v<<1); wr(n,a,r); flags(n,r); return 6;
    case 0x0E: a=word(n); v=rd(n,a); n->p=(n->p&~C)|(v>>7); r=(uint8_t)(v<<1); wr(n,a,r); flags(n,r); return 6;
    case 0x1E: a=absx(n); v=rd(n,a); n->p=(n->p&~C)|(v>>7); r=(uint8_t)(v<<1); wr(n,a,r); flags(n,r); return 7;
    case 0x46: a=zp(n); v=rd(n,a); n->p=(n->p&~C)|(v&1); r=v>>1; wr(n,a,r); flags(n,r); return 5;
    case 0x56: a=zpx(n); v=rd(n,a); n->p=(n->p&~C)|(v&1); r=v>>1; wr(n,a,r); flags(n,r); return 6;
    case 0x4E: a=word(n); v=rd(n,a); n->p=(n->p&~C)|(v&1); r=v>>1; wr(n,a,r); flags(n,r); return 6;
    case 0x5E: a=absx(n); v=rd(n,a); n->p=(n->p&~C)|(v&1); r=v>>1; wr(n,a,r); flags(n,r); return 7;
    case 0x26: a=zp(n); v=rd(n,a); r=(uint8_t)((v<<1)|((n->p&C)?1:0)); n->p=(n->p&~C)|(v>>7); wr(n,a,r); flags(n,r); return 5;
    case 0x36: a=zpx(n); v=rd(n,a); r=(uint8_t)((v<<1)|((n->p&C)?1:0)); n->p=(n->p&~C)|(v>>7); wr(n,a,r); flags(n,r); return 6;
    case 0x2E: a=word(n); v=rd(n,a); r=(uint8_t)((v<<1)|((n->p&C)?1:0)); n->p=(n->p&~C)|(v>>7); wr(n,a,r); flags(n,r); return 6;
    case 0x3E: a=absx(n); v=rd(n,a); r=(uint8_t)((v<<1)|((n->p&C)?1:0)); n->p=(n->p&~C)|(v>>7); wr(n,a,r); flags(n,r); return 7;
    case 0x66: a=zp(n); v=rd(n,a); r=(uint8_t)((v>>1)|((n->p&C)?0x80:0)); n->p=(n->p&~C)|(v&1); wr(n,a,r); flags(n,r); return 5;
    case 0x76: a=zpx(n); v=rd(n,a); r=(uint8_t)((v>>1)|((n->p&C)?0x80:0)); n->p=(n->p&~C)|(v&1); wr(n,a,r); flags(n,r); return 6;
    case 0x6E: a=word(n); v=rd(n,a); r=(uint8_t)((v>>1)|((n->p&C)?0x80:0)); n->p=(n->p&~C)|(v&1); wr(n,a,r); flags(n,r); return 6;
    case 0x7E: a=absx(n); v=rd(n,a); r=(uint8_t)((v>>1)|((n->p&C)?0x80:0)); n->p=(n->p&~C)|(v&1); wr(n,a,r); flags(n,r); return 7;
    case 0x4A: v=n->a; n->p=(n->p&~C)|(v&1); n->a=v>>1; flags(n,n->a); return 2;
    case 0x2A: v=n->a; r=(v<<1)|((n->p&C)?1:0); n->p=(n->p&~C)|(v>>7); n->a=r; flags(n,r); return 2;
    case 0x6A: v=n->a; r=(v>>1)|((n->p&C)?0x80:0); n->p=(n->p&~C)|(v&1); n->a=r; flags(n,r); return 2;
    default: return -1;
    }
}
Nes *nes_create(void) { return (Nes *)calloc(1,sizeof(Nes)); }
void nes_destroy(Nes *n) { if(n){ free(n->prg); free(n); } }
int nes_load_ines(Nes *n,const char *path,char *err,size_t cap) {
    if(!n||!path) return 0;
    FILE *f=fopen(path,"rb"); if(!f){ if(err&&cap) snprintf(err,cap,"cannot open ROM"); return 0; }
    fseek(f,0,SEEK_END); long sz=ftell(f); rewind(f);
    if(sz<16){ fclose(f); if(err&&cap) snprintf(err,cap,"file is not iNES"); return 0; }
    uint8_t h[16]; if(fread(h,1,16,f)!=16||memcmp(h,"NES\x1a",4)){ fclose(f); if(err&&cap) snprintf(err,cap,"invalid iNES header"); return 0; }
    int mapper=(h[6]>>4)|(h[7]&0xf0);
    if((h[7]&0x0c)==0x08 || mapper!=0 || (h[4]!=1&&h[4]!=2) || h[5]>1){ fclose(f); if(err&&cap) snprintf(err,cap,"initial NESRuntime supports iNES NROM only (mapper 0, 16/32 KiB PRG, up to 8 KiB CHR)"); return 0; }
    if(h[6]&4) fseek(f,512,SEEK_CUR);
    size_t ps=(size_t)h[4]*16384, cs=(size_t)h[5]*8192;
    uint8_t *prg=(uint8_t*)malloc(ps);
    if(!prg||fread(prg,1,ps,f)!=ps){ free(prg); fclose(f); if(err&&cap) snprintf(err,cap,"truncated PRG ROM"); return 0; }
    memset(n->chr,0,sizeof n->chr); n->chr_ram=(cs==0);
    if(cs && fread(n->chr,1,cs,f)!=cs){ free(prg); fclose(f); if(err&&cap) snprintf(err,cap,"truncated CHR ROM"); return 0; }
    fclose(f); free(n->prg); n->prg=prg; n->prg_size=ps; n->mapper=mapper; n->vertical_mirroring=(h[6]&1)!=0;
    memset(n->ram,0,sizeof n->ram); memset(n->nametable,0,sizeof n->nametable); memset(n->palette,0,sizeof n->palette); memset(n->oam,0xff,sizeof n->oam);
    return nes_reset(n);
}
void nes_set_controller(Nes *n,uint8_t buttons){if(n)n->controller=buttons;}
void nes_set_trace_callback(Nes *n,NesTraceCallback callback,void *user_data){
    if(n){n->trace_callback=callback;n->trace_user_data=user_data;}
}
int nes_reset(Nes *n) { if(!n||!n->prg) return 0; n->a=n->x=n->y=0; n->sp=0xfd; n->p=I|U; n->cycles=0; n->frames=0; n->pc=(uint16_t)(rd(n,0xfffc)|(rd(n,0xfffd)<<8)); return 1; }
int nes_run_frame(Nes *n) {
    if(!n||!n->prg) return 0;
    uint64_t target=n->cycles+29780;
    while(n->cycles<target){
        if (n->trace_callback) n->trace_callback(n->pc, n->cycles, n->trace_user_data);
        int c=step(n);
        if(c<0) return 0;
        n->cycles+=(unsigned)c;
    }
    render(n); n->status|=0x80; ++n->frames; return 1;
}
const uint32_t *nes_framebuffer(const Nes *n){return n?n->fb:NULL;}
uint64_t nes_frame_count(const Nes *n){return n?n->frames:0;}
uint16_t nes_pc(const Nes *n){return n?n->pc:0;}
uint32_t nes_frame_crc32(const Nes *n){
    if(!n)return 0; uint32_t c=0xffffffffu;
    for(size_t i=0;i<sizeof n->fb;i++){c^=((const uint8_t*)n->fb)[i]; for(int b=0;b<8;b++)c=(c>>1)^(0xedb88320u&-(int)(c&1));}
    return c^0xffffffffu;
}
