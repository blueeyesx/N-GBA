#include "gba_dynarec.h"

namespace
{
    const TInt KArmInstructionSize = 4;
}

CNgbaDynarecCodeCache::CNgbaDynarecCodeCache()
    : iBase(NULL),
      iCapacity(0),
      iUsed(0),
      iFlushedEnd(0),
      iCreated(EFalse)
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
    {
        return KErrArgument;
    }

    Close();

    /*
     * CreateLocalCode meminta chunk yang memang ditujukan untuk kode
     * executable. Heap biasa tidak boleh dipakai sebagai pengganti.
     */
    const TInt error = iChunk.CreateLocalCode(
        aCapacity,
        aCapacity
    );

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

    /*
     * EmitArm hanya menyalin satu word ARM ke code chunk.
     * Validitas opcode dan ABI entry point diperiksa oleh translator
     * pada tahap berikutnya.
     */
    TUint32* destination =
        reinterpret_cast<TUint32*>(iBase + iUsed);

    *destination = aInstruction;
    iUsed += KArmInstructionSize;

    return KErrNone;
}

TInt CNgbaDynarecCodeCache::Flush(
    TInt aOffset,
    TInt aLength
)
{
    if (!iCreated || iBase == NULL)
        return KErrNotReady;

    if (aOffset < 0 || aLength <= 0)
        return KErrArgument;

    if ((aOffset & (KArmInstructionSize - 1)) != 0 ||
        (aLength & (KArmInstructionSize - 1)) != 0)
    {
        return KErrArgument;
    }

    if (aOffset > iUsed || aLength > iUsed - aOffset)
        return KErrArgument;

    TUint8* start = iBase + aOffset;
    TUint8* end = start + aLength;

    /*
     * IMB membersihkan data cache dan menyinkronkan instruction cache
     * serta branch target buffer sebelum kode hasil generasi dieksekusi.
     */
    User::IMB_Range(start, end);

    const TInt flushedEnd = aOffset + aLength;
    if (flushedEnd > iFlushedEnd)
        iFlushedEnd = flushedEnd;

    return KErrNone;
}

TAny* CNgbaDynarecCodeCache::Address(TInt aOffset) const
{
    if (!iCreated || iBase == NULL)
        return NULL;

    if (aOffset < 0 || aOffset >= iFlushedEnd)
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
