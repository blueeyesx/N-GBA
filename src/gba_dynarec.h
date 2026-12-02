#ifndef NGBA_GBA_DYNAREC_H
#define NGBA_GBA_DYNAREC_H

#include <e32std.h>

/*
 * Tahap code-cache: alokasi kode executable khusus Symbian EKA2.
 * Belum ada blok hasil terjemahan yang boleh dieksekusi pada tahap ini.
 */
class CNgbaDynarecCodeCache
{
public:
    CNgbaDynarecCodeCache();
    ~CNgbaDynarecCodeCache();

    TInt Create(TInt aCapacity);
    void Close();
    void Reset();
    TInt EmitArm(TUint32 aInstruction);
    TInt Flush(TInt aOffset, TInt aLength);
    TAny* Address(TInt aOffset) const;
    TInt Capacity() const;
    TInt Used() const;

private:
    CNgbaDynarecCodeCache(const CNgbaDynarecCodeCache&);
    CNgbaDynarecCodeCache& operator=(const CNgbaDynarecCodeCache&);

private:
    RChunk iChunk;
    TUint8* iBase;
    TInt iCapacity;
    TInt iUsed;
    TInt iFlushedEnd;
    TBool iCreated;
};

enum TNgbaArmIrOpcode
{
    ENgbaArmIrInvalid = 0,
    ENgbaArmIrAnd,
    ENgbaArmIrEor,
    ENgbaArmIrSub,
    ENgbaArmIrRsb,
    ENgbaArmIrAdd,
    ENgbaArmIrAdc,
    ENgbaArmIrSbc,
    ENgbaArmIrRsc,
    ENgbaArmIrTst,
    ENgbaArmIrTeq,
    ENgbaArmIrCmp,
    ENgbaArmIrCmn,
    ENgbaArmIrOrr,
    ENgbaArmIrMov,
    ENgbaArmIrBic,
    ENgbaArmIrMvn
};

enum TNgbaArmIrStatus
{
    ENgbaArmIrFallback = 0,
    ENgbaArmIrSupported = 1,
    ENgbaArmIrBlockEnd = 2
};

/*
 * Representasi instruksi ARM yang sudah didekode.
 * operand2 menyimpan encoding asli agar aturan barrel-shifter ARM
 * dapat diimplementasikan dan diuji terpisah pada backend berikutnya.
 */
struct TNgbaArmDecodedInstruction
{
    TNgbaArmIrOpcode opcode;
    TUint32 address;
    TUint32 raw;
    TUint32 operand2;
    TUint8 condition;
    TUint8 rn;
    TUint8 rd;
    TBool immediate;
    TBool setFlags;
    TBool writesResult;
};

TInt NgbaDynarecBuildArmIrBlock(
    TUint32 aStartAddress,
    TInt aMaximumInstructions,
    TNgbaArmDecodedInstruction* aOutput,
    TInt aOutputCapacity
);

TInt NgbaDynarecDecodeArm(
    TUint32 aAddress,
    TUint32 aInstruction,
    TNgbaArmDecodedInstruction& aDecoded
);

TBool NgbaDynarecArmEndsBlock(TUint32 aInstruction);

// Evaluate ARM condition codes (0..14) against an NZCV value.
TBool NgbaDynarecEvaluateCondition(
    TUint32 aCondition,
    TUint32 aNzcv,
    TBool& aPassed
);

// Evaluate logical ARM data-processing operations and return NZCV bits.
TBool NgbaDynarecEvaluateLogical(
    TUint32 aOpcode,
    TUint32 aLeft,
    TUint32 aRight,
    TBool aShifterCarry,
    TBool aOverflowIn,
    TUint32& aResult,
    TUint32& aNzcvOut
);

// Evaluate arithmetic ARM data-processing operations and return NZCV bits.
TBool NgbaDynarecEvaluateArithmetic(
    TUint32 aOpcode,
    TUint32 aLeft,
    TUint32 aRight,
    TBool aCarryIn,
    TUint32& aResult,
    TUint32& aNzcvOut
);

TBool NgbaDynarecEvaluateOperand2(
    TUint32 aInstruction,
    const TUint32* aRegisters,
    TBool aCarryIn,
    TUint32& aResult,
    TBool& aCarryOut
);

// Menguji alokasi, penulisan, flush, validasi alamat, reset, dan close code cache.
// KErrNotSupported berarti platform tidak menyediakan local executable chunk.
TInt NgbaDynarecRunCodeCacheSelfTests();

// Menguji pola decoding dasar tanpa mengubah CPU atau memory state.
TInt NgbaDynarecRunDecoderSelfTests();
TInt NgbaDynarecDecoderSelfTestLastStage();

/*
 * API ini hanya menyiapkan metadata IR. Tidak menjalankan opcode,
 * tidak mengubah CPU state, dan belum memberi peningkatan FPS.
 */

#endif // NGBA_GBA_DYNAREC_H
