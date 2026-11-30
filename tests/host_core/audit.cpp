#include <stdio.h>
#include <math.h>
#include "e32std.h"
#include "arm7tdmi.h"
#include "gba_memory.h"
#include "gba_ppu.h"
static int fails=0;
#define CHECK(c,msg) do{ if(!(c)){printf("  FAIL: %s\n",msg);fails++;} else printf("  ok:   %s\n",msg);}while(0)
static TUint8 rom[0x400];
static TNgbaCpuState cpu;
static void swi(int n, TUint32 r0=0,TUint32 r1=0,TUint32 r2=0,TUint32 r3=0){
  TUint32 prog[]={0xEF000000u|(n<<16),0xEAFFFFFE}; memset(rom,0,sizeof rom); memcpy(rom,prog,8);
  NgbaMemoryInit(rom,sizeof rom); NgbaCpuReset(cpu); cpu.r[0]=r0;cpu.r[1]=r1;cpu.r[2]=r2;cpu.r[3]=r3; NgbaCpuStep(cpu); }
static TUint16 px(int x,int y){ return NgbaPpuGetFrameBufferRgb555()[y*240+x]; }
int main(){
  printf("[A] BIOS Div/Sqrt/ArcTan2\n");
  swi(6,(TUint32)-17,5); CHECK((int)cpu.r[0]==-3&&(int)cpu.r[1]==-2&&cpu.r[3]==3,"Div -17/5 = -3 sisa -2, abs 3");
  swi(6,100,(TUint32)-7); CHECK((int)cpu.r[0]==-14&&(int)cpu.r[1]==2&&cpu.r[3]==14,"Div 100/-7 = -14 sisa 2");
  swi(7,7,(TUint32)-17); printf("  divarm r0=%d r1=%d r3=%u\n",(int)cpu.r[0],(int)cpu.r[1],cpu.r[3]); CHECK((int)cpu.r[0]==-2&&(int)cpu.r[1]==-3&&cpu.r[3]==2,"DivArm: -17 / 7 = -2 sisa -3");
  swi(8,1000000); CHECK(cpu.r[0]==1000,"Sqrt 1000000 = 1000");
  swi(8,99); CHECK(cpu.r[0]==9,"Sqrt 99 = 9");
  swi(10,100,100); CHECK(abs((int)(cpu.r[0]&0xFFFF)-0x2000)<0x40,"ArcTan2(100,100) ~ 0x2000");
  swi(10,0,100); CHECK(abs((int)(cpu.r[0]&0xFFFF)-0x4000)<0x40,"ArcTan2(x=0,y=100) ~ 0x4000");
  swi(10,(TUint32)-100,0); CHECK(abs((int)(cpu.r[0]&0xFFFF)-0x8000)<0x40,"ArcTan2(x=-100,y=0) ~ 0x8000");
  printf("[B] BitUnPack, Diff8\n");
  { swi(0x10,0x02000000,0x02000100,0x02000200);
    // siapkan data lalu ulangi karena swi() menginisialisasi ulang memori
    TUint8 prog2[8]; (void)prog2;
    NgbaMemoryWrite8(0x02000000,0xA5); NgbaMemoryWrite16(0x02000200,1); NgbaMemoryWrite8(0x02000202,1); NgbaMemoryWrite8(0x02000203,4); NgbaMemoryWrite32(0x02000204,0);
    cpu.r[0]=0x02000000;cpu.r[1]=0x02000100;cpu.r[2]=0x02000200; cpu.r[15]=0x08000000; cpu.thumb=0;
    NgbaCpuStep(cpu);
    CHECK(NgbaMemoryRead32(0x02000100)==0x10100101u,"BitUnPack 1bpp->4bpp (A5)"); }
  { swi(0x16,0x02000000,0x02000100);
    NgbaMemoryWrite32(0x02000000,0x00000381); NgbaMemoryWrite8(0x02000004,10);NgbaMemoryWrite8(0x02000005,5);NgbaMemoryWrite8(0x02000006,3);
    cpu.r[0]=0x02000000;cpu.r[1]=0x02000100; cpu.r[15]=0x08000000; NgbaCpuStep(cpu);
    CHECK(NgbaMemoryRead8(0x02000100)==10&&NgbaMemoryRead8(0x02000101)==15&&NgbaMemoryRead8(0x02000102)==18,"Diff8bitUnFilter 10,5,3 -> 10,15,18"); }
  printf("[C] PPU: mode 3/4, sprite, alpha blend\n");
  { NgbaMemoryInit(rom,sizeof rom); NgbaPpuReset();
    NgbaMemoryWrite16(0x04000000,0x0403); NgbaMemoryWrite16(0x06000000+2*5,0x7C00); NgbaPpuRenderLine(0);
    CHECK(px(5,0)==0x7C00,"mode 3 piksel biru"); }
  { NgbaMemoryInit(rom,sizeof rom); NgbaPpuReset();
    NgbaMemoryWrite16(0x05000002,0x001F); NgbaMemoryWrite8(0x06000003,1);
    NgbaMemoryWrite16(0x04000000,0x0404); NgbaPpuRenderLine(0);
    CHECK(px(3,0)==0x001F&&px(4,0)==0,"mode 4 palet index 1"); }
  { NgbaMemoryInit(rom,sizeof rom); NgbaPpuReset();
    NgbaMemoryWrite16(0x05000202,0x03E0);
    for(int i=0;i<8;i++) NgbaMemoryWrite32(0x06010000+4*i,0x11111111u);
    NgbaMemoryWrite16(0x07000000,0x0000); NgbaMemoryWrite16(0x07000002,0x000A); NgbaMemoryWrite16(0x07000004,0x0000);
    // sembunyikan OAM lain
    for(int i=1;i<128;i++) NgbaMemoryWrite16(0x07000000+8*i,0x0200);
    NgbaMemoryWrite16(0x04000000,0x1040); NgbaPpuRenderLine(0);
    CHECK(px(10,0)==0x03E0&&px(17,0)==0x03E0&&px(9,0)==0&&px(18,0)==0,"sprite 8x8 di x=10..17"); }
  { NgbaMemoryInit(rom,sizeof rom); NgbaPpuReset();
    NgbaMemoryWrite16(0x05000000,0x7C00); NgbaMemoryWrite16(0x05000002,0x001F);
    for(int i=0;i<8;i++) NgbaMemoryWrite32(0x06000020+4*i,0x11111111u);
    NgbaMemoryWrite16(0x06004000,1); NgbaMemoryWrite16(0x04000008,8<<8);
    NgbaMemoryWrite16(0x04000050,0x2041); NgbaMemoryWrite16(0x04000052,0x0808);
    NgbaMemoryWrite16(0x04000000,0x0100); NgbaPpuRenderLine(0);
    printf("  blend=%04x\n",px(0,0)); CHECK(px(0,0)==0x3C0F,"alpha blend BG0 di atas backdrop 8/16"); }
  printf("\n%s (%d gagal)\n",fails?"ADA YANG GAGAL":"LULUS",fails);
  return fails; }
