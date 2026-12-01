#include "config.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _MSC_VER
#define strcasecmp _stricmp
#endif

GbConfig gb_cfg;
uint32_t gb_pal[4] = {0xFFE0F8D0, 0xFF88C070, 0xFF346856, 0xFF081820};
uint32_t gb_pal_obj[2][4] = {{0xFFE0F8D0, 0xFF88C070, 0xFF346856, 0xFF081820}, {0xFFE0F8D0, 0xFF88C070, 0xFF346856, 0xFF081820}};

static const char DEFAULT_INI[] =
    "; N0Rec config.ini - settings are stored beside the game. Lines beginning with ; are comments.\n"
    "\n"
    "[Video]\n"
    "; window scale factor (160x144 * WindowScale)\n"
    "WindowScale=4\n"
    "; Filter: nearest (default) | scale2x | scale3x | scale4x | eagle2x | bilinear | sharp\n"
    ";   (hq2x is not available yet). bilinear - linear interpolation; sharp keeps crisp pixels with smoothed edges\n"
    "Filter=nearest\n"
    "; filter sprites ONLY (the background keeps using Filter). same = follow Filter.\n"
    "; Example: Filter=nearest, SpriteFilter=scale2x gives smooth sprites on a crisp background\n"
    "SpriteFilter=same\n"
    "; Effect: none | scanlines | lcdgrid  (screen effects applied over the image)\n"
    "Effect=none\n"
    "; Aspect: integer (integer scaling with crisp pixels) | fit (preserve aspect ratio) |\n"
    ";         stretch (fill the window) | W:H - scale to an aspect ratio such as 16:9 or 4:3 (widescreen)\n"
    "Aspect=integer\n"
    "; 1 = start in fullscreen mode (toggle with the Fullscreen binding)\n"
    "Fullscreen=0\n"
    "; 1 = borderless window (borderless)\n"
    "Borderless=0\n"
    "; per-scanline sprite limit: 0 disables the limit (original hardware allows 10, which can cause sprite flicker)\n"
    "SpriteLimit=0\n"
    "\n"
    "[Emulation]\n"
    "; speed percentage; 100 matches hardware speed. Game time is scaled consistently without changing game logic\n"
    "Speed=100\n"
    "; speed while holding FastForward, in percent; 0 is unlimited\n"
    "FastForwardSpeed=0\n"
    "; auto skips rendering when the frontend cannot keep up with 60 FPS (game logic remains at normal speed); off disables skipping\n"
    "FrameSkip=auto\n"
    "; 1 = color correction for GBC (similar to the original display)\n"
    "ColorCorrection=1\n"
    "\n"
    "[Palette]\n"
    "; palette for DMG games (GBC games use their own colors). See README for presets\n"
    "; dmg pocket light gray bw sepia amber ocean sunset ... (see README) | custom\n"
    "Preset=dmg\n"
    "; separate sprite palettes (default = Preset): Obj0Preset= / Obj1Preset=\n"
    "; used with Preset=custom; RRGGBB format, light to dark\n"
    "Color0=E0F8D0\n"
    "Color1=88C070\n"
    "Color2=346856\n"
    "Color3=081820\n"
    "\n"
    "[Audio]\n"
    "Enabled=1\n"
    "; volume 0..100\n"
    "Volume=60\n"
    "SampleRate=48000\n"
    "; enable APU channels individually (useful for debugging)\n"
    "Channel1=1\n"
    "Channel2=1\n"
    "Channel3=1\n"
    "Channel4=1\n"
    "\n"
    "[Input]\n"
    "; multiple comma-separated bindings can be assigned to each action.\n"
    "; keyboard keys: SDL/Qt names (Right, Z, Return, Backspace, Escape, Tab, F11 ...)\n"
    "; gamepad (SDL frontend only): Pad:South Pad:East Pad:West Pad:North Pad:Back Pad:Start\n"
    ";   Pad:LeftShoulder Pad:RightShoulder Pad:LeftStick Pad:RightStick Pad:DPadUp/Down/Left/Right\n"
    ";   Pad:StickUp/Down/Left/Right (left stick) Pad:LeftTrigger Pad:RightTrigger\n"
    "Right=Right, Pad:DPadRight, Pad:StickRight\n"
    "Left=Left, Pad:DPadLeft, Pad:StickLeft\n"
    "Up=Up, Pad:DPadUp, Pad:StickUp\n"
    "Down=Down, Pad:DPadDown, Pad:StickDown\n"
    "A=X, Pad:East\n"
    "B=Z, Pad:South\n"
    "Select=Backspace, Pad:Back\n"
    "Start=Return, Pad:Start\n"
    "Exit=Escape\n"
    "; hold to fast-forward\n"
    "FastForward=Tab, Pad:RightShoulder\n"
    "Fullscreen=F11\n";

