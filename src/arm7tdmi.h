
#ifndef NGBA_ARM7TDMI_H
#define NGBA_ARM7TDMI_H

#include <e32std.h>

struct TNgbaCpuState
{
    TUint32 r[16];
    TUint32 cpsr;

    TBool halted;
    TBool thumb;

    TUint32 cycles;

    // Informasi instruksi terakhir untuk debugging.
    TUint32 lastAddress;
    TUint32 lastOpcode;
    TUint8 lastInstructionSize;
};

enum TNgbaCpuResult
{
    ENgbaCpuOk = 0,
    ENgbaCpuBadArgument = -1,
    ENgbaCpuRomEnd = -2,
    ENgbaCpuUnsupported = -3
};

void NgbaCpuReset(TNgbaCpuState& aCpu);

TInt NgbaCpuStep(TNgbaCpuState& aCpu);

// Reference evaluator used by Dynarec semantic self-tests.
// It reads CPU registers/CPSR but does not modify the CPU state.
TUint32 NgbaCpuEvaluateOperand2ForTest(
    const TNgbaCpuState& aCpu,
    TUint32 aInstruction,
    TUint32 aAddress,
    TBool& aCarryOut
);

// Reference arithmetic evaluator for Dynarec differential tests.
// aOpcode uses ARM data-processing opcode numbers (2..7, 10..11).
TUint32 NgbaCpuEvaluateArithmeticForTest(
    TUint32 aOpcode,
    TUint32 aLeft,
    TUint32 aRight,
    TBool aCarryIn,
    TUint32& aNzcvOut
);

// Reference ARM condition-code evaluator used by Dynarec tests.
TBool NgbaCpuConditionPassedForTest(
    TUint32 aCpsr,
    TUint32 aCondition
);

// Execute one ARM instruction through the real interpreter decoder for tests.
TInt NgbaCpuExecuteArmForTest(
    TNgbaCpuState& aCpu,
    TUint32 aInstruction,
    TUint32 aAddress
);

// Reference evaluator for ARM logical data-processing operations.
TUint32 NgbaCpuEvaluateLogicalForTest(
    TUint32 aOpcode,
    TUint32 aLeft,
    TUint32 aRight,
    TBool aShifterCarry,
    TBool aOverflowIn,
    TUint32& aNzcvOut
);

TUint32 NgbaCpuGetRegister(
    const TNgbaCpuState& aCpu,
    TInt aRegister
);

TUint32 NgbaCpuGetCpsr(
    const TNgbaCpuState& aCpu
);

TBool NgbaCpuIsThumb(
    const TNgbaCpuState& aCpu
);

TUint32 NgbaCpuGetLastAddress(
    const TNgbaCpuState& aCpu
);

TUint32 NgbaCpuGetLastOpcode(
    const TNgbaCpuState& aCpu
);

TUint8 NgbaCpuGetLastInstructionSize(
    const TNgbaCpuState& aCpu
);

#endif
