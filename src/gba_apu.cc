
#include "gba_apu.h"
#include "gba_memory.h"

#include <e32std.h>
#include <string.h>

// Penghalang kompiler untuk ring buffer antar-thread (satu inti CPU).
#if defined(__GNUC__)
#define NGBA_BARRIER() __asm__ __volatile__("" ::: "memory")
#else
#define NGBA_BARRIER() ((void)0)
#endif

namespace
{
    const TUint32 KCpuHz = 16777216u;
    const TInt KSeqCycles = 32768;      // frame sequencer 512 Hz

    const TInt KCyclesPerSampleBase =
        static_cast<TInt>(KCpuHz / static_cast<TUint32>(KNgbaApuSampleRate));
    const TInt KCyclesPerSampleRem =
        static_cast<TInt>(KCpuHz % static_cast<TUint32>(KNgbaApuSampleRate));

    const TInt KRingFrames = 8192;      // harus pangkat dua (~370 ms)
    const TInt KRingMask = KRingFrames - 1;

    const TInt KRegBase = 0x60;
    const TInt KRegCount = 0x48;        // 0x60 .. 0xA7
    const TInt KFifoSize = 32;
    const TInt KMaxEventsPerTimer = 32;

    // Pola siklus kerja gelombang persegi (8 langkah).
    const TUint8 KDuty[4] = { 0x01, 0x81, 0x87, 0x7E };

    // ----------------------------------------------------------
    // KEADAAN
    // ----------------------------------------------------------

    TUint8 gReg[KRegCount];
    TUint8 gWave[2][16];

    struct TSquare
    {
        TBool active;
        TBool dac;
        TBool hasSweep;
        TInt  duty;
        TInt  phase;
        TInt  timer;
        TInt  freq;
        TInt  length;
        TBool lenEnable;
        TInt  vol;
        TInt  initVol;
        TInt  envDir;
        TInt  envPeriod;
        TInt  envTimer;
        // Sweep (hanya kanal 1)
        TInt  sweepPeriod;
        TInt  sweepShift;
        TInt  sweepDir;
        TInt  sweepTimer;
        TInt  shadow;
        TBool sweepOn;
    };

    struct TWave
    {
        TBool active;
        TBool dac;
        TBool dim64;
        TInt  bank;
        TInt  pos;
        TInt  timer;
        TInt  freq;
        TInt  length;
        TBool lenEnable;
        TInt  volCode;
        TBool force75;
    };

    struct TNoise
    {
        TBool active;
        TBool dac;
        TInt  length;
        TBool lenEnable;
        TInt  vol;
        TInt  initVol;
        TInt  envDir;
        TInt  envPeriod;
        TInt  envTimer;
        TInt  divider;
        TInt  shift;
        TBool width7;
        TUint32 lfsr;
        TInt  timer;
    };

    TSquare gSq[2];
    TWave   gWv;
    TNoise  gNz;

    TBool gMaster = EFalse;
    TInt  gSeqStep = 0;
    TInt  gSeqAcc = 0;

    // Nilai register yang dipakai mixer (di-cache saat register ditulis).
    TUint16 gCntL = 0;
    TUint16 gCntH = 0;
    TInt    gBias = 0x200;

    // FIFO Direct Sound.
    TInt8 gFifo[2][KFifoSize];
    TInt  gFifoRd[2];
    TInt  gFifoCnt[2];
    TInt  gFifoCur[2];

    // Peristiwa overflow timer 0/1 pada potongan waktu berjalan.
    TInt gEvRemain[2];
    TInt gEvNext[2];
    TInt gEvPeriod[2];

    // Waktu keluaran.
    TUint32 gSampleAcc = 0;
    TInt    gCycFrac = 0;

    // Penyaring DC (high-pass sederhana, ~14 Hz).
    TInt gHpL = 0, gHpR = 0, gPrevL = 0, gPrevR = 0;

    // Pengaturan pengguna (dibaca dari thread lain, jadi volatile).
    volatile TInt gOutputActive = 0;
    volatile TInt gStereo = 1;
    volatile TInt gVolumePercent = 100;
    volatile TInt gGain = 256;          // 0..256

