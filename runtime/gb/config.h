/* N0Rec configuration file, stored beside the executable when possible. */
#pragma once
#include <stdint.h>

enum { GB_FILTER_NEAREST = 0, GB_FILTER_SCALE2X, GB_FILTER_SCALE3X, GB_FILTER_SCALE4X,
       GB_FILTER_EAGLE2X, GB_FILTER_BILINEAR, GB_FILTER_SHARP, GB_FILTER_COUNT };
enum { GB_EFFECT_NONE = 0, GB_EFFECT_SCANLINES, GB_EFFECT_LCDGRID };
enum { GB_ACT_RIGHT, GB_ACT_LEFT, GB_ACT_UP, GB_ACT_DOWN, GB_ACT_A, GB_ACT_B, GB_ACT_SELECT, GB_ACT_START,
       GB_ACT_EXIT, GB_ACT_FF, GB_ACT_FULLSCREEN, GB_ACT_COUNT };

typedef struct {
    int win_scale;       /* [Video] WindowScale */
    int filter;          /* [Video] Filter for the background or full frame. */
    int sprite_filter;   /* [Video] SpriteFilter: -1 follows Filter; otherwise it applies to sprites only. */
    int effect;          /* [Video] Effect */
    int fullscreen, borderless;
    char aspect[16];     /* [Video] Aspect: integer | fit | stretch | W:H (for example, 16:9). */
    int sprite_limit;    /* [Video] SpriteLimit: 0 disables the limit (original hardware allows 10 sprites per scanline). */
    int speed;           /* [Emulation] Speed percentage (100 is normal speed). */
    int ff_speed;        /* [Emulation] FastForwardSpeed percentage (0 is unlimited). */
    int frameskip_auto;  /* [Emulation] FrameSkip=auto skips drawing when the renderer falls behind. */
    int color_correct;   /* [Emulation] ColorCorrection (GBC) */
    int audio_on, volume, sample_rate, chan[4]; /* [Audio] */
    char binds[11][160]; /* [Input] actions: Right Left Up Down A B Select Start Exit FastForward Fullscreen; comma-separated bindings. */
} GbConfig;

extern GbConfig gb_cfg;
extern uint32_t gb_pal[4];        /* DMG background/window colors in 0xAARRGGBB format, light to dark. */
extern uint32_t gb_pal_obj[2][4]; /* DMG sprite palettes OBP0 and OBP1. */

/* PPU layers (160x144, ARGB): final image, background/window, and sprites (0 is transparent). */
extern uint32_t gb_fb[144][160], gb_bg[144][160], gb_spr[144][160];

#define GB_MAX_FACTOR 4
#define GB_BUF_PIXELS (160 * GB_MAX_FACTOR * 144 * GB_MAX_FACTOR)

void gb_config_load(const char *dir);
/* Split a binding such as "X, Pad:East, Tab" into up to max tokens of 32 characters each; return the token count. */
int gb_bind_split(const char *s, char out[][32], int max);
int gb_filter_linear(int filter); /* Return nonzero when SDL should use linear texture interpolation. */
int gb_present_factor(void);      /* Return the scale factor of the composed frame relative to 160x144. */
/* Compose the final frame in dst using configured layer filters and effects; return the output scale factor. */
int gb_compose(uint32_t *dst);
