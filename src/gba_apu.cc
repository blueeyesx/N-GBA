
#include "gba_apu.h"
#include "gba_memory.h"

namespace
{
    const TInt KCpuClock = 16777216;
    const TInt KRingFrames = 16384;           // kapasitas ring buffer (frame)

    // ------------------------------------------------------------
    // Keadaan kanal
    // ------------------------------------------------------------
    struct TSquare
    {
        TBool on;
        TInt duty;
        TInt step;          // 0..7
        TInt timer;         // sisa siklus sampai langkah berikutnya
        TInt period;        // siklus per langkah = 16 * (2048 - freq)
        TInt freq;
        TInt vol;           // volume saat ini 0..15
        TInt envPace;
        TInt envDir;        // 1 = naik
        TInt envCounter;
        TInt length;
        TBool lenEnable;
        // Sweep (hanya kanal 1)
        TInt sweepShift;
        TInt sweepDir;      // 1 = turun
        TInt sweepPace;
        TInt sweepCounter;
        TInt shadow;
        TBool sweepOn;
    };

    struct TWave
    {
        TBool on;
        TBool dacOn;
        TBool dim64;
        TInt playBank;
        TInt index;
        TInt timer;
        TInt period;        // 8 * (2048 - freq)
        TInt freq;
        TInt volCode;       // 0 senyap, 1 100%, 2 50%, 3 25%
        TBool force75;
        TInt length;        // maksimum 256
        TBool lenEnable;
        TUint8 ram[2][16];
    };

    struct TNoise
    {
        TBool on;
        TInt timer;
        TInt period;
        TUint32 lfsr;
        TBool narrow;       // lebar 7-bit
        TInt vol;
        TInt envPace;
        TInt envDir;
        TInt envCounter;
        TInt length;
        TBool lenEnable;
        TInt divisor;
        TInt shift;
    };

    struct TFifo
    {
        TInt8 data[32];
        TInt head;
        TInt count;
        TInt8 current;
    };

    TSquare gCh1;
    TSquare gCh2;
    TWave gCh3;
    TNoise gCh4;
    TFifo gFifo[2];

    TBool gMixEnabled = EFalse;
    TInt gVolume = 100;
    TBool gStereo = ETrue;

    TInt gSeqAccum = 0;
    TInt gSeqStep = 0;
    TInt64 gSampleAccum = 0;          // dalam siklus * 65536
    TInt gHpL = 0, gHpR = 0, gPrevL = 0, gPrevR = 0;

    // Ring buffer dipakai bersama thread emulasi (menulis) dan thread audio
    // Symbian (membaca), jadi dilindungi RFastLock.
    RFastLock gLock;
    TBool gLockReady = EFalse;

    struct TAutoLock
    {
        TAutoLock()
        {
            if (gLockReady)
                gLock.Wait();
        }

        ~TAutoLock()
        {
            if (gLockReady)
                gLock.Signal();
        }
    };

    TInt16 gRing[KRingFrames * 2];
    TInt gRingRead = 0;
    TInt gRingWrite = 0;
    TInt gRingCount = 0;

    // ------------------------------------------------------------
    // Akses register (dibaca dari I/O memori)
    // ------------------------------------------------------------
    inline TInt Reg16(TInt aOffset)
    {
        return gNgbaIo[aOffset] | (gNgbaIo[aOffset + 1] << 8);
    }

    inline TBool MasterOn()
    {
        return (gNgbaIo[0x84] & 0x80) != 0;
    }

    TInt MinI(TInt a, TInt b) { return a < b ? a : b; }

    // ------------------------------------------------------------
    // Pemuatan register ke keadaan kanal
    // ------------------------------------------------------------
    void LoadEnvelope(TInt aReg, TInt& aPace, TInt& aDir)
    {
        aPace = (aReg >> 8) & 7;
        aDir = (aReg >> 11) & 1;
    }

    void LoadSquare(TSquare& c, TInt aRegDuty, TInt aRegFreq)
    {
        c.duty = (aRegDuty >> 6) & 3;
        LoadEnvelope(aRegDuty, c.envPace, c.envDir);
        c.freq = aRegFreq & 0x7FF;
        c.period = 16 * (2048 - c.freq);
        c.lenEnable = (aRegFreq & 0x4000) != 0;
    }

