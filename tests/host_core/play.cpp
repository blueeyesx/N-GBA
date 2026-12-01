#include <stdio.h>
#include <stdlib.h>
#include "e32std.h"
#include "arm7tdmi.h"
#include "gba_memory.h"
#include "gba_ppu.h"
static void dump(const char* name){
  FILE* f=fopen(name,"wb"); fprintf(f,"P6\n240 160\n255\n");
  const TUint16* fb=NgbaPpuGetFrameBufferRgb555();
  for(int i=0;i<240*160;i++){ unsigned c=fb[i]; fputc((c&31)*255/31,f);fputc(((c>>5)&31)*255/31,f);fputc(((c>>10)&31)*255/31,f);} fclose(f);}
int main(int argc,char**argv){
  FILE* f=fopen(argv[1],"rb"); fseek(f,0,SEEK_END); long n=ftell(f); fseek(f,0,SEEK_SET);
  TUint8* rom=(TUint8*)malloc(n); fread(rom,1,n,f); fclose(f);
  NgbaMemoryInit(rom,(int)n); NgbaMemorySetSaveType(2);
  TNgbaCpuState cpu; NgbaCpuReset(cpu); NgbaPpuReset();
  for(int i=1;i<=4200;i++){
    // tekan A tiap 40 frame (5 frame), Start sekali-sekali
    TUint16 keys=0; int ph=i%40; if(i>1500 && ph<5) keys|=0x0001; if(i>1200 && (i%200)<5) keys|=0x0008;
    NgbaMemorySetKeys(keys);
    int r=NgbaPpuRunFrame(cpu); if(r){printf("STOP %d at F=%d pc=%08x op=%08x\n",r,i,cpu.lastAddress,cpu.lastOpcode);break;}
    if(i==1500||i==2000||i==2600||i==3200||i==3800||i==4200){ char nm[64]; sprintf(nm,"p_%04d.ppm",i); dump(nm); printf("F=%d DC=%04x pc=%08x\n",i,NgbaPpuGetDispCnt(),cpu.r[15]); }
  }
}
