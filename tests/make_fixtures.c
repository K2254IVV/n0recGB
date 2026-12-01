#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int write_bytes(const char *path, const uint8_t *data, size_t size) {
    FILE *file = fopen(path, "wb");
    if (!file) {
        fprintf(stderr, "cannot create fixture: %s\n", path);
        return 0;
    }
    int ok = fwrite(data, 1, size, file) == size;
    if (fclose(file) != 0) ok = 0;
    if (!ok) fprintf(stderr, "failed to write fixture: %s\n", path);
    return ok;
}

static int make_gb(const char *path) {
    uint8_t rom[0x8000] = {0};
    memcpy(rom + 0x134, "N0REC!", 6);
    rom[0x100] = 0xc3; rom[0x101] = 0x50; rom[0x102] = 0x01;
    rom[0x150] = 0x18; rom[0x151] = 0xfe;
    rom[0x147] = 0;
    rom[0x148] = 0;
    rom[0x149] = 0;

    uint8_t header = 0;
    for (size_t i = 0x134; i <= 0x14c; ++i)
        header = (uint8_t)(header - rom[i] - 1);
    rom[0x14d] = header;

    uint32_t sum = 0;
    for (size_t i = 0; i < sizeof rom; ++i)
        if (i != 0x14e && i != 0x14f) sum += rom[i];
    rom[0x14e] = (uint8_t)(sum >> 8);
    rom[0x14f] = (uint8_t)sum;
    return write_bytes(path, rom, sizeof rom);
}

static int make_nes(const char *path) {
    uint8_t rom[16 + 16384 + 8192] = {0};
    rom[0] = 'N'; rom[1] = 'E'; rom[2] = 'S'; rom[3] = 0x1a;
    rom[4] = 1;
    rom[5] = 1;

    /* Program: initialize the background palette, then loop forever. */
    const uint8_t program[] = {
        0xa9, 0x02, 0x8d, 0x00, 0x20,
        0xa9, 0x3f, 0x8d, 0x06, 0x20,
        0xa9, 0x00, 0x8d, 0x06, 0x20,
        0xa9, 0x0f, 0x8d, 0x07, 0x20,
        0x6c, 0x00, 0x81
    };
    memcpy(rom + 16, program, sizeof program);
    rom[16 + 0x100] = 0x20;
    rom[16 + 0x101] = 0x80;
    rom[16 + 0x102] = 0x00;
    rom[16 + 0x103] = 0x80;
    rom[16 + 0x020] = 0x6c;
    rom[16 + 0x021] = 0x02;
    rom[16 + 0x022] = 0x81;
    const size_t vector = 16 + 0x3ffc;
    rom[vector] = 0x00;
    rom[vector + 1] = 0x80;
    return write_bytes(path, rom, sizeof rom);
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: n0rec-test-fixtures output.gb output.nes\n");
        return 2;
    }
    if (!make_gb(argv[1]) || !make_nes(argv[2])) return 1;
    puts("Synthetic GB and NES fixtures created.");
    return 0;
}