    void TriggerSquare(TSquare& c, TInt aRegDuty, TBool aIsCh1)
    {
        const TInt initialVol = (aRegDuty >> 12) & 15;
        const TBool dac = (aRegDuty & 0xF800) != 0;

        c.on = dac;
        c.step = 0;
        c.timer = c.period;
        c.vol = initialVol;
        c.envCounter = c.envPace;

        if (c.length == 0)
            c.length = 64;

        if (aIsCh1)
        {
            const TInt sw = Reg16(0x60);

            c.sweepShift = sw & 7;
            c.sweepDir = (sw >> 3) & 1;
            c.sweepPace = (sw >> 4) & 7;
            c.sweepCounter = c.sweepPace ? c.sweepPace : 8;
            c.shadow = c.freq;
            c.sweepOn = (c.sweepPace != 0 || c.sweepShift != 0);
        }
    }

    void LoadWave()
    {
        const TInt l = Reg16(0x70);
        const TInt h = Reg16(0x72);
        const TInt x = Reg16(0x74);

        gCh3.dim64 = (l & 0x20) != 0;
        gCh3.playBank = (l >> 6) & 1;
        gCh3.dacOn = (l & 0x80) != 0;
        gCh3.volCode = (h >> 13) & 3;
        gCh3.force75 = (h & 0x8000) != 0;
        gCh3.freq = x & 0x7FF;
        gCh3.period = 8 * (2048 - gCh3.freq);
        gCh3.lenEnable = (x & 0x4000) != 0;

        if (!gCh3.dacOn)
            gCh3.on = EFalse;
    }

    void LoadNoise()
    {
        const TInt h = Reg16(0x7C);
        const TInt l = Reg16(0x78);

        LoadEnvelope(l, gCh4.envPace, gCh4.envDir);
        gCh4.divisor = h & 7;
        gCh4.narrow = (h & 8) != 0;
        gCh4.shift = (h >> 4) & 15;
        gCh4.lenEnable = (h & 0x4000) != 0;

        TInt s = gCh4.shift;

        if (s > 13)
            s = 13;

        gCh4.period =
            (gCh4.divisor == 0 ? 32 : 64 * gCh4.divisor) << s;
    }

    void ClearAllChannels()
    {
        gCh1.on = EFalse;
        gCh2.on = EFalse;
        gCh3.on = EFalse;
        gCh4.on = EFalse;
    }

    // ------------------------------------------------------------
    // Frame sequencer (512 Hz)
    // ------------------------------------------------------------
    void ClockLengthSquare(TSquare& c)
    {
        if (c.lenEnable && c.length > 0)
        {
            if (--c.length == 0)
                c.on = EFalse;
        }
    }

    void ClockEnvelope(TInt& aVol, TInt aPace, TInt aDir, TInt& aCounter)
    {
        if (aPace == 0)
            return;

        if (--aCounter <= 0)
        {
            aCounter = aPace;

            if (aDir)
            {
                if (aVol < 15)
                    ++aVol;
            }
            else if (aVol > 0)
            {
                --aVol;
            }
        }
    }

    void ClockSweep()
    {
        TSquare& c = gCh1;

        if (!c.on || !c.sweepOn)
            return;

        if (--c.sweepCounter > 0)
            return;

        c.sweepCounter = c.sweepPace ? c.sweepPace : 8;

        if (c.sweepPace == 0)
            return;

        const TInt delta = c.shadow >> c.sweepShift;
        const TInt next = c.sweepDir ? c.shadow - delta : c.shadow + delta;

        if (next > 2047)
        {
            c.on = EFalse;
        }
        else if (c.sweepShift != 0 && next >= 0)
        {
            c.shadow = next;
            c.freq = next;
            c.period = 16 * (2048 - next);
        }
    }

