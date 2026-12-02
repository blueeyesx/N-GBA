#ifndef NGBA_GBA_DYNAREC_H
#define NGBA_GBA_DYNAREC_H

#include <e32std.h>

/*
 * Tahap 1 Dynarec N-GBA:
 * menyediakan code cache executable khusus Symbian EKA2.
 *
 * Modul ini BELUM menerjemahkan atau menjalankan instruksi CPU.
 * Pemanggil harus mengisi instruksi ARM yang valid, lalu memanggil
 * Flush() sebelum alamat kode boleh digunakan.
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

#endif // NGBA_GBA_DYNAREC_H