    // Ring buffer stereo.
    TInt16 gRing[KRingFrames * 2];
    volatile TUint32 gRingW = 0;
    volatile TUint32 gRingR = 0;

    // ----------------------------------------------------------
    // BANTUAN
    // ----------------------------------------------------------

    inline TInt SquarePeriod(TInt aFreq)
    {
        return 16 * (2048 - aFreq);
    }

    inline TInt WavePeriod(TInt aFreq)
    {
        return 8 * (2048 - aFreq);
    }

    inline TInt NoisePeriod(const TNoise& aN)
    {
        const TInt base = (aN.divider == 0) ? 32 : 64 * aN.divider;
        return base << aN.shift;
    }

    inline TInt ClampInt(TInt aV, TInt aMin, TInt aMax)
    {
        if (aV < aMin)
            return aMin;
        if (aV > aMax)
            return aMax;
        return aV;
    }

    void ClearChannels()
    {
        Mem::FillZ(gSq, sizeof(gSq));
        Mem::FillZ(&gWv, sizeof(gWv));
        Mem::FillZ(&gNz, sizeof(gNz));

        gSq[0].hasSweep = ETrue;
        gNz.lfsr = 0x7FFFu;
        gSeqStep = 0;
        gSeqAcc = 0;
    }

    void UpdateCachedRegisters()
    {
        gCntL = static_cast<TUint16>(
            gReg[0x80 - KRegBase] | (gReg[0x81 - KRegBase] << 8));
        gCntH = static_cast<TUint16>(
            gReg[0x82 - KRegBase] | (gReg[0x83 - KRegBase] << 8));
        gBias = (gReg[0x88 - KRegBase] |
                 ((gReg[0x89 - KRegBase] & 0x03) << 8)) & 0x3FF;
    }

    void ResetFifo(TInt aCh)
    {
        gFifoRd[aCh] = 0;
        gFifoCnt[aCh] = 0;
        gFifoCur[aCh] = 0;
        Mem::FillZ(gFifo[aCh], KFifoSize);
    }

    void FifoPush(TInt aCh, TUint8 aValue)
    {
        if (gFifoCnt[aCh] >= KFifoSize)
            return;

        const TInt pos = (gFifoRd[aCh] + gFifoCnt[aCh]) & (KFifoSize - 1);
        gFifo[aCh][pos] = static_cast<TInt8>(aValue);
        ++gFifoCnt[aCh];
    }

    // ----------------------------------------------------------
    // PEMICU (TRIGGER) KANAL
    // ----------------------------------------------------------

    TInt SweepCalc(const TSquare& aS)
    {
        const TInt delta = aS.shadow >> aS.sweepShift;
        return aS.sweepDir ? (aS.shadow - delta) : (aS.shadow + delta);
    }

    void TriggerSquare(TInt aIndex)
    {
        TSquare& s = gSq[aIndex];

        s.active = s.dac;

        if (s.length == 0)
            s.length = 64;

        s.timer = SquarePeriod(s.freq);
        s.vol = s.initVol;
        s.envTimer = (s.envPeriod != 0) ? s.envPeriod : 8;

        if (s.hasSweep)
        {
            s.shadow = s.freq;
            s.sweepTimer = (s.sweepPeriod != 0) ? s.sweepPeriod : 8;
            s.sweepOn = (s.sweepPeriod != 0 || s.sweepShift != 0);

            if (s.sweepShift != 0 && SweepCalc(s) > 2047)
                s.active = EFalse;
        }
    }

    void TriggerWave()
    {
        gWv.active = gWv.dac;

        if (gWv.length == 0)
            gWv.length = 256;

        gWv.pos = 0;
        gWv.timer = WavePeriod(gWv.freq);
    }