    void SequencerStep()
    {
        const TInt s = gSeqStep;

        if ((s & 1) == 0)
        {
            ClockLengthSquare(gCh1);
            ClockLengthSquare(gCh2);

            if (gCh3.lenEnable && gCh3.length > 0)
            {
                if (--gCh3.length == 0)
                    gCh3.on = EFalse;
            }

            if (gCh4.lenEnable && gCh4.length > 0)
            {
                if (--gCh4.length == 0)
                    gCh4.on = EFalse;
            }
        }

        if (s == 2 || s == 6)
            ClockSweep();

        if (s == 7)
        {
            if (gCh1.on)
                ClockEnvelope(gCh1.vol, gCh1.envPace, gCh1.envDir, gCh1.envCounter);

            if (gCh2.on)
                ClockEnvelope(gCh2.vol, gCh2.envPace, gCh2.envDir, gCh2.envCounter);

            if (gCh4.on)
                ClockEnvelope(gCh4.vol, gCh4.envPace, gCh4.envDir, gCh4.envCounter);
        }

        gSeqStep = (gSeqStep + 1) & 7;
    }

    // ------------------------------------------------------------
    // Rata-rata keluaran kanal selama satu sampel (skala 256)
    // ------------------------------------------------------------
    const TUint8 KDuty[4] = { 0x01, 0x81, 0x87, 0x7E };

    TInt AvgSquare(TSquare& c, TInt aCycles)
    {
        if (!c.on || c.vol == 0)
            return 0;

        const TUint8 pattern = KDuty[c.duty];

        // Frekuensi sangat tinggi: pakai rata-rata siklus kerja (hemat CPU).
        if (c.period < 48)
        {
            TInt bits = 0;

            for (TInt i = 0; i < 8; ++i)
                bits += (pattern >> i) & 1;

            return (c.vol * 256 * bits) / 8;
        }

        TInt remaining = aCycles;
        TInt sum = 0;

        while (remaining > 0)
        {
            const TInt seg = MinI(c.timer, remaining);
            const TInt level = ((pattern >> c.step) & 1) ? c.vol : 0;

            sum += level * seg;
            c.timer -= seg;
            remaining -= seg;

            if (c.timer <= 0)
            {
                c.step = (c.step + 1) & 7;
                c.timer += c.period;
            }
        }

        return (sum * 256) / aCycles;
    }

    TInt WaveSample()
    {
        TInt idx = gCh3.index;
        TInt bank = gCh3.playBank;

        if (gCh3.dim64)
        {
            bank = (idx >> 5) & 1;
            idx &= 31;
        }
        else
        {
            idx &= 31;
        }

        const TUint8 byte = gCh3.ram[bank][idx >> 1];
        TInt nib = (idx & 1) ? (byte & 15) : (byte >> 4);

        switch (gCh3.volCode)
        {
        case 0: nib = 0; break;
        case 1: break;
        case 2: nib >>= 1; break;
        default: nib >>= 2; break;
        }

        if (gCh3.force75)
            nib = (nib * 3) / 4;

        return nib;
    }

    TInt AvgWave(TInt aCycles)
    {
        if (!gCh3.on || !gCh3.dacOn)
            return 0;

        const TInt mask = gCh3.dim64 ? 63 : 31;

        if (gCh3.period < 48)
            return WaveSample() * 256;

        TInt remaining = aCycles;
        TInt sum = 0;

        while (remaining > 0)
        {
            const TInt seg = MinI(gCh3.timer, remaining);

            sum += WaveSample() * seg;
            gCh3.timer -= seg;
            remaining -= seg;

            if (gCh3.timer <= 0)
            {
                gCh3.index = (gCh3.index + 1) & mask;
                gCh3.timer += gCh3.period;
            }
        }

        return (sum * 256) / aCycles;
    }

    TInt AvgNoise(TInt aCycles)
    {
        TNoise& n = gCh4;

        if (!n.on || n.vol == 0)
            return 0;

        TInt remaining = aCycles;
        TInt sum = 0;

        while (remaining > 0)
        {
            const TInt seg = MinI(n.timer, remaining);
            const TInt level = (n.lfsr & 1) ? 0 : n.vol;

            sum += level * seg;
            n.timer -= seg;
            remaining -= seg;

            if (n.timer <= 0)
            {
                const TUint32 x = (n.lfsr ^ (n.lfsr >> 1)) & 1;

                n.lfsr >>= 1;
                n.lfsr |= x << 14;

                if (n.narrow)
                {
                    n.lfsr &= ~(1u << 6);
                    n.lfsr |= x << 6;
                }

                n.timer += n.period;
            }
        }

        return (sum * 256) / aCycles;
    }

