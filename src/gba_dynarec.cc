#include "gba_dynarec.h"
#include "gba_memory.h"
#include "arm7tdmi.h"

namespace
{
    const TInt KArmInstructionSize = 4;
    TInt gNgbaDynarecDecoderSelfTestStage = 0;

    TNgbaArmIrOpcode DecodeDataOpcode(TInt aOpcode)
    {
        switch (aOpcode)
        {
        case 0:  return ENgbaArmIrAnd;
        case 1:  return ENgbaArmIrEor;
        case 2:  return ENgbaArmIrSub;
        case 3:  return ENgbaArmIrRsb;
        case 4:  return ENgbaArmIrAdd;
        case 5:  return ENgbaArmIrAdc;
        case 6:  return ENgbaArmIrSbc;
        case 7:  return ENgbaArmIrRsc;
        case 8:  return ENgbaArmIrTst;
        case 9:  return ENgbaArmIrTeq;
        case 10: return ENgbaArmIrCmp;
        case 11: return ENgbaArmIrCmn;
        case 12: return ENgbaArmIrOrr;
        case 13: return ENgbaArmIrMov;
        case 14: return ENgbaArmIrBic;
        case 15: return ENgbaArmIrMvn;
        default: return ENgbaArmIrInvalid;
        }
    }
}

CNgbaDynarecCodeCache::CNgbaDynarecCodeCache()
    : iBase(NULL), iCapacity(0), iUsed(0),
      iFlushedEnd(0), iCreated(EFalse)
{
}

CNgbaDynarecCodeCache::~CNgbaDynarecCodeCache()
{
    Close();
}

TInt CNgbaDynarecCodeCache::Create(TInt aCapacity)
{
    if (aCapacity < KArmInstructionSize ||
        (aCapacity & (KArmInstructionSize - 1)) != 0)
        return KErrArgument;

    Close();

    const TInt error = iChunk.CreateLocalCode(aCapacity, aCapacity);
    if (error != KErrNone)
        return error;

    iBase = iChunk.Base();
    if (iBase == NULL)
    {
        iChunk.Close();
        return KErrNoMemory;
    }

    iCapacity = aCapacity;
    iUsed = 0;
    iFlushedEnd = 0;
    iCreated = ETrue;
    return KErrNone;
}

void CNgbaDynarecCodeCache::Close()
{
    if (iCreated)
        iChunk.Close();

    iBase = NULL;
    iCapacity = 0;
    iUsed = 0;
    iFlushedEnd = 0;
    iCreated = EFalse;
}

void CNgbaDynarecCodeCache::Reset()
{
    if (!iCreated)
        return;

    iUsed = 0;
    iFlushedEnd = 0;
}

TInt CNgbaDynarecCodeCache::EmitArm(TUint32 aInstruction)
{
    if (!iCreated || iBase == NULL)
        return KErrNotReady;

    if ((iUsed & (KArmInstructionSize - 1)) != 0)
        return KErrCorrupt;

    if (iCapacity - iUsed < KArmInstructionSize)
        return KErrOverflow;

    TUint32* destination =
        reinterpret_cast<TUint32*>(iBase + iUsed);
    *destination = aInstruction;
    iUsed += KArmInstructionSize;
    return KErrNone;
}

TInt CNgbaDynarecCodeCache::Flush(TInt aOffset, TInt aLength)
{
    if (!iCreated || iBase == NULL)
        return KErrNotReady;

    if (aOffset < 0 || aLength <= 0 ||
        (aOffset & 3) != 0 || (aLength & 3) != 0)
        return KErrArgument;

    if (aOffset > iUsed || aLength > iUsed - aOffset)
        return KErrArgument;

    /*
     * Only expose a contiguous, flushed prefix of the code cache.
     * Flushing a later range before the gap would otherwise make
     * Address() incorrectly accept bytes that were never synchronized.
     */
    if (aOffset > iFlushedEnd)
        return KErrNotReady;

    TUint8* start = iBase + aOffset;
    TUint8* end = start + aLength;
    User::IMB_Range(start, end);

    const TInt flushedEnd = aOffset + aLength;
    if (flushedEnd > iFlushedEnd)
        iFlushedEnd = flushedEnd;

    return KErrNone;
}

TAny* CNgbaDynarecCodeCache::Address(TInt aOffset) const
{
    if (!iCreated || iBase == NULL ||
        aOffset < 0 || (aOffset & 3) != 0 ||
        aOffset >= iFlushedEnd)
        return NULL;

    return static_cast<TAny*>(iBase + aOffset);
}

TInt CNgbaDynarecCodeCache::Capacity() const
{
    return iCapacity;
}

TInt CNgbaDynarecCodeCache::Used() const
{
    return iUsed;
}

TInt NgbaDynarecDecodeArm(
    TUint32 aAddress,
    TUint32 aInstruction,
    TNgbaArmDecodedInstruction& aDecoded
)
{
    aDecoded.opcode = ENgbaArmIrInvalid;
    aDecoded.address = aAddress;
    aDecoded.raw = aInstruction;
    aDecoded.operand2 = aInstruction & 0xFFFu;
    aDecoded.condition = static_cast<TUint8>(aInstruction >> 28);
    aDecoded.rn = static_cast<TUint8>((aInstruction >> 16) & 15u);
    aDecoded.rd = static_cast<TUint8>((aInstruction >> 12) & 15u);
    aDecoded.immediate = (aInstruction & (1u << 25)) != 0;
    aDecoded.setFlags = (aInstruction & (1u << 20)) != 0;
    aDecoded.writesResult = EFalse;

    /*
     * Kondisi 0xF dan kelas selain data-processing tidak masuk IR
     * tahap awal. Branch, load/store, SWI, multiply, dan coprocessor
     * tetap dieksekusi interpreter.
     */
    if (aDecoded.condition == 15u)
        return ENgbaArmIrFallback;

    if ((aInstruction & 0x0C000000u) != 0)
        return ENgbaArmIrFallback;

    /*
     * Register-specified shift memiliki timing/semantik tambahan.
     * Tahan dulu di interpreter hingga backend menguji barrel shifter.
     */
    if (!aDecoded.immediate &&
        (aDecoded.operand2 & (1u << 4)) != 0)
        return ENgbaArmIrFallback;

    const TInt operation = (aInstruction >> 21) & 15;
    aDecoded.opcode = DecodeDataOpcode(operation);
    if (aDecoded.opcode == ENgbaArmIrInvalid)
        return ENgbaArmIrFallback;

    const TBool testOnly = (operation >= 8 && operation <= 11);
    aDecoded.writesResult = testOnly ? EFalse : ETrue;

    /*
     * PC sebagai operand/tujuan, serta operasi yang mengubah CPSR
     * melalui S-bit, belum aman untuk block IR awal.
     */
    if (aDecoded.rn == 15 ||
        (aDecoded.writesResult && aDecoded.rd == 15) ||
        aDecoded.setFlags)
    {
        return ENgbaArmIrFallback;
    }

    return ENgbaArmIrSupported;
}

TBool NgbaDynarecEvaluateOperand2(
    TUint32 aInstruction,
    const TUint32* aRegisters,
    TBool aCarryIn,
    TUint32& aResult,
    TBool& aCarryOut
)
{
    if (aRegisters == NULL)
        return EFalse;

    aCarryOut = aCarryIn;

    // Immediate operand: imm8 rotated right by an even number of bits.
    if (aInstruction & (1u << 25))
    {
        const TUint32 immediate = aInstruction & 0xFFu;
        const TInt rotate = static_cast<TInt>(
            ((aInstruction >> 8) & 15u) * 2u
        );

        if (rotate == 0)
        {
            aResult = immediate;
            return ETrue;
        }

        aResult = (immediate >> rotate) |
                  (immediate << (32 - rotate));
        aCarryOut = (aResult & 0x80000000u) != 0;
        return ETrue;
    }

    // Register operand with an immediate shift. Register-specified
    // shifts and Rm=PC are deliberately left to the interpreter.
    if (aInstruction & (1u << 4))
        return EFalse;

    const TInt rm = static_cast<TInt>(aInstruction & 15u);
    if (rm == 15)
        return EFalse;

    const TUint32 value = aRegisters[rm];
    const TInt shiftType = static_cast<TInt>((aInstruction >> 5) & 3u);
    const TInt amount = static_cast<TInt>((aInstruction >> 7) & 31u);

    if (amount == 0)
    {
        switch (shiftType)
        {
        case 0: // LSL #0: no shift.
            aResult = value;
            return ETrue;

        case 1: // LSR #0 means LSR #32.
            aResult = 0;
            aCarryOut = (value & 0x80000000u) != 0;
            return ETrue;

        case 2: // ASR #0 means ASR #32.
            aCarryOut = (value & 0x80000000u) != 0;
            aResult = aCarryOut ? 0xFFFFFFFFu : 0u;
            return ETrue;

        default: // ROR #0 is RRX.
            aResult = (aCarryIn ? 0x80000000u : 0u) | (value >> 1);
            aCarryOut = (value & 1u) != 0;
            return ETrue;
        }
    }

    switch (shiftType)
    {
    case 0: // LSL
        if (amount < 32)
        {
            aResult = value << amount;
            aCarryOut = ((value >> (32 - amount)) & 1u) != 0;
        }
        else if (amount == 32)
        {
            aResult = 0;
            aCarryOut = (value & 1u) != 0;
        }
        else
        {
            aResult = 0;
            aCarryOut = EFalse;
        }
        return ETrue;

    case 1: // LSR
        if (amount < 32)
        {
            aResult = value >> amount;
            aCarryOut = ((value >> (amount - 1)) & 1u) != 0;
        }
        else if (amount == 32)
        {
            aResult = 0;
            aCarryOut = (value & 0x80000000u) != 0;
        }
        else
        {
            aResult = 0;
            aCarryOut = EFalse;
        }
        return ETrue;

    case 2: // ASR
        if (amount >= 32)
        {
            aCarryOut = (value & 0x80000000u) != 0;
            aResult = aCarryOut ? 0xFFFFFFFFu : 0u;
        }
        else
        {
            // ASR carry is the last bit shifted out (bit amount-1),
            // not the sign bit. The sign bit controls sign extension.
            aCarryOut = ((value >> (amount - 1)) & 1u) != 0;
            const TBool negative = (value & 0x80000000u) != 0;
            aResult = value >> amount;
            if (negative)
                aResult |= ~(0xFFFFFFFFu >> amount);
        }
        return ETrue;

    default: // ROR
        {
            const TInt rotate = amount & 31;
            if (rotate == 0)
                aResult = value;
            else
                aResult = (value >> rotate) | (value << (32 - rotate));
            aCarryOut = (aResult & 0x80000000u) != 0;
            return ETrue;
        }
    }
}