    void TriggerNoise()
    {
        gNz.active = gNz.dac;

        if (gNz.length == 0)
            gNz.length = 64;

        gNz.vol = gNz.initVol;
        gNz.envTimer = (gNz.envPeriod != 0) ? gNz.envPeriod : 8;
        gNz.lfsr = gNz.width7 ? 0x7Fu : 0x7FFFu;
        gNz.timer = NoisePeriod(gNz);
    }

    // ----------------------------------------------------------
    // FRAME SEQUENCER (512 Hz)
    // ----------------------------------------------------------

    void ClockSquareLength(TSquare& aS)
    {
        if (aS.lenEnable && aS.length > 0)
        {
            if (--aS.length == 0)
                aS.active = EFalse;
        }
    }

    void ClockEnvelope(TInt& aVol, TInt& aTimer, TInt aPeriod, TInt aDir)
    {
        if (aPeriod == 0)
            return;

        if (--aTimer <= 0)
        {
            aTimer = aPeriod;

            if (aDir)
            {
                if (aVol < 15)
                    ++aVol;
            }
            else
            {
                if (aVol > 0)
                    --aVol;
            }
        }
    }

    void ClockSweep()
    {
        TSquare& s = gSq[0];

        if (!s.active || !s.sweepOn)
            return;

        if (--s.sweepTimer > 0)
            return;

        s.sweepTimer = (s.sweepPeriod != 0) ? s.sweepPeriod : 8;

        if (s.sweepPeriod == 0)
            return;

        const TInt next = SweepCalc(s);

        if (next > 2047)
        {
            s.active = EFalse;
            return;
        }

        if (s.sweepShift != 0)
        {
            s.shadow = next;
            s.freq = next;

            if (SweepCalc(s) > 2047)
                s.active = EFalse;
        }
    }

    void ClockSequencer()
    {
        const TInt step = gSeqStep;

        if ((step & 1) == 0)
        {
            ClockSquareLength(gSq[0]);
            ClockSquareLength(gSq[1]);

            if (gWv.lenEnable && gWv.length > 0)
            {
                if (--gWv.length == 0)
                    gWv.active = EFalse;
            }

            if (gNz.lenEnable && gNz.length > 0)
            {
                if (--gNz.length == 0)
                    gNz.active = EFalse;
            }
        }

        if (step == 2 || step == 6)
            ClockSweep();

        if (step == 7)
        {
            ClockEnvelope(
                gSq[0].vol, gSq[0].envTimer,
                gSq[0].envPeriod, gSq[0].envDir);
            ClockEnvelope(
                gSq[1].vol, gSq[1].envTimer,
                gSq[1].envPeriod, gSq[1].envDir);
            ClockEnvelope(
                gNz.vol, gNz.envTimer,
                gNz.envPeriod, gNz.envDir);
        }

        gSeqStep = (step + 1) & 7;
    }

    // ----------------------------------------------------------
    // PEMBANGKIT KANAL
    // ----------------------------------------------------------

    void AdvanceSquare(TSquare& aS, TInt aCycles)
    {
        if (!aS.active)
            return;

        if (aCycles < aS.timer)
        {
            aS.timer -= aCycles;
            return;
        }

        const TInt period = SquarePeriod(aS.freq);
        const TInt rem = aCycles - aS.timer;

        aS.timer = period - (rem % period);
        aS.phase = (aS.phase + 1 + rem / period) & 7;
    }

    inline TInt SquareOut(const TSquare& aS)
    {
        if (!aS.active)
            return 0;

        return ((KDuty[aS.duty] >> aS.phase) & 1) ? aS.vol : 0;
    }

    void AdvanceWave(TInt aCycles)
    {
        if (!gWv.active)
            return;

        if (aCycles < gWv.timer)
        {
            gWv.timer -= aCycles;
            return;
        }

        const TInt period = WavePeriod(gWv.freq);
        const TInt rem = aCycles - gWv.timer;

        gWv.timer = period - (rem % period);
        gWv.pos = (gWv.pos + 1 + rem / period) &
                  (gWv.dim64 ? 63 : 31);
    }

