#include <stdio.h>
#include <stdlib.h>
#include "e32std.h"
#include "arm7tdmi.h"
#include "gba_memory.h"
#include "gba_ppu.h"
static void dump(const char* name){
  FILE* f=fopen(name,"wb"); fprintf(f,"P6\n240 160\n255\n");
  const TUint16* fb=NgbaPpuGetFrameBufferRgb555();
  for(int i=0;i<240*160;i++){ unsigned c=fb[i]; unsigned r=(c&31)*255/31,g=((c>>5)&31)*255/31,b=((c>>10)&31)*255/31; fputc(r,f);fputc(g,f);fputc(b,f);} fclose(f);}
int main(int argc,char**argv){
  FILE* f=fopen(argv[1],"rb"); fseek(f,0,SEEK_END); long n=ftell(f); fseek(f,0,SEEK_SET);
  TUint8* rom=(TUint8*)malloc(n); fread(rom,1,n,f); fclose(f);
  int frames=atoi(argv[2]); int savetype=argc>3?atoi(argv[3]):0;
  if(argc>4){ TPtrC p(argv[1]); int e=NgbaMemoryInitFile(p,(int)n); printf("InitFile=%d savetype=%d\n",e,NgbaMemoryGetSaveType()); }
  else { NgbaMemoryInit(rom,(int)n); NgbaMemorySetSaveType(savetype); }
  TNgbaCpuState cpu; NgbaCpuReset(cpu); NgbaPpuReset();
  for(int i=1;i<=frames;i++){
    int r=NgbaPpuRunFrame(cpu);
    if(r!=ENgbaCpuOk){ printf("CPU STOP r=%d F=%d pc=%08x op=%08x t=%d lr=%08x sp=%08x\n",r,i,cpu.lastAddress,cpu.lastOpcode,cpu.thumb,cpu.r[14],cpu.r[13]); break; }
    if(i%100==0&&i>=200){char nm[64]; sprintf(nm,"m_%04d.ppm",i); dump(nm);} if(i==1||i==10||i==30||i==60||i==120||i==240||i==400||i==600||i==900||i==1200){
      printf("F=%d pc=%08x t=%d h=%d cp=%08x DC=%04x IE=%04x IF=%04x IME=%d vec=%08x px0=%04x\n",i,cpu.r[15],cpu.thumb,cpu.halted,cpu.cpsr,NgbaPpuGetDispCnt(),NgbaMemoryRead16(0x04000200),NgbaMemoryRead16(0x04000202),NgbaMemoryRead16(0x04000208)&1,NgbaMemoryRead32(0x03007FFC),NgbaPpuGetFrameBufferRgb555()[0]);
      char nm[64]; sprintf(nm,"frame_%04d.ppm",i); dump(nm);
    }
  }
}
