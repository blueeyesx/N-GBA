#include <stdio.h>
#include <stdlib.h>
#include "e32std.h"
#include "arm7tdmi.h"
#include "gba_memory.h"
#include "gba_ppu.h"
static int fails=0;
#define CHECK(c,msg) do{ if(!(c)){printf("  FAIL: %s\n",msg);fails++;} else printf("  ok:   %s\n",msg);}while(0)
static TUint8 rom[0x1000];
static TUint16 px(int x,int y){ return NgbaPpuGetFrameBufferRgb555()[y*240+x]; }
int runBoot(TUint32 cpsrOverride, int frames, TUint16& pxOut, TNgbaCpuState& cpu, const char* name="boot.rom"){
    FILE* f=fopen(name,"rb"); fread(rom,1,sizeof rom,f); fclose(f);
    NgbaMemoryInit(rom,sizeof rom);
    NgbaCpuReset(cpu); NgbaPpuReset();
    if(cpsrOverride) cpu.cpsr=cpsrOverride;
    int r=0;
    for(int i=0;i<frames;i++){ r=NgbaPpuRunFrame(cpu); if(r!=ENgbaCpuOk){printf("  cpu stop %d at pc=%08x op=%08x\n",r,cpu.lastAddress,cpu.lastOpcode);break;} }
    pxOut=px(10,10);
    return r;
}
int main(){
    printf("[1] Boot + VBlankIntrWait, CPSR lama (0xDF = IRQ dimatikan)\n");
    { TNgbaCpuState cpu; TUint16 p; runBoot(0xDF,10,p,cpu);
      printf("  pixel=%04x halted=%d pc=%08x\n",p,cpu.halted,cpu.r[15]);
      CHECK(p==0x7FFF,"perilaku lama: layar tetap PUTIH (forced blank), reproduksi bug"); }
    printf("[2] Boot + VBlankIntrWait, CPSR baru (0x1F)\n");
    { TNgbaCpuState cpu; TUint16 p; runBoot(0,10,p,cpu);
      printf("  pixel=%04x halted=%d pc=%08x cpsr=%08x\n",p,cpu.halted,cpu.r[15],cpu.cpsr);
      CHECK(p==0x001F,"layar terbuka & backdrop merah tampil"); }
    printf("[2b] Handler IRQ bersarang (pindah ke mode System)\n");
    { TNgbaCpuState cpu; TUint16 p; runBoot(0,10,p,cpu,"nested.rom");
      printf("  pixel=%04x pc=%08x cpsr=%08x sp=%08x\n",p,cpu.r[15],cpu.cpsr,cpu.r[13]);
      CHECK(p==0x001F,"handler bersarang kembali dengan benar"); }
    printf("[3] KEYINPUT\n");
    { NgbaMemoryInit(rom,sizeof rom);
      CHECK(NgbaMemoryRead16(0x04000130)==0x03FF,"default: tidak ada tombol ditekan (0x03FF)");
      NgbaMemorySetKeys(0x0001|0x0008);
      CHECK(NgbaMemoryRead16(0x04000130)==(0x03FF&~0x0009),"A+Start tertekan");
      NgbaMemoryWrite16(0x04000130,0); CHECK(NgbaMemoryRead16(0x04000130)==(0x03FF&~0x0009),"KEYINPUT read-only"); }
    printf("[4] DMA3 immediate EWRAM->VRAM (32-bit)\n");
    { NgbaMemoryInit(rom,sizeof rom);
      for(int i=0;i<64;i++) NgbaMemoryWrite32(0x02000000+i*4,0x11110000u+i);
      NgbaMemoryWrite32(0x040000D4,0x02000000); NgbaMemoryWrite32(0x040000D8,0x06000000);
      NgbaMemoryWrite32(0x040000DC,64|(0x8400u<<16));
      CHECK(NgbaMemoryRead32(0x06000000)==0x11110000u && NgbaMemoryRead32(0x060000FC)==0x1111003Fu,"64 word tersalin ke VRAM");
      CHECK((NgbaMemoryRead16(0x040000DE)&0x8000)==0,"bit enable DMA dibersihkan setelah selesai"); }
    printf("[5] DMA timing VBlank (repeat) + IRQ\n");
    { NgbaMemoryInit(rom,sizeof rom);
      NgbaMemoryWrite16(0x02000000,0xABCD);
      NgbaMemoryWrite32(0x040000B0,0x02000000); NgbaMemoryWrite32(0x040000B4,0x05000000);
      NgbaMemoryWrite32(0x040000B8,1|((0x8000u|(1<<12)|(1<<9)|(1<<14))<<16));
      CHECK(NgbaMemoryRead16(0x05000000)==0,"belum jalan sebelum VBlank");
      NgbaMemoryRunDma(1);
      CHECK(NgbaMemoryRead16(0x05000000)==0xABCD,"jalan saat VBlank");
      CHECK((NgbaMemoryRead16(0x04000202)&0x0100)!=0,"IRQ DMA0 diangkat");
      CHECK((NgbaMemoryRead16(0x040000BA)&0x8000)!=0,"repeat: tetap aktif"); }
    printf("[6] Timer overflow IRQ\n");
    { NgbaMemoryInit(rom,sizeof rom);
      NgbaMemoryWrite32(0x04000100,0xFFF0u|((0x80u|0x40u)<<16));
      NgbaMemoryTickTimers(8); CHECK((NgbaMemoryRead16(0x04000202)&8)==0,"belum overflow");
      NgbaMemoryTickTimers(16); CHECK((NgbaMemoryRead16(0x04000202)&8)!=0,"overflow -> IF timer0");
      CHECK(NgbaMemoryRead16(0x04000100)>=0xFFF0,"counter reload"); }
    printf("[7] Mode 0 tile BG dari DMA (palet + tile + map)\n");
    { NgbaMemoryInit(rom,sizeof rom); NgbaPpuReset();
      NgbaMemoryWrite16(0x05000002,0x03E0); // idx1 hijau
      for(int i=0;i<8;i++) NgbaMemoryWrite32(0x06000020+i*4,0x11111111u); // tile1 = semua idx1 (4bpp)
      NgbaMemoryWrite16(0x06004000+2*0,1); // map (0,0)=tile1, screenbase 8 -> 0x4000
      NgbaMemoryWrite16(0x04000008,(8<<8));   // BG0CNT charbase0 screenbase8
      NgbaMemoryWrite16(0x04000000,0x0100);   // mode0 BG0
      NgbaPpuRenderLine(0);
      CHECK(px(0,0)==0x03E0,"tile BG tergambar (hijau)");
      CHECK(px(16,0)==0x0000,"area tanpa tile = backdrop"); }
    printf("[8] Flash 128K: ID, program, hapus sektor, bank\n");
    { NgbaMemoryInit(rom,sizeof rom); NgbaMemorySetSaveType(2);
      // tulis byte lewat Write8 jika ada; pakai Write16 pada alamat genap tidak cocok -> pakai API byte
      auto B=[&](TUint32 a,TUint8 v){ NgbaMemoryWrite8(0x0E000000+a,v); };
      B(0x5555,0xAA);B(0x2AAA,0x55);B(0x5555,0x90);
      CHECK(NgbaMemoryRead16(0x0E000000)==(0x09C2),"ID Macronix 128K (C2,09)");
      B(0x5555,0xAA);B(0x2AAA,0x55);B(0x5555,0xF0);
      CHECK((NgbaMemoryRead16(0x0E000000)&0xFF)==0xFF,"keluar mode ID, data kosong = FF");
      B(0x5555,0xAA);B(0x2AAA,0x55);B(0x5555,0xA0);B(0x0010,0x5A);
      CHECK((NgbaMemoryRead16(0x0E000010)&0xFF)==0x5A,"program byte");
      B(0x5555,0xAA);B(0x2AAA,0x55);B(0x5555,0xB0);B(0x0000,1);
      CHECK((NgbaMemoryRead16(0x0E000010)&0xFF)==0xFF,"bank 1 terpisah dari bank 0");
      B(0x5555,0xAA);B(0x2AAA,0x55);B(0x5555,0xB0);B(0x0000,0);
      B(0x5555,0xAA);B(0x2AAA,0x55);B(0x5555,0x80);B(0x5555,0xAA);B(0x2AAA,0x55);B(0x0000,0x30);
      CHECK((NgbaMemoryRead16(0x0E000010)&0xFF)==0xFF,"hapus sektor"); }
    printf("[9] EEPROM via DMA3 (tulis lalu baca blok)\n");
    { NgbaMemoryInit(rom,sizeof rom); NgbaMemorySetSaveType(3);
      const TUint32 buf=0x02000000; int n=0;
      auto bit=[&](int b){ NgbaMemoryWrite16(buf+2*(n++),b); };
      // permintaan tulis: 1,0 + alamat 6 bit (=3) + 64 bit data + stop
      bit(1);bit(0); for(int i=5;i>=0;i--) bit((3>>i)&1);
      TUint64 data=0x0123456789ABCDEFull; for(int i=63;i>=0;i--) bit((data>>i)&1); bit(0);
      NgbaMemoryWrite32(0x040000D4,buf); NgbaMemoryWrite32(0x040000D8,0x0D000000);
      NgbaMemoryWrite32(0x040000DC,n|(0x8000u<<16));
      // poll siap
      CHECK((NgbaMemoryRead16(0x0D000000)&1)==1,"EEPROM siap (bit0=1)");
      // permintaan baca: 1,1 + alamat 3 + stop
      n=0; bit(1);bit(1); for(int i=5;i>=0;i--) bit((3>>i)&1); bit(0);
      NgbaMemoryWrite32(0x040000D4,buf); NgbaMemoryWrite32(0x040000D8,0x0D000000);
      NgbaMemoryWrite32(0x040000DC,n|(0x8000u<<16));
      // baca 68 halfword
      NgbaMemoryWrite32(0x040000D4,0x0D000000); NgbaMemoryWrite32(0x040000D8,0x02001000);
      NgbaMemoryWrite32(0x040000DC,68|(0x8000u<<16));
      TUint64 got=0; for(int i=0;i<64;i++) got=(got<<1)|(NgbaMemoryRead16(0x02001000+2*(4+i))&1);
      printf("  dibaca=%016llx\n",(unsigned long long)got);
      CHECK(got==data,"data 64-bit kembali sama persis"); }
    printf("[10] Kondisi NV (0xF) = NOP, bukan UNSUPPORTED\n");
    { static TUint8 r2[16]={0x00,0xF0,0x9C,0xFF, 0xFE,0xFF,0xFF,0xEA};
      NgbaMemoryInit(r2,sizeof r2); TNgbaCpuState cpu; NgbaCpuReset(cpu);
      int r=NgbaCpuStep(cpu);
      CHECK(r==ENgbaCpuOk && cpu.r[15]==0x08000004,"instruksi NV dilewati"); }
    printf("[11] SWI CpuSet: salin 32-bit vs isi 16-bit\n");
    { static TUint8 r3[0x200]; TUint32 prog[]={0xE3A00408,0xE2800C01,0xE3A01402,0xE3A02404,0xE2822004,0xEF0B0000,0xEAFFFFFE};
      memcpy(r3,prog,sizeof prog); TUint32 d[4]={0x11111111,0x22222222,0x33333333,0x44444444}; memcpy(r3+0x100,d,16);
      NgbaMemoryInit(r3,sizeof r3); TNgbaCpuState cpu; NgbaCpuReset(cpu);
      for(int i=0;i<7;i++) NgbaCpuStep(cpu);
      CHECK(NgbaMemoryRead32(0x02000000)==0x11111111 && NgbaMemoryRead32(0x0200000C)==0x44444444,"copy 32-bit (bit26) menyalin 4 word berbeda"); }
    printf("[12] SWI LZ77 (0x11) dan RLE (0x14)\n");
    { static TUint8 r4[0x300]; TUint32 prog[]={0xE3A00408,0xE2800C01,0xE3A01402,0xEF110000, // LZ77
          0xE3A00408,0xE2800C02,0xE3A01402,0xE2811010,0xEF140000,0xEAFFFFFE};
      memcpy(r4,prog,sizeof prog);
      TUint8 lz[]={0x10,0x08,0x00,0x00,0x08,0x41,0x42,0x43,0x44,0x10,0x03};
      memcpy(r4+0x100,lz,sizeof lz);
      TUint8 rl[]={0x30,0x05,0x00,0x00,0x82,0x58};
      memcpy(r4+0x200,rl,sizeof rl);
      NgbaMemoryInit(r4,sizeof r4); TNgbaCpuState cpu; NgbaCpuReset(cpu);
      for(int i=0;i<12;i++) NgbaCpuStep(cpu);
      TUint8 out[8]; for(int i=0;i<8;i++) out[i]=NgbaMemoryRead8(0x02000000+i);
      CHECK(memcmp(out,"ABCDABCD",8)==0,"LZ77 -> ABCDABCD");
      TUint8 o2[5]; for(int i=0;i<5;i++) o2[i]=NgbaMemoryRead8(0x02000010+i);
      CHECK(memcmp(o2,"XXXXX",5)==0,"RLE -> XXXXX"); }
    printf("[13] RegisterRamReset: IWRAM 512 byte terakhir tetap, layar forced blank\n");
    { NgbaMemoryInit(rom,sizeof rom); NgbaPpuReset();
      NgbaMemoryWrite32(0x03007FFC,0x03000100); NgbaMemoryWrite32(0x03000000,0xDEADBEEF);
      NgbaMemoryWrite16(0x05000000,0x7FFF);
      NgbaMemoryRegisterRamReset(0xFF);
      CHECK(NgbaMemoryRead32(0x03007FFC)==0x03000100,"vektor IRQ 0x03007FFC tidak terhapus");
      CHECK(NgbaMemoryRead32(0x03000000)==0,"IWRAM bawah terhapus");
      CHECK(NgbaMemoryRead16(0x05000000)==0,"palet terhapus");
      CHECK(NgbaMemoryRead16(0x04000000)==0x0080,"DISPCNT = 0x0080 (forced blank)"); }
    printf("\n%s (%d gagal)\n",fails?"ADA YANG GAGAL":"SEMUA LULUS",fails);
    return fails;
}