    inline TInt WaveOut()
    {
        if (!gWv.active)
            return 0;

        const TInt bank = gWv.dim64 ? (gWv.pos >> 5) : gWv.bank;
        const TInt idx = gWv.pos & 31;
        const TUint8 byte = gWave[bank][idx >> 1];
        const TInt nibble = (idx & 1) ? (byte & 0x0F) : (byte >> 4);

        if (gWv.force75)
            return (nibble * 3) >> 2;

        switch (gWv.volCode)
        {
        case 1:  return nibble;
        case 2:  return nibble >> 1;
        case 3:  return nibble >> 2;
        default: return 0;
        }
    }

    void AdvanceNoise(TInt aCycles)
    {
        if (!gNz.active)
            return;

        if (aCycles < gNz.timer)
        {
            gNz.timer -= aCycles;
            return;
        }

        const TInt period = NoisePeriod(gNz);
        const TInt rem = aCycles - gNz.timer;
        TInt steps = 1 + rem / period;

        gNz.timer = period - (rem % period);

        const TInt topBit = gNz.width7 ? 6 : 14;
        TUint32 lfsr = gNz.lfsr;

        while (steps-- > 0)
        {
            const TUint32 bit = (lfsr ^ (lfsr >> 1)) & 1u;
            lfsr = (lfsr >> 1) | (bit << topBit);
        }

        gNz.lfsr = lfsr;
    }

    inline TInt NoiseOut()
    {
        if (!gNz.active)
            return 0;

        return (gNz.lfsr & 1u) ? 0 : gNz.vol;
    }

    // ----------------------------------------------------------
    // RING BUFFER
    // ----------------------------------------------------------

    inline void PushFrame(TInt aL, TInt aR)
    {
        const TUint32 w = gRingW;
        const TUint32 r = gRingR;

        if ((w - r) >= static_cast<TUint32>(KRingFrames))
            return;                    // penuh: buang sampel baru

        const TInt pos = static_cast<TInt>(w & KRingMask) * 2;

        gRing[pos] = static_cast<TInt16>(aL);
        gRing[pos + 1] = static_cast<TInt16>(aR);

        NGBA_BARRIER();
        gRingW = w + 1;
    }

    // ----------------------------------------------------------
    // MIXER: satu frame keluaran
    // ----------------------------------------------------------

    void EmitSample()
    {
        TInt cycles = KCyclesPerSampleBase;

        gCycFrac += KCyclesPerSampleRem;

        if (gCycFrac >= KNgbaApuSampleRate)
        {
            gCycFrac -= KNgbaApuSampleRate;
            ++cycles;
        }

        // Frame sequencer.
        gSeqAcc += cycles;

        while (gSeqAcc >= KSeqCycles)
        {
            gSeqAcc -= KSeqCycles;
            ClockSequencer();
        }

        if (!gMaster)
        {
            // Master mati: keluarkan keheningan, tetapi jaga aliran waktu.
            gHpL -= gHpL >> 4;
            gHpR -= gHpR >> 4;
            PushFrame(0, 0);
            return;
        }

        AdvanceSquare(gSq[0], cycles);
        AdvanceSquare(gSq[1], cycles);
        AdvanceWave(cycles);
        AdvanceNoise(cycles);

        const TInt c1 = SquareOut(gSq[0]);
        const TInt c2 = SquareOut(gSq[1]);
        const TInt c3 = WaveOut();
        const TInt c4 = NoiseOut();

        TInt psgL = 0;
        TInt psgR = 0;

        if (gCntL & 0x0100u) psgR += c1;
        if (gCntL & 0x0200u) psgR += c2;
        if (gCntL & 0x0400u) psgR += c3;
        if (gCntL & 0x0800u) psgR += c4;
        if (gCntL & 0x1000u) psgL += c1;
        if (gCntL & 0x2000u) psgL += c2;
        if (gCntL & 0x4000u) psgL += c3;
        if (gCntL & 0x8000u) psgL += c4;

        psgR *= static_cast<TInt>(gCntL & 7u) + 1;
        psgL *= static_cast<TInt>((gCntL >> 4) & 7u) + 1;

        switch (gCntH & 3u)
        {
        case 0:  psgL >>= 2; psgR >>= 2; break;
        case 1:  psgL >>= 1; psgR >>= 1; break;
        default: break;
        }

        // Direct Sound: sampel 8-bit bertanda, 100% = x4, 50% = x2.
        TInt dsL = 0;
        TInt dsR = 0;

        const TInt a = gFifoCur[0] * ((gCntH & 0x0004u) ? 4 : 2);
        const TInt b = gFifoCur[1] * ((gCntH & 0x0008u) ? 4 : 2);

        if (gCntH & 0x0200u) dsL += a;
        if (gCntH & 0x0100u) dsR += a;
        if (gCntH & 0x2000u) dsL += b;
        if (gCntH & 0x1000u) dsR += b;

        // SOUNDBIAS + penjepitan 10-bit, lalu pusatkan kembali.
        TInt l = ClampInt(gBias + psgL + dsL, 0, 0x3FF) - gBias;
        TInt r = ClampInt(gBias + psgR + dsR, 0, 0x3FF) - gBias;

        l <<= 6;
        r <<= 6;

        if (!gStereo)
        {
            const TInt m = (l + r) >> 1;
            l = m;
            r = m;
        }

        // Buang komponen DC (PSG selalu bernilai positif).
        gHpL = l - gPrevL + gHpL - (gHpL >> 8);
        gHpR = r - gPrevR + gHpR - (gHpR >> 8);
        gPrevL = l;
        gPrevR = r;

        const TInt gain = gGain;

        l = (gHpL * gain) >> 8;
        r = (gHpR * gain) >> 8;

        PushFrame(
            ClampInt(l, -32768, 32767),
            ClampInt(r, -32768, 32767));
    }

