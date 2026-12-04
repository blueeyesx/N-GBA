#include <stdio.h>
#include <stdlib.h>
#include <vector>
#include "e32std.h"
#include "arm7tdmi.h"
#include "gba_memory.h"
#include "gba_ppu.h"
#include "gba_apu.h"
int main(int argc,char**argv){
  FILE* f=fopen(argv[1],"rb"); fseek(f,0,SEEK_END); long n=ftell(f); fseek(f,0,SEEK_SET);
  TUint8* rom=(TUint8*)malloc(n); fread(rom,1,n,f); fclose(f);
  int frames=atoi(argv[2]); int stereo=argc>4?atoi(argv[4]):1; int vol=argc>5?atoi(argv[5]):100;
  NgbaMemoryInit(rom,(int)n); NgbaMemorySetSaveType(2);
  NgbaApuSetMixEnabled(ETrue); NgbaApuSetStereo(stereo); NgbaApuSetVolume(vol);
  TNgbaCpuState cpu; NgbaCpuReset(cpu); NgbaPpuReset();
  std::vector<short> pcm; int ch=stereo?2:1; static short tmp[4096*2];
  for(int i=1;i<=frames;i++){
    TUint16 keys=0; if(i>1500&&(i%40)<5) keys|=1; if(i>1200&&(i%200)<5) keys|=8; NgbaMemorySetKeys(keys);
    int r=NgbaPpuRunFrame(cpu); if(r){printf("STOP %d\n",r);break;}
    int avail=NgbaApuBufferedFrames(); while(avail>0){ int k=avail>4096?4096:avail; NgbaApuRead(tmp,k); pcm.insert(pcm.end(),tmp,tmp+k*ch); avail-=k; }
  }
  FILE* o=fopen(argv[3],"wb"); int dataBytes=pcm.size()*2; int rate=32000;
  fwrite("RIFF",1,4,o); int v=36+dataBytes; fwrite(&v,4,1,o); fwrite("WAVEfmt ",1,8,o); v=16; fwrite(&v,4,1,o);
  short fmt=1; fwrite(&fmt,2,1,o); short c=ch; fwrite(&c,2,1,o); v=rate; fwrite(&v,4,1,o); v=rate*ch*2; fwrite(&v,4,1,o);
  short ba=ch*2; fwrite(&ba,2,1,o); short bps=16; fwrite(&bps,2,1,o); fwrite("data",1,4,o); fwrite(&dataBytes,4,1,o);
  fwrite(pcm.data(),2,pcm.size(),o); fclose(o);
  printf("%zu sampel, %.1f detik\n",pcm.size(),(double)pcm.size()/ch/rate);
}
