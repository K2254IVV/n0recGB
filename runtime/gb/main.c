/* N0Rec / GB: entry point and platform layer. SDL3 provides window, input, audio, and 59.73 Hz pacing; headless mode is for tests. */
#include "gb_rt.h"
#include "config.h"
#include <string.h>

void gb_set_keys(uint8_t dir, uint8_t btn);
extern uint32_t gb_rom_crc32(void);

int gb_max_frames = 0;
const char *gb_ppm_path = NULL;
static const char *wav_path = NULL;
static int frames = 0;

#ifdef N0REC_EMBED_ROM
extern const uint8_t GEN_ROM_DATA[];
extern const size_t GEN_ROM_SIZE;
#endif

static uint32_t fb_hash(void) {
    uint32_t h = 2166136261u;
    const uint8_t *p = (const uint8_t *)gb_fb;
    for (size_t i = 0; i < sizeof gb_fb; i++) { h ^= p[i]; h *= 16777619u; }
    return h;
}

/* ---- Audio buffering (shared) ---- */
static int16_t *abuf;
static size_t acount, acap;
static void audio_push(int16_t l, int16_t r) {
    if (acount + 2 > acap) { acap = acap ? acap * 2 : 65536; abuf = realloc(abuf, acap * sizeof(int16_t)); }
    abuf[acount++] = l;
    abuf[acount++] = r;
}

#ifdef N0REC_HEADLESS
/* --press F:KEYS (KEYS: S=Start s=Select A B R L U D); the button is held for 4 frames. */
static struct { int frame; uint8_t dir, btn; } presses[64];
static int npress;
static void add_press(const char *a) {
    int f = atoi(a);
    const char *k = strchr(a, ':');
    if (!k || npress >= 64) return;
    uint8_t d = 0, b = 0;
    for (k++; *k; k++) {
        switch (*k) { case 'R': d |= 1; break; case 'L': d |= 2; break; case 'U': d |= 4; break; case 'D': d |= 8; break;
                      case 'A': b |= 1; break; case 'B': b |= 2; break; case 's': b |= 4; break; case 'S': b |= 8; break; }
    }
    presses[npress].frame = f; presses[npress].dir = d; presses[npress].btn = b; npress++;
}
static void write_wav(const char *p) {
    FILE *f = fopen(p, "wb");
    if (!f) return;
    uint32_t rate = (uint32_t)gb_cfg.sample_rate, bytes = (uint32_t)(acount * 2), v;
    uint16_t s;
    fwrite("RIFF", 1, 4, f); v = 36 + bytes; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); s = 1; fwrite(&s, 2, 1, f); s = 2; fwrite(&s, 2, 1, f);
    fwrite(&rate, 4, 1, f); v = rate * 4; fwrite(&v, 4, 1, f); s = 4; fwrite(&s, 2, 1, f); s = 16; fwrite(&s, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f); fwrite(abuf, 2, acount, f);
    fclose(f);
}

void gb_platform_frame(void) {
    frames++;
    {
        uint8_t d = 0, b = 0;
        for (int i = 0; i < npress; i++)
            if (frames >= presses[i].frame && frames < presses[i].frame + 4) { d |= presses[i].dir; b |= presses[i].btn; }
        gb_set_keys(d, b);
    }
    if (gb_max_frames && frames >= gb_max_frames) {
        if (gb_ppm_path) {
            FILE *f = fopen(gb_ppm_path, "wb");
            if (f) {
                static uint32_t big[GB_BUF_PIXELS];
                int k = gb_compose(big);
                fprintf(f, "P6\n%d %d\n255\n", 160 * k, 144 * k);
                for (int y = 0; y < 144 * k; y++)
                    for (int x = 0; x < 160 * k; x++) {
                        uint32_t c = big[y * 160 * k + x];
                        fputc((c >> 16) & 255, f); fputc((c >> 8) & 255, f); fputc(c & 255, f);
                    }
                fclose(f);
            }
        }
        fprintf(stderr, "\n[headless] frames=%d fbhash=%08x\n", frames, fb_hash());
        gb_shutdown(0);
    }
}
static void platform_init(void) { apu_sink = audio_push; }
void gb_platform_quit(void) { if (wav_path) write_wav(wav_path); }
#else
#include <SDL3/SDL.h>
#include <math.h>
static SDL_Window *win;
static SDL_Renderer *ren;
static SDL_Texture *tex;
static SDL_AudioStream *astream;
static uint64_t next_ns;
static uint8_t kdir, kbtn;
static uint32_t big[GB_BUF_PIXELS];
static int logical_w = 160, stretch_mode, is_fs;