    // Maju aCycles siklus; sampel dihasilkan bila ada perangkat keluaran.
    void Consume(TInt aCycles)
    {
        if (!gOutputActive)
            return;

        while (aCycles > 0)
        {
            const TInt slice = (aCycles > 65536) ? 65536 : aCycles;
            aCycles -= slice;

            gSampleAcc += static_cast<TUint32>(slice) *
                          static_cast<TUint32>(KNgbaApuSampleRate);

            while (gSampleAcc >= KCpuHz)
            {
                gSampleAcc -= KCpuHz;
                EmitSample();
            }
        }
    }

    // ----------------------------------------------------------
    // TIMER -> FIFO
    // ----------------------------------------------------------

    void OnTimerOverflow(TInt aTimer)
    {
        for (TInt ch = 0; ch < 2; ++ch)
        {
            const TInt select = (gCntH >> (10 + ch * 4)) & 1;

            if (select != aTimer)
                continue;

            if (gFifoCnt[ch] > 0)
            {
                gFifoCur[ch] = gFifo[ch][gFifoRd[ch]];
                gFifoRd[ch] = (gFifoRd[ch] + 1) & (KFifoSize - 1);
                --gFifoCnt[ch];
            }

            // Setengah kosong: minta DMA mengisi 4 word lagi.
            if (gFifoCnt[ch] <= 16)
                NgbaMemoryRunFifoDma(ch);
        }
    }
}

// ---------------------------------------------------------
// API
// ---------------------------------------------------------

void NgbaApuReset()
{
    Mem::FillZ(gReg, sizeof(gReg));
    Mem::FillZ(gWave, sizeof(gWave));

    ClearChannels();

    gMaster = EFalse;

    ResetFifo(0);
    ResetFifo(1);

    gReg[0x88 - KRegBase] = 0x00;
    gReg[0x89 - KRegBase] = 0x02;       // SOUNDBIAS = 0x0200

    UpdateCachedRegisters();

    gEvRemain[0] = gEvRemain[1] = 0;
    gEvNext[0] = gEvNext[1] = 0;
    gEvPeriod[0] = gEvPeriod[1] = 1;

    gSampleAcc = 0;
    gCycFrac = 0;
    gHpL = gHpR = gPrevL = gPrevR = 0;

    NgbaApuFlush();
}