typedef struct { char sec[32], key[32], val[64]; } Entry;
static Entry ent[128];
static int nent;

static void trim(char *s) {
    char *p = s;
    while (isspace((unsigned char)*p)) p++;
    memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = 0;
}

static void parse(FILE *f) {
    char line[256], sec[32] = "";
    while (fgets(line, sizeof line, f) && nent < 128) {
        trim(line);
        if (!line[0] || line[0] == ';' || line[0] == '#') continue;
        if (line[0] == '[') {
            char *e = strchr(line, ']');
            if (e) { *e = 0; snprintf(sec, sizeof sec, "%.31s", line + 1); }
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *v = eq + 1;
        char *sc = strchr(v, ';');
        if (sc) *sc = 0;
        trim(line); trim(v);
        snprintf(ent[nent].sec, 32, "%.31s", sec);
        snprintf(ent[nent].key, 32, "%.31s", line);
        snprintf(ent[nent].val, 64, "%.63s", v);
        nent++;
    }
}

static const char *get(const char *sec, const char *key, const char *def) {
    for (int i = 0; i < nent; i++)
        if (!strcasecmp(ent[i].sec, sec) && !strcasecmp(ent[i].key, key)) return ent[i].val;
    return def;
}
static int geti(const char *sec, const char *key, int def) {
    const char *v = get(sec, key, NULL);
    return v ? atoi(v) : def;
}
static uint32_t getcol(const char *key, uint32_t def) {
    const char *v = get("Palette", key, NULL);
    if (!v) return def;
    if (*v == '#') v++;
    return 0xFF000000u | ((uint32_t)strtoul(v, NULL, 16) & 0xFFFFFFu);
}

static const struct { const char *name; uint32_t c[4]; } PRESETS[] = {
    {"dmg", {0xFFE0F8D0, 0xFF88C070, 0xFF346856, 0xFF081820}},
    {"dmg-olive", {0xFF9BBC0F, 0xFF8BAC0F, 0xFF306230, 0xFF0F380F}},
    {"pocket", {0xFFC4CFA1, 0xFF8B956D, 0xFF4D533C, 0xFF1F1F1F}},
    {"light", {0xFF00B581, 0xFF009A71, 0xFF00694A, 0xFF004F3B}},
    {"gray", {0xFFFFFFFF, 0xFFAAAAAA, 0xFF555555, 0xFF000000}},
    {"bw", {0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0xFF000000}},
    {"sepia", {0xFFF4E9D3, 0xFFC9A66B, 0xFF7A5230, 0xFF2B1810}},
    {"amber", {0xFFFFE9A8, 0xFFE0A830, 0xFF8A5A10, 0xFF2A1800}},
    {"ocean", {0xFFE0F7FA, 0xFF4DD0E1, 0xFF00838F, 0xFF004D40}},
    {"sunset", {0xFFFFF3B0, 0xFFFF9F1C, 0xFFE71D36, 0xFF2B0B3A}},
    {"lava", {0xFFFFF1D0, 0xFFFF9A3C, 0xFFC1272D, 0xFF2A0A12}},
    {"candy", {0xFFFFF1F8, 0xFFFFA6D5, 0xFFB84DA0, 0xFF3B1D5A}},
    {"mint", {0xFFE8FFF5, 0xFF8FE3B8, 0xFF2E8B6B, 0xFF0B3B2E}},
    {"grape", {0xFFF3E8FF, 0xFFC39BF0, 0xFF7B4FC9, 0xFF2B1B5C}},
    {"forest", {0xFFDDEFB5, 0xFF8DB36A, 0xFF3E6B3A, 0xFF14261A}},
    {"blue-lcd", {0xFFD0E8FF, 0xFF80B0E8, 0xFF3A5FAA, 0xFF0A1A3A}},
    {"red-led", {0xFFFF0000, 0xFFA00000, 0xFF500000, 0xFF000000}},
    {"neon", {0xFFF0FFF0, 0xFF39FF14, 0xFFFF00FF, 0xFF140028}},
    {"cga", {0xFFFFFFFF, 0xFF55FFFF, 0xFFFF55FF, 0xFF000000}},
    {"sgb-1a", {0xFFF8E8C8, 0xFFD89048, 0xFFA82820, 0xFF301850}},
    {"gbc-brown", {0xFFFFFFFF, 0xFFFFAD63, 0xFF843100, 0xFF000000}},
    {"gbc-red", {0xFFFFFFFF, 0xFFFF8484, 0xFF943A3A, 0xFF000000}},
    {"gbc-blue", {0xFFFFFFFF, 0xFF63A5FF, 0xFF0000FF, 0xFF000000}},
    {"gbc-green", {0xFFFFFFFF, 0xFF52FF00, 0xFFFF4200, 0xFF000000}},
    {"gbc-yellow", {0xFFFFFFFF, 0xFFFFFF00, 0xFF7B4A00, 0xFF000000}},
    {"gbc-pastel", {0xFFFFFFFF, 0xFFFFFF00, 0xFFFF0000, 0xFF000000}},
    {"gbc-teal", {0xFFFFFFFF, 0xFF7BFF31, 0xFF0063C5, 0xFF000000}},
    {"ice", {0xFFF0FBFF, 0xFFA8D8F0, 0xFF4A7FB5, 0xFF10243C}},
    {"rose", {0xFFFFF0F3, 0xFFF4A6B8, 0xFFB04A6A, 0xFF3A1020}},
    {"paper", {0xFFF5F1E8, 0xFFB5AEA0, 0xFF6B6558, 0xFF1E1B16}},
    {"hacker", {0xFFC8FFC8, 0xFF3CDC3C, 0xFF0F7A0F, 0xFF001A00}},
    {"coffee", {0xFFF3E5D0, 0xFFBC8F5E, 0xFF6B4423, 0xFF241508}},
};


static int find_preset(const char *n) {
    for (size_t i = 0; i < sizeof PRESETS / sizeof *PRESETS; i++)
        if (!strcasecmp(n, PRESETS[i].name)) return (int)i;
    return -1;
}

static const char *FNAMES[GB_FILTER_COUNT] = {"nearest", "scale2x", "scale3x", "scale4x", "eagle2x", "bilinear", "sharp"};
static int parse_filter(const char *s, int def) {
    for (int i = 0; i < GB_FILTER_COUNT; i++) if (!strcasecmp(s, FNAMES[i])) return i;
    if (!strcasecmp(s, "hq2x")) { fprintf(stderr, "config.ini: hq2x is not available yet, использую scale2x\n"); return GB_FILTER_SCALE2X; }
    fprintf(stderr, "config.ini: unknown filter '%s'\n", s);
    return def;
}

void gb_config_load(const char *dir) {
    char path[1100];
    snprintf(path, sizeof path, "%s/config.ini", dir);
    FILE *f = fopen(path, "r");
    if (!f) {
        f = fopen(path, "w");
        if (f) { fputs(DEFAULT_INI, f); fclose(f); }
        f = fopen(path, "r");
    }
    if (f) { parse(f); fclose(f); }

    gb_cfg.win_scale = geti("Video", "WindowScale", 4);
    if (gb_cfg.win_scale < 1) gb_cfg.win_scale = 1;
    gb_cfg.filter = parse_filter(get("Video", "Filter", "nearest"), GB_FILTER_NEAREST);
    const char *sf = get("Video", "SpriteFilter", "same");
    gb_cfg.sprite_filter = (!strcasecmp(sf, "same") || !*sf) ? -1 : parse_filter(sf, -1);
    const char *ef = get("Video", "Effect", "none");
    gb_cfg.effect = !strcasecmp(ef, "scanlines") ? GB_EFFECT_SCANLINES : !strcasecmp(ef, "lcdgrid") ? GB_EFFECT_LCDGRID : GB_EFFECT_NONE;
    gb_cfg.fullscreen = geti("Video", "Fullscreen", 0);
    gb_cfg.borderless = geti("Video", "Borderless", 0);
    snprintf(gb_cfg.aspect, sizeof gb_cfg.aspect, "%.15s", get("Video", "Aspect", geti("Video", "IntegerScale", 1) ? "integer" : "fit"));
    gb_cfg.sprite_limit = geti("Video", "SpriteLimit", 0);
    gb_cfg.speed = geti("Emulation", "Speed", 100);
    if (gb_cfg.speed < 0) gb_cfg.speed = 100; else if (gb_cfg.speed > 0 && gb_cfg.speed < 10) gb_cfg.speed = 10; /* 0 = unlimited */
    gb_cfg.ff_speed = geti("Emulation", "FastForwardSpeed", 0);
    gb_cfg.frameskip_auto = !strcasecmp(get("Emulation", "FrameSkip", "auto"), "auto");
    gb_cfg.color_correct = geti("Emulation", "ColorCorrection", 1);

    const char *pre = get("Palette", "Preset", "dmg");
    uint32_t base[4];
    memcpy(base, PRESETS[0].c, sizeof base);
    if (!strcasecmp(pre, "custom")) {
        for (int i = 0; i < 4; i++) { char k[8]; snprintf(k, sizeof k, "Color%d", i); base[i] = getcol(k, PRESETS[0].c[i]); }
    } else {
        int p = find_preset(pre);
        if (p >= 0) memcpy(base, PRESETS[p].c, sizeof base);
        else fprintf(stderr, "config.ini: unknown palette '%s', using dmg\n", pre);
    }
    memcpy(gb_pal, base, sizeof base);
    for (int o = 0; o < 2; o++) {
        char k[16]; snprintf(k, sizeof k, "Obj%dPreset", o);
        const char *op = get("Palette", k, "");
        int p = *op ? find_preset(op) : -1;
        memcpy(gb_pal_obj[o], p >= 0 ? PRESETS[p].c : base, sizeof base);
    }
    gb_cfg.audio_on = geti("Audio", "Enabled", 1);
    gb_cfg.volume = geti("Audio", "Volume", 60);
    gb_cfg.sample_rate = geti("Audio", "SampleRate", 48000);
    for (int i = 0; i < 4; i++) { char k[16]; snprintf(k, sizeof k, "Channel%d", i + 1); gb_cfg.chan[i] = geti("Audio", k, 1); }
    static const char *kn[GB_ACT_COUNT] = {"Right", "Left", "Up", "Down", "A", "B", "Select", "Start", "Exit", "FastForward", "Fullscreen"};
    static const char *kd[GB_ACT_COUNT] = {"Right, Pad:DPadRight, Pad:StickRight", "Left, Pad:DPadLeft, Pad:StickLeft",
        "Up, Pad:DPadUp, Pad:StickUp", "Down, Pad:DPadDown, Pad:StickDown", "X, Pad:East", "Z, Pad:South",
        "Backspace, Pad:Back", "Return, Pad:Start", "Escape", "Tab, Pad:RightShoulder", "F11"};
    for (int i = 0; i < GB_ACT_COUNT; i++) snprintf(gb_cfg.binds[i], sizeof gb_cfg.binds[i], "%.159s", get("Input", kn[i], kd[i]));
}

int gb_bind_split(const char *s, char out[][32], int max) {
    int n = 0;
    while (*s && n < max) {
        while (*s == ' ' || *s == ',') s++;
        int k = 0;
        while (*s && *s != ',' && k < 31) out[n][k++] = *s++;
        while (k && out[n][k - 1] == ' ') k--;
        out[n][k] = 0;
        if (k) n++;
        while (*s && *s != ',') s++;
    }
    return n;
}

/* ================= Scaling ================= */
static uint32_t tmpA[GB_BUF_PIXELS], tmpB[GB_BUF_PIXELS], tmpC[GB_BUF_PIXELS];

static int filter_factor(int f) {
    switch (f) {
    case GB_FILTER_SCALE2X: case GB_FILTER_EAGLE2X: return 2;
    case GB_FILTER_SCALE3X: return 3;
    case GB_FILTER_SCALE4X: case GB_FILTER_SHARP: return 4;
    default: return 1;
    }
}
int gb_filter_linear(int f) { return f == GB_FILTER_BILINEAR || f == GB_FILTER_SHARP; }

#define PXC(s, w, h, x, y) s[(((y) < 0 ? 0 : (y) >= (h) ? (h) - 1 : (y)) * (w)) + ((x) < 0 ? 0 : (x) >= (w) ? (w) - 1 : (x))]

static void scale2x_buf(const uint32_t *s, int w, int h, uint32_t *d) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t B = PXC(s, w, h, x, y - 1), D = PXC(s, w, h, x - 1, y), E = s[y * w + x];
            uint32_t F = PXC(s, w, h, x + 1, y), H = PXC(s, w, h, x, y + 1);
            uint32_t o0 = E, o1 = E, o2 = E, o3 = E;
            if (E && B != H && D != F) {
                o0 = D == B ? D : E; o1 = B == F ? F : E; o2 = D == H ? D : E; o3 = H == F ? F : E;
            }
            uint32_t *p = d + (y * 2) * (w * 2) + x * 2;
            p[0] = o0; p[1] = o1; p[w * 2] = o2; p[w * 2 + 1] = o3;
        }
}
static void scale3x_buf(const uint32_t *s, int w, int h, uint32_t *d) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t A = PXC(s, w, h, x - 1, y - 1), B = PXC(s, w, h, x, y - 1), C = PXC(s, w, h, x + 1, y - 1);
            uint32_t D = PXC(s, w, h, x - 1, y), E = s[y * w + x], F = PXC(s, w, h, x + 1, y);
            uint32_t G = PXC(s, w, h, x - 1, y + 1), H = PXC(s, w, h, x, y + 1), I = PXC(s, w, h, x + 1, y + 1);
            uint32_t o[9];
            for (int i = 0; i < 9; i++) o[i] = E;
            if (E && B != H && D != F) {
                o[0] = D == B ? D : E;
                o[1] = ((D == B && E != C) || (B == F && E != A)) ? B : E;
                o[2] = B == F ? F : E;
                o[3] = ((D == B && E != G) || (D == H && E != A)) ? D : E;
                o[5] = ((B == F && E != I) || (H == F && E != C)) ? F : E;
                o[6] = D == H ? D : E;
                o[7] = ((D == H && E != I) || (H == F && E != G)) ? H : E;
                o[8] = H == F ? F : E;
            }
            for (int j = 0; j < 3; j++) for (int i = 0; i < 3; i++) d[(y * 3 + j) * (w * 3) + x * 3 + i] = o[j * 3 + i];
        }
}
static void eagle2x_buf(const uint32_t *s, int w, int h, uint32_t *d) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t A = PXC(s, w, h, x - 1, y - 1), B = PXC(s, w, h, x, y - 1), C = PXC(s, w, h, x + 1, y - 1);
            uint32_t D = PXC(s, w, h, x - 1, y), E = s[y * w + x], F = PXC(s, w, h, x + 1, y);
            uint32_t G = PXC(s, w, h, x - 1, y + 1), H = PXC(s, w, h, x, y + 1), I = PXC(s, w, h, x + 1, y + 1);
            uint32_t o0 = E, o1 = E, o2 = E, o3 = E;
            if (E) {
                if (A == B && B == D) o0 = A;
                if (B == C && C == F) o1 = C;
                if (D == G && G == H) o2 = G;
                if (F == H && H == I) o3 = I;
            }
            uint32_t *p = d + (y * 2) * (w * 2) + x * 2;
            p[0] = o0; p[1] = o1; p[w * 2] = o2; p[w * 2 + 1] = o3;
        }
}
static void replicate(const uint32_t *s, int w, int h, int k, uint32_t *d) {
    for (int y = 0; y < h * k; y++)
        for (int x = 0; x < w * k; x++) d[y * w * k + x] = s[(y / k) * w + x / k];
}