TBool NgbaDynarecEvaluateCondition(
    TUint32 aCondition,
    TUint32 aNzcv,
    TBool& aPassed
)
{
    const TBool n = (aNzcv & 0x80000000u) != 0;
    const TBool z = (aNzcv & 0x40000000u) != 0;
    const TBool c = (aNzcv & 0x20000000u) != 0;
    const TBool v = (aNzcv & 0x10000000u) != 0;

    switch (aCondition)
    {
    case 0x0: aPassed = z; break;                 // EQ
    case 0x1: aPassed = !z; break;                // NE
    case 0x2: aPassed = c; break;                 // CS/HS
    case 0x3: aPassed = !c; break;                // CC/LO
    case 0x4: aPassed = n; break;                 // MI
    case 0x5: aPassed = !n; break;                // PL
    case 0x6: aPassed = v; break;                 // VS
    case 0x7: aPassed = !v; break;                // VC
    case 0x8: aPassed = c && !z; break;           // HI
    case 0x9: aPassed = !c || z; break;           // LS
    case 0xA: aPassed = n == v; break;            // GE
    case 0xB: aPassed = n != v; break;            // LT
    case 0xC: aPassed = !z && (n == v); break;    // GT
    case 0xD: aPassed = z || (n != v); break;     // LE
    case 0xE: aPassed = ETrue; break;             // AL
    default: aPassed = EFalse; return EFalse;     // 0xF is not a normal condition
    }
    return ETrue;
}

TBool NgbaDynarecEvaluateLogical(
    TUint32 aOpcode,
    TUint32 aLeft,
    TUint32 aRight,
    TBool aShifterCarry,
    TBool aOverflowIn,
    TUint32& aResult,
    TUint32& aNzcvOut
)
{
    switch (aOpcode)
    {
    case 0: aResult = aLeft & aRight; break;
    case 1: aResult = aLeft ^ aRight; break;
    // TST and TEQ calculate flags only; the evaluator returns the
    // calculated value for differential testing, not a register write.
    case 8: aResult = aLeft & aRight; break;
    case 9: aResult = aLeft ^ aRight; break;
    case 12: aResult = aLeft | aRight; break;
    case 13: aResult = aRight; break;
    case 14: aResult = aLeft & ~aRight; break;
    case 15: aResult = ~aRight; break;
    default: return EFalse;
    }
    aNzcvOut = (aResult & 0x80000000u) ? 0x80000000u : 0u;
    if (aResult == 0) aNzcvOut |= 0x40000000u;
    if (aShifterCarry) aNzcvOut |= 0x20000000u;
    if (aOverflowIn) aNzcvOut |= 0x10000000u;
    return ETrue;
}

TBool NgbaDynarecEvaluateArithmetic(
    TUint32 aOpcode,
    TUint32 aLeft,
    TUint32 aRight,
    TBool aCarryIn,
    TUint32& aResult,
    TUint32& aNzcvOut
)
{
    TUint32 left = aLeft;
    TUint32 right = aRight;
    TBool subtract = EFalse;
    TUint32 carryIn = 0;

    switch (aOpcode)
    {
    case 2: aResult = left - right; subtract = ETrue; break;
    case 3: aResult = right - left; left = aRight; right = aLeft; subtract = ETrue; break;
    case 4: aResult = left + right; break;
    case 5: carryIn = aCarryIn ? 1u : 0u; aResult = left + right + carryIn; break;
    case 6: carryIn = aCarryIn ? 0u : 1u; aResult = left - right - carryIn; subtract = ETrue; break;
    case 7: carryIn = aCarryIn ? 0u : 1u; aResult = right - left - carryIn; left = aRight; right = aLeft; subtract = ETrue; break;
    case 10: aResult = left - right; subtract = ETrue; break;
    case 11: aResult = left + right; break;
    default: return EFalse;
    }

    aNzcvOut = aResult & 0x80000000u ? 0x80000000u : 0u;
    if (aResult == 0) aNzcvOut |= 0x40000000u;
    if (subtract)
    {
        const TUint64 subtrahend = static_cast<TUint64>(right) + carryIn;
        if (static_cast<TUint64>(left) >= subtrahend) aNzcvOut |= 0x20000000u;
        const TInt64 signedResult = static_cast<TInt64>(static_cast<TInt32>(left)) -
            static_cast<TInt64>(static_cast<TInt32>(right)) - static_cast<TInt64>(carryIn);
        if (signedResult > 2147483647LL || signedResult < (-2147483647LL - 1LL))
            aNzcvOut |= 0x10000000u;
    }
    else
    {
        const TUint64 wide = static_cast<TUint64>(left) + right + carryIn;
        if (wide >> 32) aNzcvOut |= 0x20000000u;
        const TInt64 signedResult = static_cast<TInt64>(static_cast<TInt32>(left)) +
            static_cast<TInt64>(static_cast<TInt32>(right)) + static_cast<TInt64>(carryIn);
        if (signedResult > 2147483647LL || signedResult < (-2147483647LL - 1LL))
            aNzcvOut |= 0x10000000u;
    }
    return ETrue;
}

TBool NgbaDynarecArmEndsBlock(TUint32 aInstruction)
{
    /*
     * Branch, data-processing ke PC, load ke PC, SWI, dan kondisi
     * khusus diperlakukan sebagai batas blok konservatif.
     */
    if ((aInstruction >> 28) == 15u)
        return ETrue;

    if ((aInstruction & 0x0E000000u) == 0x0A000000u)
        return ETrue;

    if ((aInstruction & 0x0C000000u) == 0 &&
        ((aInstruction >> 12) & 15u) == 15u)
        return ETrue;

    if ((aInstruction & 0x0F000000u) == 0x0F000000u)
        return ETrue;

    return EFalse;
}


TInt NgbaDynarecBuildArmIrBlock(
    TUint32 aStartAddress,
    TInt aMaximumInstructions,
    TNgbaArmDecodedInstruction* aOutput,
    TInt aOutputCapacity
)
{
    if (!NgbaMemoryReady())
        return KErrNotReady;

    if (aOutput == NULL ||
        aMaximumInstructions <= 0 ||
        aOutputCapacity <= 0 ||
        (aStartAddress & 3u) != 0)
        return KErrArgument;

    TInt limit = aMaximumInstructions;
    if (limit > aOutputCapacity)
        limit = aOutputCapacity;

    TInt count = 0;
    TUint32 address = aStartAddress;

    while (count < limit)
    {
        const TUint32 instruction = NgbaMemoryRead32(address);

        /*
         * Jangan masukkan branch, SWI, load/store, atau instruksi
         * yang belum didukung. Instruksi tersebut tetap dijalankan
         * oleh interpreter pada dispatcher tahap integrasi.
         */
        if (NgbaDynarecArmEndsBlock(instruction))
            break;

        TNgbaArmDecodedInstruction decoded;
        const TInt status = NgbaDynarecDecodeArm(
            address,
            instruction,
            decoded
        );

        if (status != ENgbaArmIrSupported)
            break;

        aOutput[count] = decoded;
        ++count;
        address += 4u;
    }

    if (count == 0)
        return KErrNotSupported;

    return count;
}

TInt NgbaDynarecDecoderSelfTestLastStage()
{
    return gNgbaDynarecDecoderSelfTestStage;
}

