#include <stdio.h>
#include <math.h>
#include <vector>
#include "e32std.h"
#include "arm7tdmi.h"
#include "gba_memory.h"
#include "gba_ppu.h"
#include "gba_apu.h"
static int fails=0;
#define CHECK(c,msg) do{ if(!(c)){printf("  FAIL: %s\n",msg);fails++;} else printf("  ok:   %s\n",msg);}while(0)
static TUint8 rom[0x100];
static double peakFreq(const std::vector<short>& s,int ch,int channels){
  // zero-crossing sederhana pada kanal tertentu
  int cross=0; int prev=0; size_t n=s.size()/channels;
  for(size_t i=0;i<n;i++){ int v=s[i*channels+ch]; if(prev<0&&v>=0) cross++; prev=v; }
  return cross/(double)n*32000.0; }
static std::vector<short> render(int cycles,int channels){
  std::vector<short> out; static short tmp[8192]; int left=cycles;
  while(left>0){ int c=left>900?900:left; NgbaMemoryTickTimers(c); left-=c; int a=NgbaApuBufferedFrames(); while(a>0){int k=a>2048?2048:a; NgbaApuRead(tmp,k); out.insert(out.end(),tmp,tmp+k*channels); a-=k;} }
  return out; }
int main(){
  printf("[A] Kanal 1: nada kotak 440 Hz\\n");
  { NgbaMemoryInit(rom,sizeof rom); NgbaApuSetMixEnabled(ETrue); NgbaApuSetStereo(ETrue); NgbaApuSetVolume(100);
    NgbaMemoryWrite16(0x04000084,0x80); NgbaMemoryWrite16(0x04000080,0x1177); NgbaMemoryWrite16(0x04000082,0x0002);
    NgbaMemoryWrite16(0x04000062,0xF080); NgbaMemoryWrite16(0x04000064,(2048-298)|0x8000);
    auto s=render(16777216/2,2); double f=peakFreq(s,0,2);
    printf("  frekuensi terukur %.1f Hz, sampel %zu\\n",f,s.size()/2);
    CHECK(fabs(f-440.0)<6.0,"frekuensi ~440 Hz");
    int mx=0; for(size_t i=0;i<s.size();i+=2) if(abs(s[i])>mx) mx=abs(s[i]); CHECK(mx>1000,"amplitudo wajar (>1000)");
    CHECK(s.size()/2>=15900&&s.size()/2<=16100,"16000 frame untuk 0,5 detik pada 32 kHz"); }
  printf("[B] Mono: 1 sampel per frame, stereo: 2\\n");
  { NgbaMemoryInit(rom,sizeof rom); NgbaApuSetMixEnabled(ETrue); NgbaApuSetStereo(EFalse); NgbaApuSetVolume(100);
    NgbaMemoryWrite16(0x04000084,0x80); NgbaMemoryWrite16(0x04000080,0x1177); NgbaMemoryWrite16(0x04000082,0x0002);
    NgbaMemoryWrite16(0x04000062,0xF080); NgbaMemoryWrite16(0x04000064,(2048-298)|0x8000);
    auto s=render(16777216/4,1); CHECK(s.size()>7900&&s.size()<8100,"mono: 8000 sampel untuk 0,25 detik"); NgbaApuSetStereo(ETrue); }
  printf("[C] Volume 50%% = amplitudo setengah\\n");
  { int peaks[2]; int vols[2]={100,50};
    for(int k=0;k<2;k++){ NgbaMemoryInit(rom,sizeof rom); NgbaApuSetMixEnabled(ETrue); NgbaApuSetStereo(ETrue); NgbaApuSetVolume(vols[k]);
      NgbaMemoryWrite16(0x04000084,0x80); NgbaMemoryWrite16(0x04000080,0x1177); NgbaMemoryWrite16(0x04000082,0x0002);
      NgbaMemoryWrite16(0x04000062,0xF080); NgbaMemoryWrite16(0x04000064,(2048-298)|0x8000);
      auto s=render(16777216/4,2); int mx=0; for(size_t i=2000;i<s.size();i+=2) if(abs(s[i])>mx) mx=abs(s[i]); peaks[k]=mx; }
    printf("  puncak 100%%=%d 50%%=%d\\n",peaks[0],peaks[1]); CHECK(peaks[1]*2>peaks[0]*9/10&&peaks[1]*2<peaks[0]*11/10,"50% ~ setengah dari 100%");
    NgbaApuSetVolume(0); NgbaMemoryInit(rom,sizeof rom); NgbaMemoryWrite16(0x04000084,0x80); NgbaMemoryWrite16(0x04000080,0x1177); NgbaMemoryWrite16(0x04000082,0x0002);
    NgbaMemoryWrite16(0x04000062,0xF080); NgbaMemoryWrite16(0x04000064,(2048-298)|0x8000); auto s=render(16777216/8,2); int mx=0; for(size_t i=0;i<s.size();i++) if(abs(s[i])>mx) mx=abs(s[i]); CHECK(mx==0,"volume 0 = senyap"); NgbaApuSetVolume(100); }
  printf("[D] Stereo: kanal terpisah (hanya kiri aktif)\\n");
  { NgbaMemoryInit(rom,sizeof rom); NgbaApuSetMixEnabled(ETrue); NgbaApuSetStereo(ETrue); NgbaApuSetVolume(100);
    NgbaMemoryWrite16(0x04000084,0x80); NgbaMemoryWrite16(0x04000080,0x1077); // hanya ch1 kiri
    NgbaMemoryWrite16(0x04000082,0x0002); NgbaMemoryWrite16(0x04000062,0xF080); NgbaMemoryWrite16(0x04000064,(2048-298)|0x8000);
    auto s=render(16777216/4,2); int mL=0,mR=0; for(size_t i=2000;i+1<s.size();i+=2){ if(abs(s[i])>mL) mL=abs(s[i]); if(abs(s[i+1])>mR) mR=abs(s[i+1]); }
    printf("  L=%d R=%d\\n",mL,mR); CHECK(mL>500&&mR<50,"hanya kiri bersuara"); }
  printf("[E] Direct Sound: FIFO + Timer0 + DMA special\\n");
  { NgbaMemoryInit(rom,sizeof rom); NgbaApuSetMixEnabled(ETrue); NgbaApuSetStereo(ETrue); NgbaApuSetVolume(100);
    // sumber sampel di EWRAM: gelombang kotak +-64, 4 byte per word
    for(int i=0;i<16384;i++) NgbaMemoryWrite8(0x02000000+i,(i/16)%2?0x40:0xC0);
    NgbaMemoryWrite16(0x04000084,0x80); NgbaMemoryWrite16(0x04000082,0x0B04|0x0000); // A: kiri+kanan, timer0, 100%
    NgbaMemoryWrite32(0x040000BC,0x02000000); NgbaMemoryWrite32(0x040000C0,0x040000A0); NgbaMemoryWrite32(0x040000C4,0xB640u<<16);
    // timer0: 16384 Hz => 1024 siklus => reload 0x10000-1024/... prescaler 1: reload = 65536-1024
    NgbaMemoryWrite32(0x04000100,(65536-1024)|(0x80u<<16));
    auto s=render(16777216/2,2); double f=peakFreq(s,0,2);
    int mx=0; for(size_t i=0;i<s.size();i+=2) if(abs(s[i])>mx) mx=abs(s[i]);
    printf("  frekuensi kotak terukur %.1f Hz (diharapkan 16384/32=512), puncak %d\\n",f,mx);
    CHECK(mx>2000,"Direct Sound menghasilkan suara"); CHECK(fabs(f-512)<25,"frekuensi sesuai laju timer"); }
  printf("\\n%s (%d gagal)\\n",fails?"ADA YANG GAGAL":"SEMUA LULUS",fails); return fails; }
