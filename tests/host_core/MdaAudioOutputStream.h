#pragma once
#include "e32base.h"
struct TMdaAudioDataSettings { enum { ESampleRate22050Hz = 8, EChannelsStereo = 2 }; };
struct MMdaAudioOutputStreamCallback {
  virtual void MaoscOpenComplete(TInt)=0; virtual void MaoscBufferCopied(TInt,const TDesC8&)=0; virtual void MaoscPlayComplete(TInt)=0; };
struct CMdaAudioOutputStream : CBase {
  static CMdaAudioOutputStream* NewL(MMdaAudioOutputStreamCallback&){return new CMdaAudioOutputStream;}
  void Open(TMdaAudioDataSettings*){} void Stop(){} void SetAudioPropertiesL(TInt,TInt){} TInt MaxVolume(){return 10;} void SetVolume(TInt){} void WriteL(const TDesC8&){} };
