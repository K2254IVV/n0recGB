#include "nes.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
int main(int argc,char **argv){
    if(argc<2){fprintf(stderr,"usage: n0rec-nes ROM.nes [--frames N]\n");return 2;}
    int frames=1; const char *ppm=NULL;
    for(int i=2;i<argc;i++) { if(!strcmp(argv[i],"--frames")&&i+1<argc) frames=atoi(argv[++i]); else if(!strcmp(argv[i],"--ppm")&&i+1<argc) ppm=argv[++i]; }
    Nes *n=nes_create(); if(!n)return 2;
    char error[256]={0};
    if(!nes_load_ines(n,argv[1],error,sizeof error)){fprintf(stderr,"NES: %s\n",error);nes_destroy(n);return 1;}
    for(int i=0;i<frames;i++) if(!nes_run_frame(n)){fprintf(stderr,"NES CPU: unsupported opcode near PC=$%04X\n",nes_pc(n));nes_destroy(n);return 1;}
    printf("NESRuntime NROM: frames=%llu PC=$%04X framebuffer_crc32=%08X\n",
        (unsigned long long)nes_frame_count(n),nes_pc(n),nes_frame_crc32(n));
    nes_destroy(n);return 0;
}