/* ---- Bindings: up to 8 tokens per action (keyboard key or Pad:*) ---- */
#define MAXTOK 8
enum { PT_NONE, PT_BUTTON, PT_STICK, PT_TRIGGER };
typedef struct { SDL_Scancode sc; int ptype, pid; } Tok;
static Tok toks[GB_ACT_COUNT][MAXTOK];
static int ntoks[GB_ACT_COUNT];
static uint8_t act_prev[GB_ACT_COUNT];
static SDL_Gamepad *pads[8];

static const struct { const char *name; int type, id; } pad_names[] = {
    {"South", PT_BUTTON, SDL_GAMEPAD_BUTTON_SOUTH}, {"East", PT_BUTTON, SDL_GAMEPAD_BUTTON_EAST},
    {"West", PT_BUTTON, SDL_GAMEPAD_BUTTON_WEST}, {"North", PT_BUTTON, SDL_GAMEPAD_BUTTON_NORTH},
    {"Back", PT_BUTTON, SDL_GAMEPAD_BUTTON_BACK}, {"Start", PT_BUTTON, SDL_GAMEPAD_BUTTON_START},
    {"LeftShoulder", PT_BUTTON, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER}, {"RightShoulder", PT_BUTTON, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
    {"LeftStick", PT_BUTTON, SDL_GAMEPAD_BUTTON_LEFT_STICK}, {"RightStick", PT_BUTTON, SDL_GAMEPAD_BUTTON_RIGHT_STICK},
    {"DPadUp", PT_BUTTON, SDL_GAMEPAD_BUTTON_DPAD_UP}, {"DPadDown", PT_BUTTON, SDL_GAMEPAD_BUTTON_DPAD_DOWN},
    {"DPadLeft", PT_BUTTON, SDL_GAMEPAD_BUTTON_DPAD_LEFT}, {"DPadRight", PT_BUTTON, SDL_GAMEPAD_BUTTON_DPAD_RIGHT},
    {"StickUp", PT_STICK, 0}, {"StickDown", PT_STICK, 1}, {"StickLeft", PT_STICK, 2}, {"StickRight", PT_STICK, 3},
    {"LeftTrigger", PT_TRIGGER, SDL_GAMEPAD_AXIS_LEFT_TRIGGER}, {"RightTrigger", PT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER},
};

static void parse_binds(void) {
    for (int a = 0; a < GB_ACT_COUNT; a++) {
        char parts[MAXTOK][32];
        int n = gb_bind_split(gb_cfg.binds[a], parts, MAXTOK);
        ntoks[a] = 0;
        for (int i = 0; i < n; i++) {
            Tok t = {SDL_SCANCODE_UNKNOWN, PT_NONE, 0};
            if (!strncmp(parts[i], "Pad:", 4)) {
                for (size_t k = 0; k < sizeof pad_names / sizeof *pad_names; k++)
                    if (!strcmp(parts[i] + 4, pad_names[k].name)) { t.ptype = pad_names[k].type; t.pid = pad_names[k].id; }
                if (t.ptype == PT_NONE) { fprintf(stderr, "config.ini: unknown gamepad button '%s'\n", parts[i]); continue; }
            } else {
                t.sc = SDL_GetScancodeFromName(parts[i]);
                if (t.sc == SDL_SCANCODE_UNKNOWN) { fprintf(stderr, "config.ini: unknown keyboard key '%s'\n", parts[i]); continue; }
            }
            toks[a][ntoks[a]++] = t;
        }
    }
}

static int pad_pressed(const Tok *t) {
    for (int i = 0; i < 8; i++) {
        SDL_Gamepad *p = pads[i];
        if (!p) continue;
        if (t->ptype == PT_BUTTON) { if (SDL_GetGamepadButton(p, (SDL_GamepadButton)t->pid)) return 1; }
        else if (t->ptype == PT_TRIGGER) { if (SDL_GetGamepadAxis(p, (SDL_GamepadAxis)t->pid) > 16000) return 1; }
        else if (t->ptype == PT_STICK) {
            int x = SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFTY);
            const int th = 12000;
            if ((t->pid == 0 && y < -th) || (t->pid == 1 && y > th) || (t->pid == 2 && x < -th) || (t->pid == 3 && x > th)) return 1;
        }
    }
    return 0;
}

static int action_down(int a) {
    const bool *ks = SDL_GetKeyboardState(NULL);
    for (int i = 0; i < ntoks[a]; i++) {
        const Tok *t = &toks[a][i];
        if (t->ptype == PT_NONE) { if (ks[t->sc]) return 1; }
        else if (pad_pressed(t)) return 1;
    }
    return 0;
}

