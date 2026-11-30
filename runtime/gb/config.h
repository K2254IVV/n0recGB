/* N0Rec: config.ini рядом с exe (как Settings.ini у Sonic Mania). */
#pragma once
#include <stdint.h>

enum { GB_FILTER_NEAREST = 0, GB_FILTER_SCALE2X, GB_FILTER_SCALE3X, GB_FILTER_SCALE4X,
       GB_FILTER_EAGLE2X, GB_FILTER_BILINEAR, GB_FILTER_SHARP, GB_FILTER_COUNT };
enum { GB_EFFECT_NONE = 0, GB_EFFECT_SCANLINES, GB_EFFECT_LCDGRID };
enum { GB_ACT_RIGHT, GB_ACT_LEFT, GB_ACT_UP, GB_ACT_DOWN, GB_ACT_A, GB_ACT_B, GB_ACT_SELECT, GB_ACT_START,
       GB_ACT_EXIT, GB_ACT_FF, GB_ACT_FULLSCREEN, GB_ACT_COUNT };

typedef struct {
    int win_scale;       /* [Video] WindowScale */
    int filter;          /* [Video] Filter (фон/весь экран) */
    int sprite_filter;   /* [Video] SpriteFilter: -1 = как Filter, иначе фильтр только для спрайтов */
    int effect;          /* [Video] Effect */
    int fullscreen, borderless;
    char aspect[16];     /* [Video] Aspect: integer | fit | stretch | W:H (например 16:9 - широкий экран) */
    int sprite_limit;    /* [Video] SpriteLimit: 0 = без лимита (на железе 10 на строку) */
    int speed;           /* [Emulation] Speed, % (100 = норма) */
    int ff_speed;        /* [Emulation] FastForwardSpeed, % (0 = без ограничения) */
    int frameskip_auto;  /* [Emulation] FrameSkip=auto: пропускать отрисовку, если не успеваем */
    int color_correct;   /* [Emulation] ColorCorrection (GBC) */
    int audio_on, volume, sample_rate, chan[4]; /* [Audio] */
    char binds[11][160]; /* [Input]: Right Left Up Down A B Select Start Exit FastForward Fullscreen; несколько через запятую */
} GbConfig;

extern GbConfig gb_cfg;
extern uint32_t gb_pal[4];        /* DMG: фон/окно, 0xAARRGGBB, от светлого к тёмному */
extern uint32_t gb_pal_obj[2][4]; /* DMG: спрайты OBP0 / OBP1 */

/* слои PPU (160x144, ARGB): итог, фон+окно, спрайты (0 = прозрачно) */
extern uint32_t gb_fb[144][160], gb_bg[144][160], gb_spr[144][160];

#define GB_MAX_FACTOR 4
#define GB_BUF_PIXELS (160 * GB_MAX_FACTOR * 144 * GB_MAX_FACTOR)

void gb_config_load(const char *dir);
/* разбивает "X, Pad:East, Tab" на токены (до max штук по 32 символа), возвращает их число */
int gb_bind_split(const char *s, char out[][32], int max);
int gb_filter_linear(int filter); /* 1 = текстуру надо рисовать с линейной интерполяцией (SDL) */
int gb_present_factor(void);      /* во сколько раз буфер gb_compose больше 160x144 */
/* Собирает итоговый кадр по настройкам (фильтры по слоям + эффекты) в dst (GB_BUF_PIXELS). Возвращает множитель. */
int gb_compose(uint32_t *dst);
