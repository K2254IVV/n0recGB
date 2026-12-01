#include "nes.h"

#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        return 1; \
    } \
} while (0)

static unsigned trace_count;

static void trace_instruction(uint16_t pc, uint64_t cycles, void *user_data) {
    (void)pc;
    (void)cycles;
    (void)user_data;
    ++trace_count;
}

int main(int argc, char **argv) {
    Nes *nes;
    char error[256] = {0};

    CHECK(argc == 2);
    nes = nes_create();
    CHECK(nes != NULL);
    CHECK(nes_load_ines(nes, argv[1], error, sizeof(error)));
    nes_set_trace_callback(nes, trace_instruction, NULL);
    CHECK(nes_run_frame(nes));
    CHECK(nes_run_frame(nes));
    CHECK(nes_frame_count(nes) == 2);
    CHECK(trace_count > 0);
    CHECK(nes_framebuffer(nes) != NULL);

    printf("NES runtime smoke test passed: frames=%llu trace_events=%u framebuffer_crc32=%08X\n",
           (unsigned long long)nes_frame_count(nes), trace_count,
           nes_frame_crc32(nes));
    nes_destroy(nes);
    return 0;
}