static void set_fullscreen(int on) {
    is_fs = on;
    SDL_SetWindowFullscreen(win, on != 0); /* Default mode is borderless fullscreen on the desktop, without changing display resolution. */
    if (on) SDL_HideCursor(); else SDL_ShowCursor();
}

static void apply_aspect(void) {
    const char *a = gb_cfg.aspect;
    stretch_mode = 0; logical_w = 160;
    if (!strcmp(a, "integer")) SDL_SetRenderLogicalPresentation(ren, 160, 144, SDL_LOGICAL_PRESENTATION_INTEGER_SCALE);
    else if (!strcmp(a, "stretch")) { SDL_SetRenderLogicalPresentation(ren, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED); stretch_mode = 1; }
    else {
        int w = 0, h = 0;
        if (sscanf(a, "%d:%d", &w, &h) == 2 && w > 0 && h > 0) {
            logical_w = (int)lround(144.0 * w / h);
            if (logical_w < 160) logical_w = 160;
        }
        SDL_SetRenderLogicalPresentation(ren, logical_w, 144, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    }
}

/* ---- Pacing ---- */
static int cur_ff, skip_streak;
static uint64_t last_present;

static uint64_t frame_ns(void) {
    int sp = cur_ff ? gb_cfg.ff_speed : gb_cfg.speed;
    if (sp <= 0) return 0; /* Unlimited speed. */
    return (uint64_t)16742706 * 100 / (uint64_t)sp;
}

void gb_platform_frame(void) {
    frames++;
    int was_skipped = gb_skip_render;
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_EVENT_QUIT) gb_shutdown(0);
        else if (e.type == SDL_EVENT_GAMEPAD_ADDED) {
            for (int i = 0; i < 8; i++) if (!pads[i]) { pads[i] = SDL_OpenGamepad(e.gdevice.which); break; }
        } else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) {
            for (int i = 0; i < 8; i++)
                if (pads[i] && SDL_GetGamepadID(pads[i]) == e.gdevice.which) { SDL_CloseGamepad(pads[i]); pads[i] = NULL; }
        } else if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_RETURN && (e.key.mod & SDL_KMOD_ALT)) {
            set_fullscreen(!is_fs); /* Alt+Enter is always available. */
        }
    }
    uint8_t act[GB_ACT_COUNT];
    for (int a = 0; a < GB_ACT_COUNT; a++) act[a] = (uint8_t)action_down(a);
    kdir = (uint8_t)(act[GB_ACT_RIGHT] | act[GB_ACT_LEFT] << 1 | act[GB_ACT_UP] << 2 | act[GB_ACT_DOWN] << 3);
    kbtn = (uint8_t)(act[GB_ACT_A] | act[GB_ACT_B] << 1 | act[GB_ACT_SELECT] << 2 | act[GB_ACT_START] << 3);
    /* Games do not expect impossible Left+Right or Up+Down combinations; cancel both directions. */
    if ((kdir & 3) == 3) kdir &= ~3;
    if ((kdir & 12) == 12) kdir &= ~12;
    gb_set_keys(kdir, kbtn);
    if (act[GB_ACT_EXIT]) gb_shutdown(0);
    if (act[GB_ACT_FULLSCREEN] && !act_prev[GB_ACT_FULLSCREEN]) set_fullscreen(!is_fs);
    memcpy(act_prev, act, sizeof act);
    cur_ff = act[GB_ACT_FF];

    uint64_t fns = frame_ns();
    uint64_t now = SDL_GetTicksNS();
    int unlimited = fns == 0;

    /* Decide whether to present this frame. Skipped frames are not rendered; unlimited mode presents every eighth frame to avoid slowing emulation. */
    int present = !was_skipped;
    if (present && unlimited && now - last_present < 8000000) present = 0;
    if (present) {
        int f = gb_compose(big);
        SDL_UpdateTexture(tex, NULL, big, 160 * f * 4);
        SDL_RenderClear(ren);
        if (logical_w != 160 && !stretch_mode) { SDL_FRect d = {0, 0, (float)logical_w, 144}; SDL_RenderTexture(ren, tex, NULL, &d); }
        else SDL_RenderTexture(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);
        last_present = now;
    }
    if (astream) {
        if (gb_cfg.speed == 100 && !cur_ff) {
            /* Drop an oversized queue after desynchronization; a brief click is preferable to growing latency. */
            if (SDL_GetAudioStreamQueued(astream) > gb_cfg.sample_rate * 4 / 5) SDL_ClearAudioStream(astream);
            SDL_PutAudioStreamData(astream, abuf, (int)(acount * sizeof(int16_t)));
        } else if (SDL_GetAudioStreamQueued(astream) > 0) SDL_ClearAudioStream(astream);
    }
    acount = 0;

    if (!unlimited) {
        next_ns += fns;
        now = SDL_GetTicksNS();
        if (next_ns > now) {
            /* Sleep coarsely, then busy-wait for the final ~2 ms because SDL_Delay is imprecise on Windows. */
            if (next_ns - now > 2000000) SDL_DelayNS(next_ns - now - 2000000);
            while (SDL_GetTicksNS() < next_ns) { }
            skip_streak = 0;
        } else if (now - next_ns > 100000000) { next_ns = now; skip_streak = 0; }
        /* If behind schedule, skip the next frame (up to 4 consecutive frames). */
        gb_skip_render = gb_cfg.frameskip_auto && now > next_ns + fns && skip_streak < 4;
        if (gb_skip_render) skip_streak++; else skip_streak = 0;
    } else {
        next_ns = SDL_GetTicksNS();
        gb_skip_render = (frames & 7) != 0; /* In unlimited mode, render one frame out of eight. */
    }
    if (gb_max_frames && frames >= gb_max_frames) gb_shutdown(0);
}