    // ------------------------------------------------------------
    // Menghasilkan satu sampel stereo
    // ------------------------------------------------------------
    void PushFrame(TInt aL, TInt aR)
    {
        TAutoLock lock;

        if (gRingCount >= KRingFrames)
        {
            // Penuh: buang frame terlama agar latensi tidak menumpuk.
            gRingRead = (gRingRead + 1) % KRingFrames;
            --gRingCount;
        }

        if (gStereo)
        {
            gRing[gRingWrite * 2] = static_cast<TInt16>(aL);
            gRing[gRingWrite * 2 + 1] = static_cast<TInt16>(aR);
        }
        else
        {
            gRing[gRingWrite * 2] = static_cast<TInt16>((aL + aR) / 2);
        }

        gRingWrite = (gRingWrite + 1) % KRingFrames;
        ++gRingCount;
    }

    TInt Clip(TInt v)
    {
        if (v > 32767) return 32767;
        if (v < -32768) return -32768;
        return v;
    }

    void GenerateSample(TInt aCycles)
    {
        gSeqAccum += aCycles;

        while (gSeqAccum >= 32768)
        {
            gSeqAccum -= 32768;
            SequencerStep();
        }

        const TInt cnt_l = Reg16(0x80);
        const TInt cnt_h = Reg16(0x82);

        TInt psg[4];
        psg[0] = AvgSquare(gCh1, aCycles);
        psg[1] = AvgSquare(gCh2, aCycles);
        psg[2] = AvgWave(aCycles);
        psg[3] = AvgNoise(aCycles);

        TInt sumR = 0;
        TInt sumL = 0;

        for (TInt i = 0; i < 4; ++i)
        {
            if (cnt_l & (0x0100 << i)) sumR += psg[i];
            if (cnt_l & (0x1000 << i)) sumL += psg[i];
        }

        const TInt volR = (cnt_l & 7) + 1;
        const TInt volL = ((cnt_l >> 4) & 7) + 1;

        const TInt ratioCode = cnt_h & 3;
        const TInt ratio = ratioCode == 0 ? 1 : (ratioCode == 1 ? 2 : 4);

        TInt left = (sumL * volL * ratio) / 4;
        TInt right = (sumR * volR * ratio) / 4;

        // Direct Sound: sampel 8-bit bertanda, 100% = x4, 50% = x2.
        const TInt aShift = (cnt_h & 0x0004) ? 0 : 1;
        const TInt bShift = (cnt_h & 0x0008) ? 0 : 1;

        const TInt a = (gFifo[0].current * 4) >> aShift;
        const TInt b = (gFifo[1].current * 4) >> bShift;

        if (cnt_h & 0x0200) left += a * 256;
        if (cnt_h & 0x0100) right += a * 256;
        if (cnt_h & 0x2000) left += b * 256;
        if (cnt_h & 0x1000) right += b * 256;

        // Penguatan ke 16-bit (maks. sekitar +-1500 -> +-32000) x volume.
        const TInt gain = (36 * 256 * gVolume) / 100;

        TInt outL = (left * gain) >> 16;
        TInt outR = (right * gain) >> 16;

        // Filter high-pass sederhana: membuang offset DC kanal PSG.
        gHpL = outL - gPrevL + gHpL - (gHpL >> 7);
        gHpR = outR - gPrevR + gHpR - (gHpR >> 7);
        gPrevL = outL;
        gPrevR = outR;

        PushFrame(Clip(gHpL), Clip(gHpR));
    }

    // ------------------------------------------------------------
    // FIFO
    // ------------------------------------------------------------
    void FifoPush(TInt aFifo, TUint8 aValue)
    {
        TFifo& f = gFifo[aFifo];

        if (f.count >= 32)
            return;

        f.data[(f.head + f.count) & 31] = static_cast<TInt8>(aValue);
        ++f.count;
    }

    void FifoClear(TInt aFifo)
    {
        gFifo[aFifo].head = 0;
        gFifo[aFifo].count = 0;
        gFifo[aFifo].current = 0;
    }
}

