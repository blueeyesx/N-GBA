
#ifndef NGBA_GBA_MEMORY_H
#define NGBA_GBA_MEMORY_H

#include <e32std.h>

// --------------------------------------------------
// INISIALISASI MEMORY
// --------------------------------------------------

// Inisialisasi menggunakan data ROM di RAM.
TInt NgbaMemoryInit(
    const TUint8* aRom,
    TInt aRomSize
);

// Inisialisasi menggunakan file ROM.
// ROM dibaca melalui cache agar penggunaan RAM lebih hemat.
TInt NgbaMemoryInitFile(
    const TDesC& aPath,
    TInt aRomSize
);

// Melepaskan seluruh resource memory dan file ROM.
void NgbaMemoryShutdown();

// --------------------------------------------------
// MEMORY READ
// --------------------------------------------------

TUint8 NgbaMemoryRead8(
    TUint32 aAddress
);

TUint16 NgbaMemoryRead16(
    TUint32 aAddress
);

TUint32 NgbaMemoryRead32(
    TUint32 aAddress
);

// --------------------------------------------------
// MEMORY WRITE
// --------------------------------------------------

void NgbaMemoryWrite8(
    TUint32 aAddress,
    TUint8 aValue
);

void NgbaMemoryWrite16(
    TUint32 aAddress,
    TUint16 aValue
);

void NgbaMemoryWrite32(
    TUint32 aAddress,
    TUint32 aValue
);
// --------------------------------------------------
// INTERRUPT & DMA
// --------------------------------------------------

void NgbaMemoryRaiseIrq(TUint16 aFlag);
void NgbaMemoryRunDma(TInt aTiming);

// --------------------------------------------------
// BIOS HLE
// --------------------------------------------------

// Software Interrupt 01h:
// RegisterRamReset.
//
// aFlags:
// Bit 0 = EWRAM
// Bit 1 = IWRAM
// Bit 2 = Palette RAM
// Bit 3 = VRAM
// Bit 4 = OAM
// Bit 5 = Serial registers
// Bit 6 = Sound registers
// Bit 7 = Other registers
// Bit 8 = Cartridge RAM
void NgbaMemoryRegisterRamReset(
    TUint32 aFlags
);

// --------------------------------------------------
// STATUS MEMORY
// --------------------------------------------------

// Memeriksa apakah memory bus sudah diinisialisasi.
// Dibaca pada setiap instruksi CPU, jadi dibuat inline.
extern TBool gNgbaMemoryReady;
extern TBool gNgbaHaltRequested;
extern TUint8 gNgbaIo[0x400];

inline TBool NgbaMemoryReady()
{
    return gNgbaMemoryReady;
}

// --------------------------------------------------
// KEYPAD, HALT, TIMER
// --------------------------------------------------

// Bit tombol yang SEDANG ditekan:
// 0=A 1=B 2=Select 3=Start 4=Right 5=Left 6=Up 7=Down 8=R 9=L
void NgbaMemorySetKeys(TUint16 aPressedMask);

// Mengembalikan ETrue sekali jika game menulis HALTCNT.
inline TBool NgbaMemoryTakeHaltRequest()
{
    const TBool request = gNgbaHaltRequested;
    gNgbaHaltRequested = EFalse;
    return request;
}

// Tipe save: 0 = SRAM, 1 = Flash 64K, 2 = Flash 128K, 3 = EEPROM.
// (Biasanya terdeteksi otomatis dari ROM.)
void NgbaMemorySetSaveType(TInt aType);

// IE & IF (tanpa IME) dan status IME, langsung dari register I/O.
inline TUint16 NgbaMemoryPendingIrq()
{
    const TUint16 ie = static_cast<TUint16>(gNgbaIo[0x200] | (gNgbaIo[0x201] << 8));
    const TUint16 irf = static_cast<TUint16>(gNgbaIo[0x202] | (gNgbaIo[0x203] << 8));
    return static_cast<TUint16>(ie & irf);
}

inline TBool NgbaMemoryImeEnabled()
{
    return (gNgbaIo[0x208] & 1u) != 0;
}

// Tipe save yang sedang dipakai (0 SRAM, 1 Flash64, 2 Flash128, 3 EEPROM).
TInt NgbaMemoryGetSaveType();

// Menulis file .sav (di samping ROM) bila data save berubah.
void NgbaMemoryFlushSave();

// Permintaan isi FIFO suara dari APU (0 = A, 1 = B).
void NgbaMemoryRunSoundDma(TInt aFifo);

// Memajukan timer GBA sebanyak aCycles siklus CPU.
void NgbaMemoryTickTimers(TInt aCycles);

#endif // NGBA_GBA_MEMORY_H