void NgbaApuWrite8(TUint32 aOffset, TUint8 aValue)
{
    if (aOffset < static_cast<TUint32>(KRegBase) ||
        aOffset >= static_cast<TUint32>(KRegBase + KRegCount))
        return;

    // RAM gelombang: CPU mengakses bank yang TIDAK sedang diputar.
    if (aOffset >= 0x90u && aOffset <= 0x9Fu)
    {
        const TInt bank = gWv.bank ^ 1;
        gWave[bank][aOffset - 0x90u] = aValue;
        return;
    }

    // FIFO Direct Sound A (0xA0-0xA3) dan B (0xA4-0xA7).
    if (aOffset >= 0xA0u)
    {
        FifoPush((aOffset >= 0xA4u) ? 1 : 0, aValue);
        return;
    }

    const TInt o = static_cast<TInt>(aOffset);

    // SOUNDCNT_X: hanya bit 7 (master enable) yang bisa ditulis.
    if (o == 0x84)
    {
        const TBool on = (aValue & 0x80u) != 0;

        if (!on && gMaster)
        {
            // Mematikan master mengosongkan semua register PSG.
            Mem::FillZ(&gReg[0x60 - KRegBase], 0x80 - 0x60 + 2);
            ClearChannels();
        }

        gMaster = on;
        gReg[o - KRegBase] = static_cast<TUint8>(aValue & 0x80u);
        return;
    }

    // SOUNDCNT_H (0x82/0x83) dan SOUNDBIAS (0x88/0x89) selalu bisa ditulis.
    if (o == 0x82 || o == 0x83 || o == 0x88 || o == 0x89 ||
        o == 0x85 || o == 0x86 || o == 0x87 ||
        o == 0x8A || o == 0x8B || o == 0x8C || o == 0x8D ||
        o == 0x8E || o == 0x8F)
    {
        gReg[o - KRegBase] = aValue;

        if (o == 0x83)
        {
            // Bit 11 / bit 15: kosongkan FIFO A / B.
            if (aValue & 0x08u)
                ResetFifo(0);

            if (aValue & 0x80u)
                ResetFifo(1);

            gReg[o - KRegBase] &= 0x77;   // bit reset tidak tersimpan
        }

        UpdateCachedRegisters();
        return;
    }

    // Register PSG tidak bisa ditulis selama master mati.
    if (!gMaster)
        return;

    gReg[o - KRegBase] = aValue;

    switch (o)
    {
    // ---------------- Kanal 1 ----------------
    case 0x60:
        gSq[0].sweepShift = aValue & 7;
        gSq[0].sweepDir = (aValue >> 3) & 1;
        gSq[0].sweepPeriod = (aValue >> 4) & 7;
        break;

    case 0x62:
        gSq[0].length = 64 - (aValue & 0x3F);
        gSq[0].duty = aValue >> 6;
        break;

    case 0x63:
        gSq[0].initVol = aValue >> 4;
        gSq[0].envDir = (aValue >> 3) & 1;
        gSq[0].envPeriod = aValue & 7;
        gSq[0].dac = (aValue & 0xF8u) != 0;

        if (!gSq[0].dac)
            gSq[0].active = EFalse;
        break;

    case 0x64:
        gSq[0].freq = (gSq[0].freq & 0x700) | aValue;
        break;

    case 0x65:
        gSq[0].freq = (gSq[0].freq & 0x0FF) | ((aValue & 7) << 8);
        gSq[0].lenEnable = (aValue & 0x40u) != 0;

        if (aValue & 0x80u)
            TriggerSquare(0);
        break;

    // ---------------- Kanal 2 ----------------
    case 0x68:
        gSq[1].length = 64 - (aValue & 0x3F);
        gSq[1].duty = aValue >> 6;
        break;

    case 0x69:
        gSq[1].initVol = aValue >> 4;
        gSq[1].envDir = (aValue >> 3) & 1;
        gSq[1].envPeriod = aValue & 7;
        gSq[1].dac = (aValue & 0xF8u) != 0;

        if (!gSq[1].dac)
            gSq[1].active = EFalse;
        break;

    case 0x6C:
        gSq[1].freq = (gSq[1].freq & 0x700) | aValue;
        break;

    case 0x6D:
        gSq[1].freq = (gSq[1].freq & 0x0FF) | ((aValue & 7) << 8);
        gSq[1].lenEnable = (aValue & 0x40u) != 0;

        if (aValue & 0x80u)
            TriggerSquare(1);
        break;

    // ---------------- Kanal 3 (wave) ----------------
    case 0x70:
        gWv.dim64 = (aValue & 0x20u) != 0;
        gWv.bank = (aValue >> 6) & 1;
        gWv.dac = (aValue & 0x80u) != 0;

        if (!gWv.dac)
            gWv.active = EFalse;
        break;

    case 0x72:
        gWv.length = 256 - aValue;
        break;

    case 0x73:
        gWv.volCode = (aValue >> 5) & 3;
        gWv.force75 = (aValue & 0x80u) != 0;
        break;

    case 0x74:
        gWv.freq = (gWv.freq & 0x700) | aValue;
        break;

    case 0x75:
        gWv.freq = (gWv.freq & 0x0FF) | ((aValue & 7) << 8);
        gWv.lenEnable = (aValue & 0x40u) != 0;

        if (aValue & 0x80u)
            TriggerWave();
        break;

    // ---------------- Kanal 4 (noise) ----------------
    case 0x78:
        gNz.length = 64 - (aValue & 0x3F);
        break;

    case 0x79:
        gNz.initVol = aValue >> 4;
        gNz.envDir = (aValue >> 3) & 1;
        gNz.envPeriod = aValue & 7;
        gNz.dac = (aValue & 0xF8u) != 0;

        if (!gNz.dac)
            gNz.active = EFalse;
        break;

    case 0x7C:
        gNz.divider = aValue & 7;
        gNz.width7 = (aValue & 0x08u) != 0;
        gNz.shift = (aValue >> 4) & 15;
        break;

    case 0x7D:
        gNz.lenEnable = (aValue & 0x40u) != 0;

        if (aValue & 0x80u)
            TriggerNoise();
        break;

    // ---------------- Mixer PSG ----------------
    case 0x80:
    case 0x81:
        UpdateCachedRegisters();
        break;

    default:
        break;
    }
}