TInt NgbaDynarecRunDecoderSelfTests()
{
    gNgbaDynarecDecoderSelfTestStage = 1;
    TNgbaArmDecodedInstruction decoded;

    gNgbaDynarecDecoderSelfTestStage = 2;
    // MOV r0, #1
    if (NgbaDynarecDecodeArm(
            0x08000000u, 0xE3A00001u, decoded) != ENgbaArmIrSupported)
        return KErrCorrupt;
    if (decoded.opcode != ENgbaArmIrMov ||
        decoded.rd != 0 || decoded.operand2 != 1u ||
        decoded.condition != 14u || decoded.setFlags)
        return KErrCorrupt;

    gNgbaDynarecDecoderSelfTestStage = 3;
    // ADD r1, r0, #2
    if (NgbaDynarecDecodeArm(
            0x08000004u, 0xE2801002u, decoded) != ENgbaArmIrSupported)
        return KErrCorrupt;
    if (decoded.opcode != ENgbaArmIrAdd ||
        decoded.rn != 0 || decoded.rd != 1)
        return KErrCorrupt;

    gNgbaDynarecDecoderSelfTestStage = 4;
    // CMP r0, #3 must remain interpreter fallback (flags).
    if (NgbaDynarecDecodeArm(
            0x08000008u, 0xE3500003u, decoded) != ENgbaArmIrFallback)
        return KErrCorrupt;

    gNgbaDynarecDecoderSelfTestStage = 5;
    // LDR r0, [r1] is not data-processing IR.
    if (NgbaDynarecDecodeArm(
            0x0800000Cu, 0xE5910000u, decoded) != ENgbaArmIrFallback)
        return KErrCorrupt;

    gNgbaDynarecDecoderSelfTestStage = 6;
    // ARM immediate rotation: MOV r0, #0x80000000 (ROR #2 of 2).
    TUint32 registers[16] = { 0 };
    TUint32 operandResult = 0;
    TBool operandCarry = EFalse;
    if (!NgbaDynarecEvaluateOperand2(
            0xE3A00102u, registers, EFalse,
            operandResult, operandCarry) ||
        operandResult != 0x80000000u || !operandCarry)
        return KErrCorrupt;

    gNgbaDynarecDecoderSelfTestStage = 7;
    // LSL #0 preserves both the value and incoming carry.
    registers[1] = 0x12345678u;
    if (!NgbaDynarecEvaluateOperand2(
            0xE1A00001u, registers, ETrue,
            operandResult, operandCarry) ||
        operandResult != 0x12345678u || !operandCarry)
        return KErrCorrupt;

    gNgbaDynarecDecoderSelfTestStage = 8;
    // RRX inserts carry into bit 31 and exports bit 0.
    if (!NgbaDynarecEvaluateOperand2(
            0xE1A00061u, registers, ETrue,
            operandResult, operandCarry) ||
        operandResult != 0x891A2B3Cu || operandCarry)
        return KErrCorrupt;

    gNgbaDynarecDecoderSelfTestStage = 9;
    // Differential tests against the interpreter's own ARM7TDMI
    gNgbaDynarecDecoderSelfTestStage = 10;
    // barrel-shifter implementation. Keep the generated patterns
    gNgbaDynarecDecoderSelfTestStage = 11;
    // deterministic so failures are reproducible on the target phone.
    TNgbaCpuState referenceCpu;
    NgbaCpuReset(referenceCpu);

    const TUint32 testValues[] =
    {
        0x00000000u, 0x00000001u, 0x00000003u,
        0x7FFFFFFFu, 0x80000000u, 0x80000001u,
        0xFFFFFFFFu, 0x12345678u, 0x89ABCDEFu,
        0x55555555u, 0xAAAAAAAAu, 0xF000000Fu
    };

    for (TInt v = 0; v < 12; ++v)
        referenceCpu.r[v] = testValues[v];

    for (TInt carryIndex = 0; carryIndex < 2; ++carryIndex)
    {
        const TBool carryIn = carryIndex ? ETrue : EFalse;
        referenceCpu.cpsr = carryIn ? 0x2000001Fu : 0x0000001Fu;

        // All 4096 immediate combinations: imm8 x rotate x carry.
        for (TInt rotate = 0; rotate < 16; ++rotate)
        {
            for (TInt imm = 0; imm < 256; ++imm)
            {
                const TUint32 instruction =
                    0xE0000000u | (1u << 25) |
                    (static_cast<TUint32>(rotate) << 8) |
                    static_cast<TUint32>(imm);
                TBool referenceCarry = EFalse;
                TBool dynarecCarry = EFalse;
                const TUint32 referenceResult =
                    NgbaCpuEvaluateOperand2ForTest(
                        referenceCpu, instruction, 0x08000000u,
                        referenceCarry
                    );

                if (!NgbaDynarecEvaluateOperand2(
                        instruction, referenceCpu.r, carryIn,
                        operandResult, dynarecCarry) ||
                    operandResult != referenceResult ||
                    dynarecCarry != referenceCarry)
                    return KErrCorrupt;
            }
        }

        // Immediate LSL/LSR/ASR/ROR, including zero and boundary
        // amounts, against a range of signed/unsigned bit patterns.
        for (TInt valueIndex = 0; valueIndex < 12; ++valueIndex)
        {
            for (TInt shiftType = 0; shiftType < 4; ++shiftType)
            {
                for (TInt amount = 0; amount < 32; ++amount)
                {
                    const TUint32 instruction =
                        0xE0000000u |
                        (static_cast<TUint32>(amount) << 7) |
                        (static_cast<TUint32>(shiftType) << 5) |
                        static_cast<TUint32>(valueIndex);
                    TBool referenceCarry = EFalse;
                    TBool dynarecCarry = EFalse;
                    const TUint32 referenceResult =
                        NgbaCpuEvaluateOperand2ForTest(
                            referenceCpu, instruction, 0x08000000u,
                            referenceCarry
                        );

                    gNgbaDynarecDecoderSelfTestStage =
                        110000 + carryIndex * 10000 +
                        valueIndex * 1000 + shiftType * 100 + amount;
                    if (!NgbaDynarecEvaluateOperand2(
                            instruction, referenceCpu.r, carryIn,
                            operandResult, dynarecCarry) ||
                        operandResult != referenceResult ||
                        dynarecCarry != referenceCarry)
                        return KErrCorrupt;
                }
            }
        }

        // Register-specified shifts are checked against the interpreter
        // reference at zero, one, word-boundary, and large 8-bit amounts.
        // They remain decoder fallback until a native execution backend
        // has passed these semantic checks.
        const TInt registerShiftAmounts[] = { 0, 1, 31, 32, 33, 255 };
        for (TInt valueIndex = 0; valueIndex < 12; ++valueIndex)
        {
            for (TInt shiftType = 0; shiftType < 4; ++shiftType)
            {
                for (TInt amountIndex = 0; amountIndex < 6; ++amountIndex)
                {
                    const TInt amount = registerShiftAmounts[amountIndex];
                    referenceCpu.r[12] = static_cast<TUint32>(amount);

                    const TUint32 instruction =
                        0xE00C0010u |
                        (static_cast<TUint32>(shiftType) << 5) |
                        static_cast<TUint32>(valueIndex);

                    TBool referenceCarry = EFalse;
                    const TUint32 referenceResult =
                        NgbaCpuEvaluateOperand2ForTest(
                            referenceCpu, instruction, 0x08000000u,
                            referenceCarry
                        );

                    // The conservative Dynarec evaluator intentionally
                    // declines register-specified shifts at this stage.
                    gNgbaDynarecDecoderSelfTestStage =
                        200000 + carryIndex * 10000 +
                        valueIndex * 1000 + shiftType * 100 + amountIndex;
                    if (NgbaDynarecEvaluateOperand2(
                            instruction, referenceCpu.r, carryIn,
                            operandResult, operandCarry))
                        return KErrCorrupt;

                    // Execute MOVS through the production interpreter path
                    // and compare its register/flags with the Operand2 oracle.
                    TNgbaCpuState executionCpu;
                    for (TInt reg = 0; reg < 16; ++reg)
                        executionCpu.r[reg] = referenceCpu.r[reg];
                    executionCpu.cpsr =
                        (carryIn ? 0x20000000u : 0u) | 0x1000001Fu;
                    executionCpu.thumb = EFalse;
                    executionCpu.halted = EFalse;
                    executionCpu.cycles = 0;
                    executionCpu.lastAddress = 0;
                    executionCpu.lastOpcode = 0;
                    executionCpu.lastInstructionSize = 0;

                    const TUint32 movsInstruction =
                        0xE1B02C10u |
                        (static_cast<TUint32>(shiftType) << 5) |
                        static_cast<TUint32>(valueIndex);
                    if (NgbaCpuExecuteArmForTest(
                            executionCpu, movsInstruction,
                            0x08000000u) != ENgbaCpuOk)
                        return KErrCorrupt;

                    const TUint32 expectedFlags =
                        (referenceResult & 0x80000000u) |
                        (referenceResult == 0 ? 0x40000000u : 0u) |
                        (referenceCarry ? 0x20000000u : 0u) |
                        0x10000000u;
                    if (executionCpu.r[2] != referenceResult ||
                        (executionCpu.cpsr & 0xF0000000u) != expectedFlags)
                        return KErrCorrupt;

                    for (TInt reg = 0; reg < 16; ++reg)
                    {
                        if (reg != 2 &&
                            executionCpu.r[reg] != referenceCpu.r[reg])
                            return KErrCorrupt;
                    }
                }
            }
        }

        // Every register-specified shift remains an explicit decoder fallback.
        for (TInt shiftType = 0; shiftType < 4; ++shiftType)
        {
            const TUint32 instruction =
                0xE00C0010u |
                (static_cast<TUint32>(shiftType) << 5);
            if (NgbaDynarecDecodeArm(
                    0x08000010u, instruction, decoded) != ENgbaArmIrFallback)
                return KErrCorrupt;
        }
    }

    gNgbaDynarecDecoderSelfTestStage = 12;
    // Differential arithmetic tests: ADD, SUB, ADC, SBC, reverse forms,
    gNgbaDynarecDecoderSelfTestStage = 13;
    // CMP and CMN. Compare both result and NZCV against the interpreter.
    const TUint32 arithmeticOpcodes[] = { 2u, 3u, 4u, 5u, 6u, 7u, 10u, 11u };
    for (TInt carryIndex = 0; carryIndex < 2; ++carryIndex)
    {
        const TBool carryIn = carryIndex ? ETrue : EFalse;
        for (TInt opIndex = 0; opIndex < 8; ++opIndex)
        {
            for (TInt leftIndex = 0; leftIndex < 12; ++leftIndex)
            {
                for (TInt rightIndex = 0; rightIndex < 12; ++rightIndex)
                {
                    const TUint32 opcode = arithmeticOpcodes[opIndex];
                    const TUint32 left = testValues[leftIndex];
                    const TUint32 right = testValues[rightIndex];
                    TUint32 referenceFlags = 0;
                    TUint32 dynarecFlags = 0;
                    const TUint32 referenceResult =
                        NgbaCpuEvaluateArithmeticForTest(
                            opcode, left, right, carryIn, referenceFlags
                        );
                    if (!NgbaDynarecEvaluateArithmetic(
                            opcode, left, right, carryIn,
                            operandResult, dynarecFlags) ||
                        operandResult != referenceResult ||
                        dynarecFlags != referenceFlags)
                        return KErrCorrupt;
                }
            }
        }
    }

    gNgbaDynarecDecoderSelfTestStage = 14;
    // Differential tests for AND/EOR/TST/TEQ/ORR/MOV/BIC/MVN.
    gNgbaDynarecDecoderSelfTestStage = 15;
    // TST and TEQ update flags only (no destination register write).
    gNgbaDynarecDecoderSelfTestStage = 16;
    // All logical operations take C from Operand2 and preserve incoming V.
    const TUint32 logicalOpcodes[] = { 0u, 1u, 8u, 9u, 12u, 13u, 14u, 15u };
    for (TInt carryIndex = 0; carryIndex < 2; ++carryIndex)
    {
        for (TInt overflowIndex = 0; overflowIndex < 2; ++overflowIndex)
        {
            for (TInt opIndex = 0; opIndex < 8; ++opIndex)
            {
                for (TInt leftIndex = 0; leftIndex < 12; ++leftIndex)
                {
                    for (TInt rightIndex = 0; rightIndex < 12; ++rightIndex)
                    {
                        const TUint32 opcode = logicalOpcodes[opIndex];
                        const TUint32 left = testValues[leftIndex];
                        const TUint32 right = testValues[rightIndex];
                        const TBool shifterCarry = carryIndex ? ETrue : EFalse;
                        const TBool overflowIn = overflowIndex ? ETrue : EFalse;
                        TUint32 referenceFlags = 0;
                        TUint32 dynarecFlags = 0;
                        const TUint32 referenceResult =
                            NgbaCpuEvaluateLogicalForTest(
                                opcode, left, right, shifterCarry,
                                overflowIn, referenceFlags
                            );
                        if (!NgbaDynarecEvaluateLogical(
                                opcode, left, right, shifterCarry,
                                overflowIn, operandResult, dynarecFlags) ||
                            operandResult != referenceResult ||
                            dynarecFlags != referenceFlags)
                            return KErrCorrupt;
                    }
                }
            }
        }
    }

    gNgbaDynarecDecoderSelfTestStage = 17;
    // Differentially test all 15 ordinary ARM conditions over every
    gNgbaDynarecDecoderSelfTestStage = 18;
    // possible NZCV bit pattern against the interpreter condition helper.
    for (TInt flags = 0; flags < 16; ++flags)
    {
        const TUint32 nzcv =
            ((flags & 8) ? 0x80000000u : 0u) |
            ((flags & 4) ? 0x40000000u : 0u) |
            ((flags & 2) ? 0x20000000u : 0u) |
            ((flags & 1) ? 0x10000000u : 0u);
        for (TInt condition = 0; condition < 15; ++condition)
        {
            TBool referencePassed = EFalse;
            TBool dynarecPassed = EFalse;
            referenceCpu.cpsr = nzcv | 0x1Fu;
            referencePassed = NgbaCpuConditionPassedForTest(
                referenceCpu.cpsr, static_cast<TUint32>(condition)
            );
            if (!NgbaDynarecEvaluateCondition(
                    static_cast<TUint32>(condition), nzcv,
                    dynarecPassed) ||
                dynarecPassed != referencePassed)
                return KErrCorrupt;
        }
    }

    gNgbaDynarecDecoderSelfTestStage = 19;
    // Exercise condition gating through the real interpreter ExecuteArm path.
    gNgbaDynarecDecoderSelfTestStage = 20;
    // MOV r2, #0x5A is memory-free and must leave every CPU field unchanged
    gNgbaDynarecDecoderSelfTestStage = 21;
    // when its condition fails; when it passes, only r2 changes.
    for (TInt flags = 0; flags < 16; ++flags)
    {
        const TUint32 nzcv =
            ((flags & 8) ? 0x80000000u : 0u) |
            ((flags & 4) ? 0x40000000u : 0u) |
            ((flags & 2) ? 0x20000000u : 0u) |
            ((flags & 1) ? 0x10000000u : 0u);
        for (TInt condition = 0; condition < 15; ++condition)
        {
            TNgbaCpuState gatedCpu;
            // Initialize this local test state directly; do not reset the
            // interpreter's shared banked-register storage during self-tests.
            for (TInt reg = 0; reg < 16; ++reg)
                gatedCpu.r[reg] = 0x10203040u + static_cast<TUint32>(reg * 0x01010101u);
            gatedCpu.cpsr = nzcv | 0x1Fu;
            gatedCpu.thumb = EFalse;
            gatedCpu.halted = EFalse;
            gatedCpu.cycles = 0x1234u;
            gatedCpu.lastAddress = 0x08001234u;
            gatedCpu.lastOpcode = 0xA5A5A5A5u;
            gatedCpu.lastInstructionSize = 4u;

            TUint32 beforeRegisters[16];
            for (TInt reg = 0; reg < 16; ++reg)
                beforeRegisters[reg] = gatedCpu.r[reg];
            const TUint32 beforeCpsr = gatedCpu.cpsr;
            const TBool beforeThumb = gatedCpu.thumb;
            const TBool beforeHalted = gatedCpu.halted;
            const TUint32 beforeCycles = gatedCpu.cycles;
            const TUint32 beforeLastAddress = gatedCpu.lastAddress;
            const TUint32 beforeLastOpcode = gatedCpu.lastOpcode;
            const TUint8 beforeLastSize = gatedCpu.lastInstructionSize;
            const TBool shouldExecute = NgbaCpuConditionPassedForTest(
                beforeCpsr, static_cast<TUint32>(condition)
            );
            const TUint32 instruction =
                (static_cast<TUint32>(condition) << 28) | 0x03A0205Au;

            if (NgbaCpuExecuteArmForTest(
                    gatedCpu, instruction, 0x08000000u) != ENgbaCpuOk)
                return KErrCorrupt;

            if (shouldExecute)
            {
                if (gatedCpu.r[2] != 0x5Au ||
                    gatedCpu.cpsr != beforeCpsr ||
                    gatedCpu.thumb != beforeThumb ||
                    gatedCpu.halted != beforeHalted ||
                    gatedCpu.cycles != beforeCycles ||
                    gatedCpu.lastAddress != beforeLastAddress ||
                    gatedCpu.lastOpcode != beforeLastOpcode ||
                    gatedCpu.lastInstructionSize != beforeLastSize)
                    return KErrCorrupt;
                for (TInt reg = 0; reg < 16; ++reg)
                    if (reg != 2 && gatedCpu.r[reg] != beforeRegisters[reg])
                        return KErrCorrupt;
            }
            else
            {
                for (TInt reg = 0; reg < 16; ++reg)
                    if (gatedCpu.r[reg] != beforeRegisters[reg])
                        return KErrCorrupt;
                if (gatedCpu.cpsr != beforeCpsr ||
                    gatedCpu.thumb != beforeThumb ||
                    gatedCpu.halted != beforeHalted ||
                    gatedCpu.cycles != beforeCycles ||
                    gatedCpu.lastAddress != beforeLastAddress ||
                    gatedCpu.lastOpcode != beforeLastOpcode ||
                    gatedCpu.lastInstructionSize != beforeLastSize)
                    return KErrCorrupt;
            }
        }
    }

    gNgbaDynarecDecoderSelfTestStage = 22;
    // Conditional arithmetic integration through the production interpreter.
    gNgbaDynarecDecoderSelfTestStage = 23;
    // ADDS, SUBS, ADCS and CMP exercise result/flag updates; a failed condition
    gNgbaDynarecDecoderSelfTestStage = 24;
    // must leave every CPU field untouched.
    struct TConditionalArithmeticCase
    {
        TUint32 instruction;
        TUint32 opcode;
        TUint32 left;
        TUint32 right;
        TBool usesCarry;
        TBool writesResult;
        TInt destination;
    };
    const TConditionalArithmeticCase arithmeticCases[] =
    {
        { 0x02902003u, 4u, 0x7FFFFFFFu, 3u, EFalse, ETrue, 2 }, // ADDS r2,r0,#3
        { 0x02503001u, 2u, 0x80000000u, 1u, EFalse, ETrue, 3 }, // SUBS r3,r0,#1
        { 0x02B04002u, 5u, 0xFFFFFFFFu, 2u, ETrue,  ETrue, 4 }, // ADCS r4,r0,#2
        { 0x03500003u, 10u,0x80000000u, 3u, EFalse, EFalse, 0 }  // CMP r0,#3
    };
    for (TInt caseIndex = 0; caseIndex < 4; ++caseIndex)
    {
        const TConditionalArithmeticCase& testCase = arithmeticCases[caseIndex];
        for (TInt flags = 0; flags < 16; ++flags)
        {
            const TUint32 nzcv =
                ((flags & 8) ? 0x80000000u : 0u) |
                ((flags & 4) ? 0x40000000u : 0u) |
                ((flags & 2) ? 0x20000000u : 0u) |
                ((flags & 1) ? 0x10000000u : 0u);
            for (TInt condition = 0; condition < 15; ++condition)
            {
                TNgbaCpuState gatedCpu;
                for (TInt reg = 0; reg < 16; ++reg)
                    gatedCpu.r[reg] = 0x31415926u + static_cast<TUint32>(reg * 0x01020304u);
                gatedCpu.r[0] = testCase.left;
                gatedCpu.cpsr = nzcv | 0x1Fu;
                gatedCpu.thumb = EFalse;
                gatedCpu.halted = EFalse;
                gatedCpu.cycles = 0x2345u;
                gatedCpu.lastAddress = 0x08005678u;
                gatedCpu.lastOpcode = 0x5A5A5A5Au;
                gatedCpu.lastInstructionSize = 4u;

                TUint32 beforeRegisters[16];
                for (TInt reg = 0; reg < 16; ++reg)
                    beforeRegisters[reg] = gatedCpu.r[reg];
                const TUint32 beforeCpsr = gatedCpu.cpsr;
                const TBool beforeThumb = gatedCpu.thumb;
                const TBool beforeHalted = gatedCpu.halted;
                const TUint32 beforeCycles = gatedCpu.cycles;
                const TUint32 beforeLastAddress = gatedCpu.lastAddress;
                const TUint32 beforeLastOpcode = gatedCpu.lastOpcode;
                const TUint8 beforeLastSize = gatedCpu.lastInstructionSize;
                const TBool shouldExecute = NgbaCpuConditionPassedForTest(
                    beforeCpsr, static_cast<TUint32>(condition)
                );
                const TUint32 instruction =
                    (static_cast<TUint32>(condition) << 28) |
                    (testCase.instruction & 0x0FFFFFFFu);

                TUint32 expectedFlags = 0;
                TUint32 expectedResult = 0;
                if (!NgbaDynarecEvaluateArithmetic(
                        testCase.opcode, testCase.left, testCase.right,
                        testCase.usesCarry ? ((nzcv & 0x20000000u) != 0) : EFalse,
                        expectedResult, expectedFlags))
                    return KErrCorrupt;

                if (NgbaCpuExecuteArmForTest(
                        gatedCpu, instruction, 0x08000000u) != ENgbaCpuOk)
                    return KErrCorrupt;

                if (!shouldExecute)
                {
                    for (TInt reg = 0; reg < 16; ++reg)
                        if (gatedCpu.r[reg] != beforeRegisters[reg])
                            return KErrCorrupt;
                    if (gatedCpu.cpsr != beforeCpsr ||
                        gatedCpu.thumb != beforeThumb ||
                        gatedCpu.halted != beforeHalted ||
                        gatedCpu.cycles != beforeCycles ||
                        gatedCpu.lastAddress != beforeLastAddress ||
                        gatedCpu.lastOpcode != beforeLastOpcode ||
                        gatedCpu.lastInstructionSize != beforeLastSize)
                        return KErrCorrupt;
                }
                else
                {
                    if (testCase.writesResult)
                    {
                        if (gatedCpu.r[testCase.destination] != expectedResult)
                            return KErrCorrupt;
                    }
                    for (TInt reg = 0; reg < 16; ++reg)
                    {
                        if ((!testCase.writesResult || reg != testCase.destination) &&
                            gatedCpu.r[reg] != beforeRegisters[reg])
                            return KErrCorrupt;
                    }
                    if (gatedCpu.cpsr !=
                            ((beforeCpsr & 0x0FFFFFFFu) | expectedFlags) ||
                        gatedCpu.thumb != beforeThumb ||
                        gatedCpu.halted != beforeHalted ||
                        gatedCpu.cycles != beforeCycles ||
                        gatedCpu.lastAddress != beforeLastAddress ||
                        gatedCpu.lastOpcode != beforeLastOpcode ||
                        gatedCpu.lastInstructionSize != beforeLastSize)
                        return KErrCorrupt;
                }
            }
        }
    }

    gNgbaDynarecDecoderSelfTestStage = 25;
    // Conditional logical integration through the production interpreter.
    gNgbaDynarecDecoderSelfTestStage = 26;
    // ANDS, EORS, ORRS, MOVS, TST and TEQ verify result/flag behavior.
    struct TConditionalLogicalCase
    {
        TUint32 instruction;
        TUint32 opcode;
        TUint32 left;
        TUint32 right;
        TBool writesResult;
        TInt destination;
    };
    const TConditionalLogicalCase logicalCases[] =
    {
        { 0x0210200Fu, 0u,  0xA5A500F0u, 0x0Fu, ETrue,  2 }, // ANDS r2,r0,#15
        { 0x0330300Fu, 1u,  0xA5A500F0u, 0x0Fu, ETrue,  3 }, // EORS r3,r0,#15
        { 0x0390400Fu, 12u, 0xA5A500F0u, 0x0Fu, ETrue,  4 }, // ORRS r4,r0,#15
        { 0x03B0500Fu, 13u, 0u,           0x0Fu, ETrue,  5 }, // MOVS r5,#15
        { 0x0310000Fu, 8u,  0xA5A500F0u, 0x0Fu, EFalse, 0 }, // TST r0,#15
        { 0x0330000Fu, 9u,  0xA5A500F0u, 0x0Fu, EFalse, 0 }  // TEQ r0,#15
    };
    for (TInt caseIndex = 0; caseIndex < 6; ++caseIndex)
    {
        const TConditionalLogicalCase& testCase = logicalCases[caseIndex];
        for (TInt flags = 0; flags < 16; ++flags)
        {
            const TUint32 nzcv =
                ((flags & 8) ? 0x80000000u : 0u) |
                ((flags & 4) ? 0x40000000u : 0u) |
                ((flags & 2) ? 0x20000000u : 0u) |
                ((flags & 1) ? 0x10000000u : 0u);
            for (TInt condition = 0; condition < 15; ++condition)
            {
                TNgbaCpuState gatedCpu;
                for (TInt reg = 0; reg < 16; ++reg)
                    gatedCpu.r[reg] = 0x27182818u + static_cast<TUint32>(reg * 0x01010101u);
                gatedCpu.r[0] = testCase.left;
                gatedCpu.cpsr = nzcv | 0x1Fu;
                gatedCpu.thumb = EFalse;
                gatedCpu.halted = EFalse;
                gatedCpu.cycles = 0x3456u;
                gatedCpu.lastAddress = 0x08006789u;
                gatedCpu.lastOpcode = 0x6B6B6B6Bu;
                gatedCpu.lastInstructionSize = 4u;

                TUint32 beforeRegisters[16];
                for (TInt reg = 0; reg < 16; ++reg)
                    beforeRegisters[reg] = gatedCpu.r[reg];
                const TUint32 beforeCpsr = gatedCpu.cpsr;
                const TBool beforeThumb = gatedCpu.thumb;
                const TBool beforeHalted = gatedCpu.halted;
                const TUint32 beforeCycles = gatedCpu.cycles;
                const TUint32 beforeLastAddress = gatedCpu.lastAddress;
                const TUint32 beforeLastOpcode = gatedCpu.lastOpcode;
                const TUint8 beforeLastSize = gatedCpu.lastInstructionSize;
                const TBool shouldExecute = NgbaCpuConditionPassedForTest(
                    beforeCpsr, static_cast<TUint32>(condition)
                );
                const TUint32 instruction =
                    (static_cast<TUint32>(condition) << 28) |
                    (testCase.instruction & 0x0FFFFFFFu);

                TUint32 referenceFlags = 0;
                TUint32 dynarecFlags = 0;
                TUint32 expectedResult = 0;
                const TUint32 referenceResult = NgbaCpuEvaluateLogicalForTest(
                    testCase.opcode, testCase.left, testCase.right,
                    (nzcv & 0x20000000u) != 0,
                    (nzcv & 0x10000000u) != 0,
                    referenceFlags
                );

                // The immediate is unrotated (#15), so shifter carry is
                // preserved from CPSR.C for every tested NZCV combination.
                if (!NgbaDynarecEvaluateLogical(
                        testCase.opcode, testCase.left, testCase.right,
                        (nzcv & 0x20000000u) != 0,
                        (nzcv & 0x10000000u) != 0,
                        expectedResult, dynarecFlags) ||
                    expectedResult != referenceResult ||
                    dynarecFlags != referenceFlags)
                    return KErrCorrupt;

                if (NgbaCpuExecuteArmForTest(
                        gatedCpu, instruction, 0x08000000u) != ENgbaCpuOk)
                    return KErrCorrupt;

                if (!shouldExecute)
                {
                    for (TInt reg = 0; reg < 16; ++reg)
                        if (gatedCpu.r[reg] != beforeRegisters[reg])
                            return KErrCorrupt;
                    if (gatedCpu.cpsr != beforeCpsr ||
                        gatedCpu.thumb != beforeThumb ||
                        gatedCpu.halted != beforeHalted ||
                        gatedCpu.cycles != beforeCycles ||
                        gatedCpu.lastAddress != beforeLastAddress ||
                        gatedCpu.lastOpcode != beforeLastOpcode ||
                        gatedCpu.lastInstructionSize != beforeLastSize)
                        return KErrCorrupt;
                }
                else
                {
                    if (testCase.writesResult &&
                        gatedCpu.r[testCase.destination] != expectedResult)
                        return KErrCorrupt;
                    for (TInt reg = 0; reg < 16; ++reg)
                    {
                        if ((!testCase.writesResult || reg != testCase.destination) &&
                            gatedCpu.r[reg] != beforeRegisters[reg])
                            return KErrCorrupt;
                    }
                    if (gatedCpu.cpsr !=
                            ((beforeCpsr & 0x0FFFFFFFu) | referenceFlags) ||
                        gatedCpu.thumb != beforeThumb ||
                        gatedCpu.halted != beforeHalted ||
                        gatedCpu.cycles != beforeCycles ||
                        gatedCpu.lastAddress != beforeLastAddress ||
                        gatedCpu.lastOpcode != beforeLastOpcode ||
                        gatedCpu.lastInstructionSize != beforeLastSize)
                        return KErrCorrupt;
                }
            }
        }
    }

    gNgbaDynarecDecoderSelfTestStage = 27;
    // Conditional shifted-register MOVS integration through the interpreter.
    gNgbaDynarecDecoderSelfTestStage = 28;
    // Covers LSL, LSR #32, ASR #32 and ROR #8 operand2 semantics.
    struct TConditionalShiftCase
    {
        TUint32 instruction;
        TUint32 source;
        TUint32 expectedResult;
    };
    const TConditionalShiftCase shiftCases[] =
    {
        { 0xE1B02181u, 0x81234567u, 0x091A2B38u }, // MOVS r2,r1,LSL #3
        { 0xE1B02021u, 0x81234567u, 0x00000000u }, // MOVS r2,r1,LSR #32
        { 0xE1B02041u, 0x81234567u, 0xFFFFFFFFu }, // MOVS r2,r1,ASR #32
        { 0xE1B02461u, 0x81234567u, 0x67812345u }  // MOVS r2,r1,ROR #8
    };
    for (TInt caseIndex = 0; caseIndex < 4; ++caseIndex)
    {
        const TConditionalShiftCase& testCase = shiftCases[caseIndex];
        for (TInt flags = 0; flags < 16; ++flags)
        {
            const TUint32 nzcv =
                ((flags & 8) ? 0x80000000u : 0u) |
                ((flags & 4) ? 0x40000000u : 0u) |
                ((flags & 2) ? 0x20000000u : 0u) |
                ((flags & 1) ? 0x10000000u : 0u);
            for (TInt condition = 0; condition < 15; ++condition)
            {
                TNgbaCpuState gatedCpu;
                for (TInt reg = 0; reg < 16; ++reg)
                    gatedCpu.r[reg] = 0x10293847u + static_cast<TUint32>(reg * 0x01030507u);
                gatedCpu.r[1] = testCase.source;
                gatedCpu.cpsr = nzcv | 0x1Fu;
                gatedCpu.thumb = EFalse;
                gatedCpu.halted = EFalse;
                gatedCpu.cycles = 0x4567u;
                gatedCpu.lastAddress = 0x0800789Au;
                gatedCpu.lastOpcode = 0x7C7C7C7Cu;
                gatedCpu.lastInstructionSize = 4u;

                TUint32 beforeRegisters[16];
                for (TInt reg = 0; reg < 16; ++reg)
                    beforeRegisters[reg] = gatedCpu.r[reg];
                const TUint32 beforeCpsr = gatedCpu.cpsr;
                const TBool beforeThumb = gatedCpu.thumb;
                const TBool beforeHalted = gatedCpu.halted;
                const TUint32 beforeCycles = gatedCpu.cycles;
                const TUint32 beforeLastAddress = gatedCpu.lastAddress;
                const TUint32 beforeLastOpcode = gatedCpu.lastOpcode;
                const TUint8 beforeLastSize = gatedCpu.lastInstructionSize;
                const TBool shouldExecute = NgbaCpuConditionPassedForTest(
                    beforeCpsr, static_cast<TUint32>(condition)
                );
                const TUint32 instruction =
                    (static_cast<TUint32>(condition) << 28) |
                    (testCase.instruction & 0x0FFFFFFFu);

                TBool referenceCarry = EFalse;
                const TUint32 referenceOperand =
                    NgbaCpuEvaluateOperand2ForTest(
                        gatedCpu, instruction, 0x08000000u, referenceCarry
                    );
                TUint32 dynarecOperand = 0;
                TBool dynarecCarry = EFalse;
                if (!NgbaDynarecEvaluateOperand2(
                        instruction, gatedCpu.r,
                        (nzcv & 0x20000000u) != 0,
                        dynarecOperand, dynarecCarry) ||
                    dynarecOperand != referenceOperand ||
                    dynarecCarry != referenceCarry ||
                    dynarecOperand != testCase.expectedResult)
                    return KErrCorrupt;

                TUint32 referenceFlags = 0;
                TUint32 dynarecFlags = 0;
                TUint32 dynarecResult = 0;
                const TUint32 referenceResult = NgbaCpuEvaluateLogicalForTest(
                    13u, 0u, referenceOperand, referenceCarry,
                    (nzcv & 0x10000000u) != 0, referenceFlags
                );
                if (!NgbaDynarecEvaluateLogical(
                        13u, 0u, dynarecOperand, dynarecCarry,
                        (nzcv & 0x10000000u) != 0,
                        dynarecResult, dynarecFlags) ||
                    dynarecResult != referenceResult ||
                    dynarecFlags != referenceFlags)
                    return KErrCorrupt;

                if (NgbaCpuExecuteArmForTest(
                        gatedCpu, instruction, 0x08000000u) != ENgbaCpuOk)
                    return KErrCorrupt;

                if (!shouldExecute)
                {
                    for (TInt reg = 0; reg < 16; ++reg)
                        if (gatedCpu.r[reg] != beforeRegisters[reg])
                            return KErrCorrupt;
                    if (gatedCpu.cpsr != beforeCpsr ||
                        gatedCpu.thumb != beforeThumb ||
                        gatedCpu.halted != beforeHalted ||
                        gatedCpu.cycles != beforeCycles ||
                        gatedCpu.lastAddress != beforeLastAddress ||
                        gatedCpu.lastOpcode != beforeLastOpcode ||
                        gatedCpu.lastInstructionSize != beforeLastSize)
                        return KErrCorrupt;
                }
                else
                {
                    if (gatedCpu.r[2] != referenceResult)
                        return KErrCorrupt;
                    for (TInt reg = 0; reg < 16; ++reg)
                        if (reg != 2 && gatedCpu.r[reg] != beforeRegisters[reg])
                            return KErrCorrupt;
                    if (gatedCpu.cpsr !=
                            ((beforeCpsr & 0x0FFFFFFFu) | referenceFlags) ||
                        gatedCpu.thumb != beforeThumb ||
                        gatedCpu.halted != beforeHalted ||
                        gatedCpu.cycles != beforeCycles ||
                        gatedCpu.lastAddress != beforeLastAddress ||
                        gatedCpu.lastOpcode != beforeLastOpcode ||
                        gatedCpu.lastInstructionSize != beforeLastSize)
                        return KErrCorrupt;
                }
            }
        }
    }

    gNgbaDynarecDecoderSelfTestStage = 29;
    // Conditional register-specified shifts: exercise every ordinary
    gNgbaDynarecDecoderSelfTestStage = 30;
    // condition and NZCV pattern through the production Interpreter.
    gNgbaDynarecDecoderSelfTestStage = 31;
    // Dynarec Operand2 intentionally remains fallback for these encodings.
    const TUint32 conditionalShiftValues[] =
    {
        0x00000000u, 0x00000001u, 0x81234567u, 0xFFFFFFFFu
    };
    const TInt conditionalShiftAmounts[] = { 0, 1, 31, 32, 33, 255 };
    for (TInt shiftType = 0; shiftType < 4; ++shiftType)
    {
        for (TInt amountIndex = 0; amountIndex < 6; ++amountIndex)
        {
            for (TInt valueIndex = 0; valueIndex < 4; ++valueIndex)
            {
                for (TInt flags = 0; flags < 16; ++flags)
                {
                    const TUint32 nzcv =
                        ((flags & 8) ? 0x80000000u : 0u) |
                        ((flags & 4) ? 0x40000000u : 0u) |
                        ((flags & 2) ? 0x20000000u : 0u) |
                        ((flags & 1) ? 0x10000000u : 0u);

                    TNgbaCpuState referenceState;
                    for (TInt reg = 0; reg < 16; ++reg)
                        referenceState.r[reg] =
                            0x10293847u + static_cast<TUint32>(reg * 0x01030507u);
                    referenceState.r[1] = conditionalShiftValues[valueIndex];
                    referenceState.r[12] =
                        static_cast<TUint32>(conditionalShiftAmounts[amountIndex]);
                    referenceState.cpsr = nzcv | 0x1Fu;
                    referenceState.thumb = EFalse;
                    referenceState.halted = EFalse;
                    referenceState.cycles = 0x2468u;
                    referenceState.lastAddress = 0x08004321u;
                    referenceState.lastOpcode = 0x5A5A5A5Au;
                    referenceState.lastInstructionSize = 4u;

                    // MOVS r2,r1,<shift> r12; condition is patched per case.
                    const TUint32 baseInstruction =
                        0xE1B02C11u |
                        (static_cast<TUint32>(shiftType) << 5);

                    TBool referenceCarry = EFalse;
                    const TUint32 referenceResult =
                        NgbaCpuEvaluateOperand2ForTest(
                            referenceState, baseInstruction,
                            0x08000000u, referenceCarry
                        );

                    // Ensure no register-shift encoding is accidentally
                    // accepted by the conservative Dynarec Operand2 helper.
                    if (NgbaDynarecEvaluateOperand2(
                            baseInstruction, referenceState.r,
                            (nzcv & 0x20000000u) != 0,
                            operandResult, operandCarry))
                        return KErrCorrupt;

                    const TUint32 expectedFlags =
                        (referenceResult & 0x80000000u) |
                        (referenceResult == 0 ? 0x40000000u : 0u) |
                        (referenceCarry ? 0x20000000u : 0u) |
                        (nzcv & 0x10000000u);

                    for (TInt condition = 0; condition < 15; ++condition)
                    {
                        TNgbaCpuState executionState;
                        for (TInt reg = 0; reg < 16; ++reg)
                            executionState.r[reg] = referenceState.r[reg];
                        executionState.cpsr = referenceState.cpsr;
                        executionState.thumb = referenceState.thumb;
                        executionState.halted = referenceState.halted;
                        executionState.cycles = referenceState.cycles;
                        executionState.lastAddress = referenceState.lastAddress;
                        executionState.lastOpcode = referenceState.lastOpcode;
                        executionState.lastInstructionSize =
                            referenceState.lastInstructionSize;

                        TUint32 beforeRegisters[16];
                        for (TInt reg = 0; reg < 16; ++reg)
                            beforeRegisters[reg] = executionState.r[reg];
                        const TUint32 beforeCpsr = executionState.cpsr;
                        const TBool shouldExecute = NgbaCpuConditionPassedForTest(
                            beforeCpsr, static_cast<TUint32>(condition)
                        );
                        const TUint32 instruction =
                            (static_cast<TUint32>(condition) << 28) |
                            (baseInstruction & 0x0FFFFFFFu);

                        if (NgbaCpuExecuteArmForTest(
                                executionState, instruction,
                                0x08000000u) != ENgbaCpuOk)
                            return KErrCorrupt;

                        if (shouldExecute)
                        {
                            if (executionState.r[2] != referenceResult ||
                                (executionState.cpsr & 0xF0000000u) != expectedFlags ||
                                (executionState.cpsr & 0x0FFFFFFFu) !=
                                    (beforeCpsr & 0x0FFFFFFFu) ||
                                executionState.thumb != referenceState.thumb ||
                                executionState.halted != referenceState.halted ||
                                executionState.cycles != referenceState.cycles ||
                                executionState.lastAddress != referenceState.lastAddress ||
                                executionState.lastOpcode != referenceState.lastOpcode ||
                                executionState.lastInstructionSize !=
                                    referenceState.lastInstructionSize)
                                return KErrCorrupt;
                            for (TInt reg = 0; reg < 16; ++reg)
                            {
                                if (reg != 2 &&
                                    executionState.r[reg] != beforeRegisters[reg])
                                    return KErrCorrupt;
                            }
                        }
                        else
                        {
                            for (TInt reg = 0; reg < 16; ++reg)
                                if (executionState.r[reg] != beforeRegisters[reg])
                                    return KErrCorrupt;
                            if (executionState.cpsr != beforeCpsr ||
                                executionState.thumb != referenceState.thumb ||
                                executionState.halted != referenceState.halted ||
                                executionState.cycles != referenceState.cycles ||
                                executionState.lastAddress != referenceState.lastAddress ||
                                executionState.lastOpcode != referenceState.lastOpcode ||
                                executionState.lastInstructionSize !=
                                    referenceState.lastInstructionSize)
                                return KErrCorrupt;
                        }
                    }
                }
            }
        }
    }

    gNgbaDynarecDecoderSelfTestStage = 32;
    // Arithmetic data-processing instructions with register-specified
    gNgbaDynarecDecoderSelfTestStage = 33;
    // shifted Operand2. Cross-check both evaluators and the real Interpreter
    gNgbaDynarecDecoderSelfTestStage = 34;
    // for carry/overflow boundary values across every condition and NZCV state.
    gNgbaDynarecDecoderSelfTestStage = 35;
    // These encodings intentionally remain on the Interpreter fallback path.
    struct TShiftArithmeticVector
    {
        TUint32 left;
        TUint32 source;
    };
    const TShiftArithmeticVector shiftedArithmeticVectors[] =
    {
        { 0x00000000u, 0x00000000u },
        { 0x00000001u, 0x00000001u },
        { 0x7FFFFFFFu, 0x80000001u },
        { 0xFFFFFFFFu, 0xFFFFFFFFu }
    };
    const TUint32 shiftedArithmeticOpcodes[] =
    {
        2u, 3u, 4u, 5u, 6u, 7u, 10u, 11u
    };
    const TInt shiftedArithmeticAmounts[] = { 0, 1, 31, 32, 33, 255 };
    for (TInt opIndex = 0; opIndex < 8; ++opIndex)
    {
        const TUint32 opcode = shiftedArithmeticOpcodes[opIndex];
        const TBool writesResult = (opcode < 8u);
        const TInt destination = writesResult ? 2 : 0;
        const TBool usesCarry = (opcode == 5u || opcode == 6u || opcode == 7u);

        for (TInt vectorIndex = 0; vectorIndex < 4; ++vectorIndex)
        {
            const TShiftArithmeticVector& vector =
                shiftedArithmeticVectors[vectorIndex];
            for (TInt shiftType = 0; shiftType < 4; ++shiftType)
            {
                for (TInt amountIndex = 0; amountIndex < 6; ++amountIndex)
                {
                    for (TInt flags = 0; flags < 16; ++flags)
                    {
                        const TUint32 nzcv =
                            ((flags & 8) ? 0x80000000u : 0u) |
                            ((flags & 4) ? 0x40000000u : 0u) |
                            ((flags & 2) ? 0x20000000u : 0u) |
                            ((flags & 1) ? 0x10000000u : 0u);

                        TNgbaCpuState referenceState;
                        for (TInt reg = 0; reg < 16; ++reg)
                            referenceState.r[reg] =
                                0x31415926u + static_cast<TUint32>(reg * 0x01020304u);
                        referenceState.r[0] = vector.left;
                        referenceState.r[1] = vector.source;
                        referenceState.r[12] =
                            static_cast<TUint32>(shiftedArithmeticAmounts[amountIndex]);
                        referenceState.cpsr = nzcv | 0x1Fu;
                        referenceState.thumb = EFalse;
                        referenceState.halted = EFalse;
                        referenceState.cycles = 0x3579u;
                        referenceState.lastAddress = 0x08005432u;
                        referenceState.lastOpcode = 0x69696969u;
                        referenceState.lastInstructionSize = 4u;

                        const TUint32 baseInstruction =
                            0xE0100C11u |
                            (opcode << 21) |
                            (static_cast<TUint32>(destination) << 12) |
                            (static_cast<TUint32>(shiftType) << 5);

                        TBool shifterCarry = EFalse;
                        const TUint32 shiftedRight =
                            NgbaCpuEvaluateOperand2ForTest(
                                referenceState, baseInstruction,
                                0x08000000u, shifterCarry
                            );
                        const TBool arithmeticCarry =
                            usesCarry && ((nzcv & 0x20000000u) != 0);

                        TUint32 referenceFlags = 0;
                        const TUint32 referenceResult =
                            NgbaCpuEvaluateArithmeticForTest(
                                opcode, referenceState.r[0], shiftedRight,
                                arithmeticCarry, referenceFlags
                            );
                        TUint32 expectedFlags = 0;
                        TUint32 expectedResult = 0;
                        if (!NgbaDynarecEvaluateArithmetic(
                                opcode, referenceState.r[0], shiftedRight,
                                arithmeticCarry, expectedResult, expectedFlags) ||
                            expectedResult != referenceResult ||
                            expectedFlags != referenceFlags)
                            return KErrCorrupt;

                        for (TInt condition = 0; condition < 15; ++condition)
                        {
                            TNgbaCpuState executionState;
                            for (TInt reg = 0; reg < 16; ++reg)
                                executionState.r[reg] = referenceState.r[reg];
                            executionState.cpsr = referenceState.cpsr;
                            executionState.thumb = referenceState.thumb;
                            executionState.halted = referenceState.halted;
                            executionState.cycles = referenceState.cycles;
                            executionState.lastAddress = referenceState.lastAddress;
                            executionState.lastOpcode = referenceState.lastOpcode;
                            executionState.lastInstructionSize =
                                referenceState.lastInstructionSize;

                            TUint32 beforeRegisters[16];
                            for (TInt reg = 0; reg < 16; ++reg)
                                beforeRegisters[reg] = executionState.r[reg];
                            const TUint32 beforeCpsr = executionState.cpsr;
                            const TBool shouldExecute = NgbaCpuConditionPassedForTest(
                                beforeCpsr, static_cast<TUint32>(condition)
                            );
                            const TUint32 instruction =
                                (static_cast<TUint32>(condition) << 28) |
                                (baseInstruction & 0x0FFFFFFFu);

                            if (NgbaCpuExecuteArmForTest(
                                    executionState, instruction,
                                    0x08000000u) != ENgbaCpuOk)
                                return KErrCorrupt;

                            if (shouldExecute)
                            {
                                if ((executionState.cpsr & 0xF0000000u) != expectedFlags ||
                                    (executionState.cpsr & 0x0FFFFFFFu) !=
                                        (beforeCpsr & 0x0FFFFFFFu) ||
                                    executionState.thumb != referenceState.thumb ||
                                    executionState.halted != referenceState.halted ||
                                    executionState.cycles != referenceState.cycles ||
                                    executionState.lastAddress != referenceState.lastAddress ||
                                    executionState.lastOpcode != referenceState.lastOpcode ||
                                    executionState.lastInstructionSize !=
                                        referenceState.lastInstructionSize)
                                    return KErrCorrupt;

                                if (writesResult &&
                                    executionState.r[destination] != expectedResult)
                                    return KErrCorrupt;
                                for (TInt reg = 0; reg < 16; ++reg)
                                {
                                    if ((!writesResult || reg != destination) &&
                                        executionState.r[reg] != beforeRegisters[reg])
                                        return KErrCorrupt;
                                }
                            }
                            else
                            {
                                for (TInt reg = 0; reg < 16; ++reg)
                                    if (executionState.r[reg] != beforeRegisters[reg])
                                        return KErrCorrupt;
                                if (executionState.cpsr != beforeCpsr ||
                                    executionState.thumb != referenceState.thumb ||
                                    executionState.halted != referenceState.halted ||
                                    executionState.cycles != referenceState.cycles ||
                                    executionState.lastAddress != referenceState.lastAddress ||
                                    executionState.lastOpcode != referenceState.lastOpcode ||
                                    executionState.lastInstructionSize !=
                                        referenceState.lastInstructionSize)
                                    return KErrCorrupt;
                            }
                        }
                    }
                }
            }
        }
    }

    gNgbaDynarecDecoderSelfTestStage = 36;
    // Every arithmetic register-shift encoding must continue to decode
    gNgbaDynarecDecoderSelfTestStage = 37;
    // as fallback until the native backend implements register shifts.
    for (TInt opIndex = 0; opIndex < 8; ++opIndex)
    {
        for (TInt shiftType = 0; shiftType < 4; ++shiftType)
        {
            const TUint32 opcode = shiftedArithmeticOpcodes[opIndex];
            const TInt destination = (opcode < 8u) ? 2 : 0;
            const TUint32 instruction =
                0xE0100C11u |
                (opcode << 21) |
                (static_cast<TUint32>(destination) << 12) |
                (static_cast<TUint32>(shiftType) << 5);
            if (NgbaDynarecDecodeArm(
                    0x08000000u, instruction, decoded) != ENgbaArmIrFallback)
                return KErrCorrupt;
        }
    }

    gNgbaDynarecDecoderSelfTestStage = 38;
    // ARM condition 0xF is an unconditional-extension encoding, not
    gNgbaDynarecDecoderSelfTestStage = 39;
    // an ordinary condition code; keep it outside this evaluator.
    TBool invalidConditionPassed = ETrue;
    if (NgbaDynarecEvaluateCondition(15u, 0u, invalidConditionPassed) ||
        invalidConditionPassed)
        return KErrCorrupt;

    gNgbaDynarecDecoderSelfTestStage = 40;
    // Register-specified shifts remain unsupported.
    if (NgbaDynarecEvaluateOperand2(
            0xE1A00111u, registers, EFalse,
            operandResult, operandCarry))
        return KErrCorrupt;

    gNgbaDynarecDecoderSelfTestStage = 41;
    // Branch and BX are block terminators.
    if (!NgbaDynarecArmEndsBlock(0xEA000000u))
        return KErrCorrupt;
    if (!NgbaDynarecArmEndsBlock(0xE12FFF1Eu))
        return KErrCorrupt;

    gNgbaDynarecDecoderSelfTestStage = 42;
    // Ordinary MOV/ADD are not block terminators.
    if (NgbaDynarecArmEndsBlock(0xE3A00001u) ||
        NgbaDynarecArmEndsBlock(0xE2801002u))
        return KErrCorrupt;

    return KErrNone;
}


