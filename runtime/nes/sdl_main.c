#include "nes.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

static uint8_t keyboard_controller(void) {
    const bool *k = SDL_GetKeyboardState(NULL);
    uint8_t b = 0;
    if (k[SDL_SCANCODE_Z]) b |= 1u << 0;
    if (k[SDL_SCANCODE_X]) b |= 1u << 1;
    if (k[SDL_SCANCODE_BACKSPACE]) b |= 1u << 2;
    if (k[SDL_SCANCODE_RETURN]) b |= 1u << 3;
    if (k[SDL_SCANCODE_UP]) b |= 1u << 4;
    if (k[SDL_SCANCODE_DOWN]) b |= 1u << 5;
    if (k[SDL_SCANCODE_LEFT]) b |= 1u << 6;
    if (k[SDL_SCANCODE_RIGHT]) b |= 1u << 7;
    return b;
}
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: n0rec-nes-sdl ROM.nes\n"); return 2; }
    Nes *nes = nes_create();
    if (!nes) return 2;
    char error[256] = {0};
    if (!nes_load_ines(nes, argv[1], error, sizeof error)) {
        fprintf(stderr, "NES: %s\n", error); nes_destroy(nes); return 1;
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); nes_destroy(nes); return 1;
    }
    SDL_Window *window = SDL_CreateWindow("N0Rec NESRuntime", 768, 720, SDL_WINDOW_RESIZABLE);
    SDL_Renderer *renderer = window ? SDL_CreateRenderer(window, NULL) : NULL;
    SDL_Texture *texture = renderer ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
        SDL_TEXTUREACCESS_STREAMING, NES_WIDTH, NES_HEIGHT) : NULL;
    if (!window || !renderer || !texture) {
        fprintf(stderr, "SDL3: %s\n", SDL_GetError());
        if (texture) SDL_DestroyTexture(texture);
        if (renderer) SDL_DestroyRenderer(renderer);
        if (window) SDL_DestroyWindow(window);
        SDL_Quit(); nes_destroy(nes); return 1;
    }
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
    int running = 1;
    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) if (e.type == SDL_EVENT_QUIT) running = 0;
        if (!running) break;
        nes_set_controller(nes, keyboard_controller());
        if (!nes_run_frame(nes)) {
            fprintf(stderr, "NES CPU stopped at unsupported opcode near PC=$%04X\n", nes_pc(nes));
            break;
        }
        SDL_UpdateTexture(texture, NULL, nes_framebuffer(nes), NES_WIDTH * (int)sizeof(uint32_t));
        SDL_RenderClear(renderer);
        SDL_RenderTexture(renderer, texture, NULL, NULL);
        SDL_RenderPresent(renderer);
        SDL_Delay(16);
    }
    SDL_DestroyTexture(texture); SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window);
    SDL_Quit(); nes_destroy(nes);
    return 0;
}