/* Scale a 160x144 layer with the selected filter and return the scale factor. */
static int scale_layer(const uint32_t *src, int f, uint32_t *dst) {
    switch (f) {
    case GB_FILTER_SCALE2X: scale2x_buf(src, 160, 144, dst); return 2;
    case GB_FILTER_EAGLE2X: eagle2x_buf(src, 160, 144, dst); return 2;
    case GB_FILTER_SCALE3X: scale3x_buf(src, 160, 144, dst); return 3;
    case GB_FILTER_SCALE4X: scale2x_buf(src, 160, 144, tmpC); scale2x_buf(tmpC, 320, 288, dst); return 4;
    case GB_FILTER_SHARP: replicate(src, 160, 144, 4, dst); return 4;
    default: memcpy(dst, src, 160 * 144 * 4); return 1;
    }
}

static void darken(uint32_t *p, int pct) {
    uint32_t c = *p;
    uint32_t r = ((c >> 16) & 255) * (100 - pct) / 100, g = ((c >> 8) & 255) * (100 - pct) / 100, b = (c & 255) * (100 - pct) / 100;
    *p = 0xFF000000u | (r << 16) | (g << 8) | b;
}

int gb_present_factor(void) {
    int fb = filter_factor(gb_cfg.filter);
    int fs = gb_cfg.sprite_filter >= 0 ? filter_factor(gb_cfg.sprite_filter) : fb;
    int F = fb > fs ? fb : fs;
    if (gb_cfg.sprite_filter >= 0 && fb != 1 && fs != 1 && fb != fs) F = fb;
    if (gb_cfg.effect != GB_EFFECT_NONE && F < 2) F = 3;
    return F;
}