/*
 * Uji lifecycle code cache tanpa mengeksekusi instruksi native.
 * KErrNotSupported diperlakukan sebagai fitur opsional: Interpreter
 * tetap dapat berjalan walaupun executable local chunk tidak tersedia.
 */
TInt NgbaDynarecRunCodeCacheSelfTests()
{
    CNgbaDynarecCodeCache cache;

    const TInt createError = cache.Create(16);
    if (createError == KErrNotSupported ||
        createError == KErrPermissionDenied)
    {
        // Code cache is optional; keep the Interpreter available when the
        // platform does not permit executable local chunks.
        return KErrNotSupported;
    }
    // Resource failures such as KErrNoMemory must remain visible so they
    // are not mistaken for an unsupported optional feature.
    if (createError != KErrNone)
        return createError;

    if (cache.Capacity() != 16 || cache.Used() != 0)
        return KErrCorrupt;

    if (cache.Address(0) != NULL || cache.Address(4) != NULL)
        return KErrCorrupt;

    if (cache.EmitArm(0xE3A00001u) != KErrNone ||
        cache.EmitArm(0xE2801002u) != KErrNone ||
        cache.EmitArm(0xE2402001u) != KErrNone ||
        cache.EmitArm(0xE1A00000u) != KErrNone)
        return KErrCorrupt;

    if (cache.Used() != 16)
        return KErrCorrupt;

    // Cache penuh: instruksi kelima harus ditolak tanpa mengubah Used().
    if (cache.EmitArm(0xE1A00000u) != KErrOverflow ||
        cache.Used() != 16)
        return KErrCorrupt;

    // Rentang tidak boleh diekspos sebelum gap sebelumnya di-flush.
    if (cache.Flush(4, 4) != KErrNotReady)
        return KErrCorrupt;

    // Parameter tidak aligned, kosong, atau melewati data yang ditulis.
    if (cache.Flush(2, 4) != KErrArgument ||
        cache.Flush(0, 0) != KErrArgument ||
        cache.Flush(12, 8) != KErrArgument)
        return KErrCorrupt;

    if (cache.Address(0) != NULL)
        return KErrCorrupt;

    if (cache.Flush(0, 4) != KErrNone ||
        cache.Address(0) == NULL ||
        cache.Address(4) != NULL)
        return KErrCorrupt;

    if (cache.Flush(4, 4) != KErrNone ||
        cache.Address(4) == NULL)
        return KErrCorrupt;

    if (cache.Flush(8, 8) != KErrNone ||
        cache.Address(12) == NULL ||
        cache.Address(16) != NULL)
        return KErrCorrupt;

    cache.Reset();
    if (cache.Used() != 0 ||
        cache.Address(0) != NULL ||
        cache.Address(4) != NULL)
        return KErrCorrupt;

    cache.Close();
    if (cache.Capacity() != 0 ||
        cache.Used() != 0 ||
        cache.Address(0) != NULL)
        return KErrCorrupt;

    return KErrNone;
}