// ------------------------------------------------------------
// API
// ------------------------------------------------------------
void NgbaApuReset()
{
    if (!gLockReady)
        gLockReady = (gLock.CreateLocal() == KErrNone);

    TAutoLock lock;

    Mem::FillZ(&gCh1, sizeof(gCh1));
    Mem::FillZ(&gCh2, sizeof(gCh2));
    Mem::FillZ(&gCh3, sizeof(gCh3));
    Mem::FillZ(&gCh4, sizeof(gCh4));
    Mem::FillZ(gFifo, sizeof(gFifo));

    gCh4.lfsr = 0x7FFF;
    gSeqAccum = 0;
    gSeqStep = 0;
    gSampleAccum = 0;
    gHpL = gHpR = gPrevL = gPrevR = 0;
    gRingRead = gRingWrite = gRingCount = 0;
}

void NgbaApuSetMixEnabled(TBool aEnabled)
{
    TAutoLock lock;

    gMixEnabled = aEnabled;

    if (!aEnabled)
        gRingRead = gRingWrite = gRingCount = 0;
}

TBool NgbaApuMixEnabled() { return gMixEnabled; }

void NgbaApuSetVolume(TInt aPercent)
{
    if (aPercent < 0) aPercent = 0;
    if (aPercent > 100) aPercent = 100;
    gVolume = aPercent;
}

TInt NgbaApuVolume() { return gVolume; }

void NgbaApuSetStereo(TBool aStereo)
{
    TAutoLock lock;

    gStereo = aStereo;
    gRingRead = gRingWrite = gRingCount = 0;
}

TBool NgbaApuStereo() { return gStereo; }

void NgbaApuWrite(TUint32 aOffset, TUint8 aValue)
{
    // FIFO A (0xA0-0xA3) dan FIFO B (0xA4-0xA7).
    if (aOffset >= 0xA0 && aOffset <= 0xA7)
    {
        FifoPush(static_cast<TInt>((aOffset - 0xA0) >> 2), aValue);
        return;
    }

    // WAVE RAM: tulis ke bank yang TIDAK sedang diputar.
    if (aOffset >= 0x90 && aOffset <= 0x9F)
    {
        gCh3.ram[1 - gCh3.playBank][aOffset - 0x90] = aValue;
        return;
    }

    if (aOffset == 0x84)
    {
        if ((aValue & 0x80) == 0)
        {
            ClearAllChannels();
            // Register PSG dikosongkan ketika master dimatikan.
            for (TInt i = 0x60; i < 0x82; ++i)
                gNgbaIo[i] = 0;
        }

        return;
    }

    if (!MasterOn() && aOffset < 0x82)
        return;

    switch (aOffset)
    {
    // ---- Kanal 1 ----
    case 0x60:
        break;

    case 0x62:
        // Byte rendah: panjang (6 bit) + duty.
        gCh1.length = 64 - (aValue & 63);
        LoadSquare(gCh1, Reg16(0x62), Reg16(0x64));
        break;

    case 0x63:
        LoadSquare(gCh1, Reg16(0x62), Reg16(0x64));
        break;

    case 0x64:
        LoadSquare(gCh1, Reg16(0x62), Reg16(0x64));
        break;

    case 0x65:
        LoadSquare(gCh1, Reg16(0x62), Reg16(0x64));

        if (aValue & 0x80)
            TriggerSquare(gCh1, Reg16(0x62), ETrue);

        break;

    // ---- Kanal 2 ----
    case 0x68:
        gCh2.length = 64 - (aValue & 63);
        LoadSquare(gCh2, Reg16(0x68), Reg16(0x6C));
        break;

    case 0x69:
    case 0x6C:
        LoadSquare(gCh2, Reg16(0x68), Reg16(0x6C));
        break;

    case 0x6D:
        LoadSquare(gCh2, Reg16(0x68), Reg16(0x6C));

        if (aValue & 0x80)
            TriggerSquare(gCh2, Reg16(0x68), EFalse);

        break;

    // ---- Kanal 3 ----
    case 0x70:
    case 0x71:
    case 0x72:
    case 0x73:
    case 0x74:
        if (aOffset == 0x72)
            gCh3.length = 256 - aValue;

        LoadWave();
        break;

    case 0x75:
        LoadWave();

        if ((aValue & 0x80) && gCh3.dacOn)
        {
            gCh3.on = ETrue;
            gCh3.index = 0;
            gCh3.timer = gCh3.period;

            if (gCh3.length == 0)
                gCh3.length = 256;
        }

        break;

    // ---- Kanal 4 ----
    case 0x78:
        gCh4.length = 64 - (aValue & 63);
        LoadNoise();
        break;

    case 0x79:
    case 0x7C:
        LoadNoise();
        break;

    case 0x7D:
        LoadNoise();

        if (aValue & 0x80)
        {
            const TInt l = Reg16(0x78);

            gCh4.on = (l & 0xF800) != 0;
            gCh4.vol = (l >> 12) & 15;
            gCh4.envCounter = gCh4.envPace;
            gCh4.lfsr = 0x7FFF;
            gCh4.timer = gCh4.period;

            if (gCh4.length == 0)
                gCh4.length = 64;
        }

        break;

    // ---- SOUNDCNT_H: reset FIFO ----
    case 0x83:
        if (aValue & 0x08) FifoClear(0);
        if (aValue & 0x80) FifoClear(1);
        break;

    default:
        break;
    }
}