int gb_compose(uint32_t *dst) {
    int F = gb_present_factor();
    int k;
    int fb = filter_factor(gb_cfg.filter);
    int sf = gb_cfg.sprite_filter;
    int fs = sf >= 0 ? filter_factor(sf) : fb;
    if (sf < 0 || sf == gb_cfg.filter || (fb != 1 && fs != 1 && fb != fs)) {
        k = scale_layer(&gb_fb[0][0], gb_cfg.filter, tmpA);
        if (k < F) { replicate(tmpA, 160 * k, 144 * k, F / k, dst); k = F; } else memcpy(dst, tmpA, (size_t)160 * 144 * k * k * 4);
    } else {
        int kb = scale_layer(&gb_bg[0][0], gb_cfg.filter, tmpA);
        int ks = scale_layer(&gb_spr[0][0], sf, tmpB);
        const uint32_t *a = tmpA, *b = tmpB;
        if (kb < F) { replicate(tmpA, 160 * kb, 144 * kb, F / kb, tmpC); a = tmpC; }
        if (ks < F) { static uint32_t t2[GB_BUF_PIXELS]; replicate(tmpB, 160 * ks, 144 * ks, F / ks, t2); b = t2; }
        for (int i = 0; i < 160 * 144 * F * F; i++) dst[i] = b[i] ? b[i] : a[i];
        k = F;
    }
    if (gb_cfg.effect != GB_EFFECT_NONE && k >= 2) {
        int W = 160 * k;
        for (int y = 0; y < 144 * k; y++)
            for (int x = 0; x < W; x++) {
                int sy = y % k == k - 1, sx = x % k == k - 1;
                if (gb_cfg.effect == GB_EFFECT_SCANLINES) { if (sy) darken(&dst[y * W + x], 40); }
                else if (sx || sy) darken(&dst[y * W + x], 22);
            }
    }
    return k;
}