TUint8 NgbaApuRead8(TUint32 aOffset)
{
    if (aOffset < static_cast<TUint32>(KRegBase) ||
        aOffset >= static_cast<TUint32>(KRegBase + KRegCount))
        return 0;

    if (aOffset >= 0x90u && aOffset <= 0x9Fu)
        return gWave[gWv.bank ^ 1][aOffset - 0x90u];

    if (aOffset >= 0xA0u)
        return 0;

    if (aOffset == 0x84u)
    {
        TUint8 value = gMaster ? 0x80 : 0x00;

        if (gMaster)
        {
            if (gSq[0].active) value |= 0x01;
            if (gSq[1].active) value |= 0x02;
            if (gWv.active)    value |= 0x04;
            if (gNz.active)    value |= 0x08;
        }

        return value;
    }

    return gReg[aOffset - KRegBase];
}

void NgbaApuTimerOverflow(
    TInt aTimer,
    TInt aCount,
    TInt aFirstCycle,
    TInt aPeriodCycles
)
{
    if (aTimer < 0 || aTimer > 1 || aCount <= 0)
        return;

    if (aCount > KMaxEventsPerTimer)
        aCount = KMaxEventsPerTimer;

    gEvRemain[aTimer] = aCount;
    gEvNext[aTimer] = (aFirstCycle < 0) ? 0 : aFirstCycle;
    gEvPeriod[aTimer] = (aPeriodCycles < 1) ? 1 : aPeriodCycles;
}

