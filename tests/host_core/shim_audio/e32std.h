// Shim MINIMAL hanya untuk uji sintaks audio_out.cc di PC (bukan SDK asli).
#pragma once
#include <stdint.h>
#include <string.h>
typedef int32_t TInt; typedef int16_t TInt16; typedef uint8_t TUint8; typedef uint32_t TUint32; typedef int TBool;
typedef int64_t TInt64; typedef unsigned int TUint;
#define ETrue 1
#define EFalse 0
#define IMPORT_C
#define NULL_ 0
#define I64INT(x) ((TInt)(x))
const TInt KErrNone=0,KErrNoMemory=-4,KErrNotSupported=-5,KErrGeneral=-2,KErrAbort=-39,KErrCancel=-3,KErrTimedOut=-33;
struct TAny;
typedef TInt (*TThreadFunction)(TAny*);
struct TDesC8 { const TUint8* p; int n; };
struct TPtrC8 : TDesC8 { TPtrC8(){} void Set(const TUint8* a,int l){p=a;n=l;} };
struct TDesC { };
template<int N> struct TBuf : TDesC { char d[N]; void Copy(const TDesC&){} void AppendNum(int){} };
struct TPtrC : TDesC { TPtrC(const char*){} };
#define _L(x) TPtrC(x)
namespace Mem { inline void FillZ(void* p,int n){memset(p,0,n);} }
struct TTimeIntervalMicroSeconds32 { TTimeIntervalMicroSeconds32(int){} };
struct TTimeIntervalMicroSeconds { TInt64 Int64() const { return 0; } };
struct TTime { void UniversalTime(){} TTimeIntervalMicroSeconds MicroSecondsFrom(const TTime&) const { return TTimeIntervalMicroSeconds(); } };
enum TExitType { EExitKill, EExitTerminate, EExitPanic, EExitPending };
enum TThreadPriority { EPriorityNormal, EPriorityMore };
struct RThread {
  TInt Create(const TDesC&, TThreadFunction, TInt, TInt, TInt, TAny*){return 0;}
  void SetPriority(TThreadPriority){} void Resume(){} void Close(){} void Kill(TInt){}
  TExitType ExitType() const { return EExitPending; } TInt ExitReason() const { return 0; } };
namespace User { inline void After(TTimeIntervalMicroSeconds32){} }
