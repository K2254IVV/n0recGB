#ifndef N0REC_NES_H
#define N0REC_NES_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NES_WIDTH 256
#define NES_HEIGHT 240

typedef struct Nes Nes;
typedef void (*NesTraceCallback)(uint16_t pc, uint64_t cycles, void *user_data);
Nes *nes_create(void);
void nes_destroy(Nes *nes);
int nes_load_ines(Nes *nes, const char *path, char *error, size_t error_size);
int nes_reset(Nes *nes);
void nes_set_controller(Nes *nes, uint8_t buttons);
void nes_set_trace_callback(Nes *nes, NesTraceCallback callback, void *user_data);
int nes_run_frame(Nes *nes);
const uint32_t *nes_framebuffer(const Nes *nes);
uint64_t nes_frame_count(const Nes *nes);
uint32_t nes_frame_crc32(const Nes *nes);
uint16_t nes_pc(const Nes *nes);

#ifdef __cplusplus
}
#endif
#endif