TBool NgbaApuReadSpecial(TUint32 aOffset, TUint8& aValue)
{
    if (aOffset == 0x84)
    {
        TUint8 status = static_cast<TUint8>(gNgbaIo[0x84] & 0x80);

        if (gCh1.on) status |= 1;
        if (gCh2.on) status |= 2;
        if (gCh3.on) status |= 4;
        if (gCh4.on) status |= 8;

        aValue = status;
        return ETrue;
    }

    if (aOffset >= 0x90 && aOffset <= 0x9F)
    {
        aValue = gCh3.ram[1 - gCh3.playBank][aOffset - 0x90];
        return ETrue;
    }

    // Register FIFO hanya-tulis.
    if (aOffset >= 0xA0 && aOffset <= 0xA7)
    {
        aValue = 0;
        return ETrue;
    }

    return EFalse;
}

void NgbaApuAdvance(TInt aCycles)
{
    if (!gMixEnabled || aCycles <= 0)
        return;

    // Laju sampel tetap: 16777216 / 32000 = 524.288 siklus.
    const TInt64 cps =
        (static_cast<TInt64>(KCpuClock) << 16) / KNgbaApuSampleRate;

    gSampleAccum += static_cast<TInt64>(aCycles) << 16;

    while (gSampleAccum >= cps)
    {
        gSampleAccum -= cps;
        GenerateSample(static_cast<TInt>(cps >> 16));
    }
}

void NgbaApuTimerOverflow(TInt aTimer)
{
    const TInt cnt_h = Reg16(0x82);

    for (TInt f = 0; f < 2; ++f)
    {
        const TInt sel = (cnt_h >> (f == 0 ? 10 : 14)) & 1;

        if (sel != aTimer)
            continue;

        TFifo& fifo = gFifo[f];

        if (fifo.count > 0)
        {
            fifo.current = fifo.data[fifo.head];
            fifo.head = (fifo.head + 1) & 31;
            --fifo.count;
        }

        // FIFO hampir kosong: minta DMA mengisi 16 byte lagi.
        if (fifo.count <= 16)
            NgbaMemoryRunSoundDma(f);
    }
}

TInt NgbaApuRead(TInt16* aDest, TInt aFrames)
{
    TAutoLock lock;

    const TInt channels = gStereo ? 2 : 1;
    TInt got = 0;

    while (got < aFrames && gRingCount > 0)
    {
        for (TInt c = 0; c < channels; ++c)
            aDest[got * channels + c] = gRing[gRingRead * 2 + c];

        gRingRead = (gRingRead + 1) % KRingFrames;
        --gRingCount;
        ++got;
    }

    for (TInt i = got * channels; i < aFrames * channels; ++i)
        aDest[i] = 0;

    return got;
}

TInt NgbaApuBufferedFrames()
{
    TAutoLock lock;

    return gRingCount;
}