void NgbaApuAdvance(TInt aCycles)
{
    if (aCycles <= 0)
        return;

    TInt now = 0;

    for (;;)
    {
        TInt which = -1;
        TInt when = aCycles;

        for (TInt t = 0; t < 2; ++t)
        {
            if (gEvRemain[t] <= 0)
                continue;

            const TInt time =
                (gEvNext[t] > aCycles) ? aCycles : gEvNext[t];

            if (which < 0 || time < when)
            {
                which = t;
                when = time;
            }
        }

        if (which < 0)
            break;

        if (when > now)
        {
            Consume(when - now);
            now = when;
        }

        gEvNext[which] += gEvPeriod[which];
        --gEvRemain[which];

        OnTimerOverflow(which);
    }

    if (aCycles > now)
        Consume(aCycles - now);

    gEvRemain[0] = 0;
    gEvRemain[1] = 0;
}

// ---------------------------------------------------------
// PENGATURAN PENGGUNA
// ---------------------------------------------------------

void NgbaApuSetOutputActive(TBool aActive)
{
    if (aActive && !gOutputActive)
    {
        gSampleAcc = 0;
        gHpL = gHpR = gPrevL = gPrevR = 0;
    }

    gOutputActive = aActive ? 1 : 0;
}

TBool NgbaApuOutputActive()
{
    return gOutputActive != 0;
}

void NgbaApuSetVolume(TInt aPercent)
{
    gVolumePercent = ClampInt(aPercent, 0, 100);
    gGain = (gVolumePercent * 256) / 100;
}

TInt NgbaApuVolume()
{
    return gVolumePercent;
}

void NgbaApuSetStereo(TBool aStereo)
{
    gStereo = aStereo ? 1 : 0;
}

TBool NgbaApuStereo()
{
    return gStereo != 0;
}

// ---------------------------------------------------------
// RING BUFFER (sisi pembaca)
// ---------------------------------------------------------

TInt NgbaApuReadFrames(TInt16* aDest, TInt aFrames)
{
    if (aDest == NULL || aFrames <= 0)
        return 0;

    const TUint32 r = gRingR;
    const TUint32 w = gRingW;

    NGBA_BARRIER();

    const TUint32 avail = w - r;

    if (avail > static_cast<TUint32>(KRingFrames))
    {
        // Ring buffer baru di-flush saat pembacaan: sinkronkan ulang.
        gRingR = w;
        return 0;
    }

    TInt n = aFrames;

    if (static_cast<TUint32>(n) > avail)
        n = static_cast<TInt>(avail);

    for (TInt i = 0; i < n; ++i)
    {
        const TInt pos =
            static_cast<TInt>((r + static_cast<TUint32>(i)) & KRingMask) * 2;

        aDest[i * 2] = gRing[pos];
        aDest[i * 2 + 1] = gRing[pos + 1];
    }

    NGBA_BARRIER();
    gRingR = r + static_cast<TUint32>(n);

    return n;
}

TInt NgbaApuBufferedFrames()
{
    const TUint32 avail = gRingW - gRingR;

    if (avail > static_cast<TUint32>(KRingFrames))
        return 0;

    return static_cast<TInt>(avail);
}

void NgbaApuFlush()
{
    gRingR = gRingW;
}

void NgbaApuTrimTo(TInt aKeepFrames)
{
    const TUint32 w = gRingW;
    const TUint32 avail = w - gRingR;

    if (aKeepFrames < 0)
        aKeepFrames = 0;

    if (avail <= static_cast<TUint32>(KRingFrames) &&
        avail > static_cast<TUint32>(aKeepFrames))
    {
        gRingR = w - static_cast<TUint32>(aKeepFrames);
    }
}

TUint32 NgbaApuStatus()
{
    TUint32 status = 0;

    if (gMaster)       status |= 0x01;
    if (gSq[0].active) status |= 0x02;
    if (gSq[1].active) status |= 0x04;
    if (gWv.active)    status |= 0x08;
    if (gNz.active)    status |= 0x10;
    if (gFifoCnt[0] > 0) status |= 0x100;
    if (gFifoCnt[1] > 0) status |= 0x200;

    return status;
}
