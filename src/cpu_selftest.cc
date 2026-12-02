
#include "cpu_selftest.h"

#include "arm7tdmi.h"
#include "gba_memory.h"
#include "gba_dynarec.h"

namespace
{
    TInt gNgbaCpuSelfTestStage = 0;

    const TUint32 KEwramTestAddress = 0x02000000u;

    // Program ARM kecil:
    // MOV r0, #5
    // ADD r1, r0, #3
    // SUB r2, r1, #2
    // STR r2, [r3]
    // LDR r4, [r3]
    // CMP r4, #6
    const TUint8 KTestRom[] =
    {
        0x05, 0x00, 0xA0, 0xE3,
        0x03, 0x10, 0x80, 0xE2,
        0x02, 0x20, 0x41, 0xE2,
        0x00, 0x20, 0x83, 0xE5,
        0x00, 0x40, 0x93, 0xE5,
        0x06, 0x00, 0x54, 0xE3,
        // MOV r5, #0x80000000 (immediate rotate).
        0x02, 0x51, 0xA0, 0xE3,
        // MOV r6, r5, LSL #1.
        0x85, 0x60, 0xA0, 0xE1,
        // MOV r7, r6, RRX. Carry is set by the preceding CMP.
        0x66, 0x70, 0xA0, 0xE1
    };

    TBool CheckRegister(
        const TNgbaCpuState& cpu,
        TInt index,
        TUint32 expected
    )
    {
        return NgbaCpuGetRegister(cpu, index) == expected;
    }
}

TInt NgbaCpuSelfTestLastStage()
{
    return gNgbaCpuSelfTestStage;
}

TInt NgbaCpuRunSelfTests(
    const TDesC& aRestorePath,
    TInt aRestoreRomSize
)
{
    gNgbaCpuSelfTestStage = 0;
    if (aRestoreRomSize <= 0)
        return KErrArgument;

    // Code cache bersifat opsional; kegagalan alokasi tidak boleh
    // menghalangi ROM berjalan melalui Interpreter.
    gNgbaCpuSelfTestStage = 1;
    TInt result = NgbaDynarecRunCodeCacheSelfTests();
    if (result == KErrNotSupported)
        result = KErrNone;
    if (result != KErrNone)
        return result;

    // Decoder test tidak menyentuh CPU state atau memory bus game.
    gNgbaCpuSelfTestStage = 2;
    result = NgbaDynarecRunDecoderSelfTests();
    if (result != KErrNone)
        return result;

    gNgbaCpuSelfTestStage = 3;
    result = NgbaMemoryInit(
        KTestRom,
        sizeof(KTestRom)
    );

    gNgbaCpuSelfTestStage = 4;
    if (result == KErrNone)
    {
        TNgbaCpuState cpu;
        NgbaCpuReset(cpu);

        // r3 menunjuk ke EWRAM.
        cpu.r[3] = KEwramTestAddress;

        for (TInt i = 0; i < 9; ++i)
        {
            result = NgbaCpuStep(cpu);

            if (result != ENgbaCpuOk)
            {
                result = KErrCorrupt;
                break;
            }
        }

        if (result == ENgbaCpuOk)
        {
            if (!CheckRegister(cpu, 0, 5))
                result = KErrCorrupt;
            else if (!CheckRegister(cpu, 1, 8))
                result = KErrCorrupt;
            else if (!CheckRegister(cpu, 2, 6))
                result = KErrCorrupt;
            else if (!CheckRegister(cpu, 4, 6))
                result = KErrCorrupt;
            else if (!CheckRegister(cpu, 5, 0x80000000u))
                result = KErrCorrupt;
            else if (!CheckRegister(cpu, 6, 0u))
                result = KErrCorrupt;
            else if (!CheckRegister(cpu, 7, 0x80000000u))
                result = KErrCorrupt;
            else if (
                NgbaMemoryRead32(KEwramTestAddress) != 6
            )
                result = KErrCorrupt;
            else if (
                (NgbaCpuGetCpsr(cpu) & 0x40000000u) == 0
            )
                result = KErrCorrupt;
        }
    }

    // Tutup mode test dan buka kembali ROM game.
    gNgbaCpuSelfTestStage = 5;
    const TInt restoreResult = NgbaMemoryInitFile(
        aRestorePath,
        aRestoreRomSize
    );

    if (restoreResult != KErrNone)
        return restoreResult;

    return result;
}