static void platform_init(void) {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); exit(1); }
    parse_binds();
    int ws = gb_cfg.win_scale;
    int lw = 160;
    {
        int w = 0, h = 0;
        if (sscanf(gb_cfg.aspect, "%d:%d", &w, &h) == 2 && w > 0 && h > 0) lw = (int)lround(144.0 * w / h) < 160 ? 160 : (int)lround(144.0 * w / h);
    }
    SDL_WindowFlags wf = SDL_WINDOW_RESIZABLE | (gb_cfg.borderless ? SDL_WINDOW_BORDERLESS : 0);
    win = SDL_CreateWindow(GEN_ROM_TITLE, lw * ws, 144 * ws, wf);
    if (!win) { fprintf(stderr, "window: %s\n", SDL_GetError()); exit(1); }
    ren = SDL_CreateRenderer(win, NULL);
    SDL_SetRenderVSync(ren, 0); /* Pace frames manually; 60 Hz vsync would stutter against the 59.73 Hz Game Boy rate. */
    apply_aspect();
    int f = gb_present_factor();
    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, 160 * f, 144 * f);
    SDL_SetTextureScaleMode(tex, gb_filter_linear(gb_cfg.filter) ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
    if (gb_cfg.fullscreen) set_fullscreen(1);
    if (gb_cfg.audio_on) {
        SDL_AudioSpec spec = {SDL_AUDIO_S16, 2, gb_cfg.sample_rate};
        astream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
        if (astream) { apu_sink = audio_push; SDL_ResumeAudioStreamDevice(astream); }
        else fprintf(stderr, "audio disabled: %s\n", SDL_GetError());
    }
    next_ns = SDL_GetTicksNS();
}
void gb_platform_quit(void) { for (int i = 0; i < 8; i++) if (pads[i]) SDL_CloseGamepad(pads[i]); SDL_Quit(); }
#endif

int main(int argc, char **argv) {
    const char *rom = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--frames") && i + 1 < argc) gb_max_frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--ppm") && i + 1 < argc) gb_ppm_path = argv[++i];
        else if (!strcmp(argv[i], "--wav") && i + 1 < argc) wav_path = argv[++i];
#ifdef N0REC_HEADLESS
        else if (!strcmp(argv[i], "--press") && i + 1 < argc) add_press(argv[++i]);
#endif
        else rom = argv[i];
    }
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", argv[0]);
    char *sl = strrchr(dir, '/');
    char *bs = strrchr(dir, '\\');
    if (bs && (!sl || bs > sl)) sl = bs;
    if (sl) *sl = 0; else strcpy(dir, ".");
    gb_config_load(dir);
#ifdef N0REC_EMBED_ROM
    {
        char sp[1100];
        snprintf(sp, sizeof sp, "%s/game.sav", dir);
        if (!gb_load_rom_mem(GEN_ROM_DATA, GEN_ROM_SIZE, sp)) return 1;
        (void)rom;
    }
#else
    if (!rom) { fprintf(stderr, "usage: %s [--frames N] [--ppm out.ppm] [--wav out.wav] game.gb\n", argv[0]); return 1; }
    if (!gb_load_rom(rom)) return 1;
    if (gb_rom_crc32() != GEN_ROM_CRC32)
        fprintf(stderr, "WARNING: ROM CRC32 (%08X) does not match the ROM used for recompilation (%08X)\n", gb_rom_crc32(), GEN_ROM_CRC32);
#endif
    gb_reset();
    platform_init();
    gb_run();
    return 0;
}
