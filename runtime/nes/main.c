#include "nes.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
int main(int argc,char **argv){
    if(argc<2){fprintf(stderr,"usage: n0rec-nes ROM.nes [--frames N] [--ppm frame.ppm]\n");return 2;}
    int frames=1; const char *ppm=NULL;
    for(int i=2;i<argc;i++) { if(!strcmp(argv[i],"--frames")&&i+1<argc) frames=atoi(argv[++i]); else if(!strcmp(argv[i],"--ppm")&&i+1<argc) ppm=argv[++i]; }
    Nes *n=nes_create(); if(!n)return 2;
    char error[256]={0};
    if(!nes_load_ines(n,argv[1],error,sizeof error)){fprintf(stderr,"NES: %s\n",error);nes_destroy(n);return 1;}
    for(int i=0;i<frames;i++) if(!nes_run_frame(n)){fprintf(stderr,"NES CPU: unsupported opcode near PC=$%04X\n",nes_pc(n));nes_destroy(n);return 1;}
    if(ppm){ FILE *out=fopen(ppm,"wb"); if(!out){fprintf(stderr,"cannot write PPM\n");nes_destroy(n);return 1;} const uint32_t *fb=nes_framebuffer(n); fprintf(out,"P6\n256 240\n255\n"); for(int i=0;i<256*240;i++){ fputc((fb[i]>>16)&255,out); fputc((fb[i]>>8)&255,out); fputc(fb[i]&255,out); } fclose(out); }
    printf("NESRuntime NROM: frames=%llu PC=$%04X framebuffer_crc32=%08X\n",
        (unsigned long long)nes_frame_count(n),nes_pc(n),nes_frame_crc32(n));
    nes_destroy(n);return 0;
}
