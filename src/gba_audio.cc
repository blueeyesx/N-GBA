#include "gba_audio.h"

#include <string.h>

namespace
{
    const TUint32 KClockHz = 16777216u;
    const TUint32 KSampleRate = 22050u;
    const TInt KRingFrames = 4096;
    const TInt KRingMask = KRingFrames - 1;
    const TUint32 KAudioStart = 0x04000060u;
    const TUint32 KAudioEnd = 0x0400009Fu;

    struct TChannel
    {
        TUint32 phase;
        TUint32 noiseLfsr;
        TInt length;
        TInt envelopeVolume;
        TInt envelopeTimer;
        TBool enabled;
    };

    TUint8 gRegs[0x48];

    // Direct Sound FIFO A/B: 32-byte hardware FIFOs.
    TUint8 gFifo[2][32];
    TInt gFifoRead[2] = { 0, 0 };
    TInt gFifoWrite[2] = { 0, 0 };
    TInt gFifoCount[2] = { 0, 0 };
    TInt gFifoLastSample[2] = { 0, 0 };
    TChannel gChannels[4];
    TInt16 gPcm[KRingFrames * 2];
    volatile TInt gReadFrame = 0;
    volatile TInt gWriteFrame = 0;
    TUint32 gSamplePhase = 0;
    TUint32 gFrameSequencer = 0;
    TInt gFrameStep = 0;
    TUint8 gDutyStep[4] = { 0, 1, 2, 3 };
    const TUint8 KDuty[4][8] =
    {
        { 0,0,0,0,0,0,0,1 },
        { 1,0,0,0,0,0,0,1 },
        { 1,0,0,0,0,1,1,1 },
        { 0,1,1,1,1,1,1,0 }
    };

    TUint16 ReadReg16(TInt offset)
    {
        return static_cast<TUint16>(
            gRegs[offset] | (static_cast<TUint16>(gRegs[offset + 1]) << 8)
        );
    }

    TInt Frequency(TInt channel)
    {
        TInt low = 0;
        TInt high = 0;
        if (channel == 0) { low = 4; high = 5; }
        else if (channel == 1) { low = 12; high = 13; }
        else if (channel == 2) { low = 20; high = 21; }
        else { low = 28; high = 29; }

        const TInt value = (gRegs[low] | ((gRegs[high] & 7) << 8)) & 2047;
        return value;
    }

    TInt PeriodCycles(TInt channel)
    {
        const TInt f = Frequency(channel);
        if (channel == 2)
            return (2048 - f) * 8;
        if (channel == 3)
        {
            const TInt divisorCode = gRegs[29] & 7;
            const TInt shift = (gRegs[29] >> 4) & 15;
            const TInt base = divisorCode == 0 ? 8 : divisorCode * 16;
            return base << (shift > 10 ? 10 : shift);
        }
        return (2048 - f) * 16;
    }

    void Trigger(TInt channel)
    {
        TChannel& c = gChannels[channel];
        c.phase = 0;
        c.enabled = ETrue;
        c.noiseLfsr = 0x7FFFu;
        c.envelopeVolume = (channel == 0)
            ? ((gRegs[3] >> 4) & 15)
            : (channel == 1 ? ((gRegs[9] >> 4) & 15)
            : (channel == 3 ? ((gRegs[25] >> 4) & 15) : 0));
        c.envelopeTimer = 0;

        if (channel == 0)
            c.length = 64 - (gRegs[2] & 63);
        else if (channel == 1)
            c.length = 64 - (gRegs[8] & 63);
        else if (channel == 2)
            c.length = 256 - gRegs[18];
        else
            c.length = 64 - (gRegs[24] & 63);

        if (c.length <= 0) c.length = 1;
    }

    TInt ChannelSample(TInt channel)
    {
        TChannel& c = gChannels[channel];
        if (!c.enabled || (gRegs[0x24] & 0x80) == 0)
            return 0;

        TInt sample = 0;
        if (channel == 0 || channel == 1)
        {
            const TInt dutyReg = channel == 0 ? 2 : 10;
            const TInt duty = (gRegs[dutyReg] >> 6) & 3;
            const TInt period = PeriodCycles(channel);
            if (period <= 0) return 0;
            const TInt step = static_cast<TInt>((c.phase * 8u) / static_cast<TUint32>(period)) & 7;
            sample = KDuty[duty][step] ? 1 : -1;
            sample *= c.envelopeVolume;
        }
        else if (channel == 2)
        {
            if ((gRegs[18] & 0x80) == 0)
                return 0;
            const TInt period = PeriodCycles(channel);
            if (period <= 0) return 0;
            const TInt step = static_cast<TInt>((c.phase * 32u) / static_cast<TUint32>(period)) & 31;
            const TUint8 packed = gRegs[0x30 + (step >> 1)];
            const TInt nibble = (step & 1) ? (packed & 15) : (packed >> 4);
            const TInt volumeCode = (gRegs[19] >> 5) & 3;
            if (volumeCode == 0) return 0;
            const TInt shift = volumeCode == 1 ? 0 : (volumeCode == 2 ? 1 : 2);
            sample = ((nibble >> shift) & 15) - 8;
        }
        else
        {
            sample = (c.noiseLfsr & 1u) ? -c.envelopeVolume : c.envelopeVolume;
        }
        return sample;
    }

    void AdvanceChannel(TInt channel, TInt cycles)
    {
        TChannel& c = gChannels[channel];
        if (!c.enabled) return;
        const TInt period = PeriodCycles(channel);
        if (period > 0)
        {
            c.phase += static_cast<TUint32>(cycles);
            while (c.phase >= static_cast<TUint32>(period))
            {
                c.phase -= static_cast<TUint32>(period);
                if (channel == 3)
                {
                    const TUint32 bit = (c.noiseLfsr ^ (c.noiseLfsr >> 1)) & 1u;
                    c.noiseLfsr = (c.noiseLfsr >> 1) | (bit << 14);
                    if (gRegs[29] & 8)
                        c.noiseLfsr = (c.noiseLfsr & ~(1u << 6)) | (bit << 6);
                }
            }
        }
    }

    void PushSample(TInt left, TInt right)
    {
        const TInt next = (gWriteFrame + 1) & KRingMask;
        // Single-producer/single-consumer ring: never modify the reader index
        // from the emulation thread. Drop the newest sample on overflow.
        if (next == gReadFrame)
            return;
        gPcm[gWriteFrame * 2] = static_cast<TInt16>(left);
        gPcm[gWriteFrame * 2 + 1] = static_cast<TInt16>(right);
        gWriteFrame = next;
    }

    void GenerateSample(TInt cycles)
    {
        const TUint16 routing = ReadReg16(0x20);
        const TInt psgCode = gRegs[0x22] & 3;
        const TInt psgScale = psgCode == 0 ? 1 : (psgCode == 1 ? 2 : 4);
        const TInt leftVolume = ((gRegs[0x20] >> 4) & 7) + 1;
        const TInt rightVolume = (gRegs[0x20] & 7) + 1;
        TInt left = 0;
        TInt right = 0;

        for (TInt i = 0; i < 4; ++i)
        {
            const TInt v = ChannelSample(i);
            if (routing & (1u << (i + 4))) left += v;
            if (routing & (1u << i)) right += v;
        }

        left = left * psgScale * leftVolume * 64;
        right = right * psgScale * rightVolume * 64;

        // Direct Sound FIFO A/B are signed 8-bit PCM sources.
        // SOUNDCNT_H bits 2/3 select 50%/100% volume.
        // Bits 8/9 route FIFO A to right/left; bits 12/13 route
        // FIFO B to right/left. Timer and FIFO-reset bits are handled
        // by the FIFO/timer paths and are deliberately not used here.
        const TUint16 directControl = ReadReg16(0x22);
        const TInt fifoAVolume = (directControl & 0x0004u) ? 2 : 1;
        const TInt fifoBVolume = (directControl & 0x0008u) ? 2 : 1;

        if (directControl & 0x0200u)
            left += gFifoLastSample[0] * fifoAVolume * 64;
        if (directControl & 0x0100u)
            right += gFifoLastSample[0] * fifoAVolume * 64;
        if (directControl & 0x2000u)
            left += gFifoLastSample[1] * fifoBVolume * 64;
        if (directControl & 0x1000u)
            right += gFifoLastSample[1] * fifoBVolume * 64;

        if (left > 32767) left = 32767;
        if (left < -32768) left = -32768;
        if (right > 32767) right = 32767;
        if (right < -32768) right = -32768;
        PushSample(left, right);

        for (TInt channel = 0; channel < 4; ++channel)
            AdvanceChannel(channel, cycles);
    }
}

void NgbaAudioReset()
{
    memset(gRegs, 0, sizeof(gRegs));
    memset(gChannels, 0, sizeof(gChannels));
    memset(gFifo, 0, sizeof(gFifo));
    gFifoRead[0] = gFifoRead[1] = 0;
    gFifoWrite[0] = gFifoWrite[1] = 0;
    gFifoCount[0] = gFifoCount[1] = 0;
    gFifoLastSample[0] = gFifoLastSample[1] = 0;
    for (TInt i = 0; i < 4; ++i)
        gChannels[i].noiseLfsr = 0x7FFFu;
    // Preserve ring indices; the audio callback drains any short old tail.
    gSamplePhase = 0;
    gFrameSequencer = 0;
    gFrameStep = 0;
}

TUint8 NgbaAudioReadIo8(TUint32 aAddress)
{
    if (aAddress < KAudioStart || aAddress > KAudioEnd)
        return 0;
    const TInt offset = static_cast<TInt>(aAddress - KAudioStart);
    if (offset == 0x24)
    {
        TUint8 status = gRegs[offset] & 0x80;
        for (TInt i = 0; i < 4; ++i)
            if (gChannels[i].enabled) status |= static_cast<TUint8>(1u << i);
        return status;
    }
    return gRegs[offset];
}

void NgbaAudioWriteIo8(TUint32 aAddress, TUint8 aValue)
{
    if (aAddress < KAudioStart || aAddress > KAudioEnd)
        return;
    const TInt offset = static_cast<TInt>(aAddress - KAudioStart);
    if (offset == 0x24)
    {
        if ((aValue & 0x80) == 0)
        {
            NgbaAudioReset();
            return;
        }
        gRegs[offset] = aValue & 0x80;
        return;
    }

    gRegs[offset] = aValue;
    if (offset == 0x23)
    {
        if (aValue & 0x08)
        {
            gFifoRead[0] = gFifoWrite[0] = gFifoCount[0] = 0;
            gFifoLastSample[0] = 0;
        }
        if (aValue & 0x80)
        {
            gFifoRead[1] = gFifoWrite[1] = gFifoCount[1] = 0;
            gFifoLastSample[1] = 0;
        }
        gRegs[offset] &= 0x77;
    }
    if (offset == 0x05 && (aValue & 0x80)) Trigger(0);
    else if (offset == 0x0D && (aValue & 0x80)) Trigger(1);
    else if (offset == 0x15 && (aValue & 0x80)) Trigger(2);
    else if (offset == 0x1D && (aValue & 0x80)) Trigger(3);
}

void NgbaAudioTickCycles(TInt aCycles)
{
    if (aCycles <= 0 || (gRegs[0x24] & 0x80) == 0)
        return;

    gSamplePhase += static_cast<TUint32>(aCycles) * KSampleRate;
    while (gSamplePhase >= KClockHz)
    {
        gSamplePhase -= KClockHz;
        const TInt sampleCycles = static_cast<TInt>(KClockHz / KSampleRate);
        GenerateSample(sampleCycles);

        gFrameSequencer += static_cast<TUint32>(sampleCycles);
        while (gFrameSequencer >= 32768u)
        {
            gFrameSequencer -= 32768u;
            const TInt step = gFrameStep++ & 7;
            for (TInt i = 0; i < 4; ++i)
            {
                TChannel& c = gChannels[i];
                if (!c.enabled) continue;
                const TInt controlOffset =
                    i == 0 ? 5 : (i == 1 ? 13 : (i == 2 ? 21 : 29));

                // Length clocks at 256 Hz (sequencer steps 0, 2, 4, 6).
                if ((step & 1) == 0 &&
                    (gRegs[controlOffset] & 0x40) && c.length > 0)
                {
                    --c.length;
                    if (c.length == 0) c.enabled = EFalse;
                }

                // Envelope clocks at 64 Hz (step 7).
                if (step == 7 && (i == 0 || i == 1 || i == 3))
                {
                    const TInt envOffset = i == 0 ? 3 : (i == 1 ? 9 : 25);
                    const TUint8 env = gRegs[envOffset];
                    const TInt period = (env & 7) == 0 ? 8 : (env & 7);
                    if (c.envelopeTimer > 0)
                        --c.envelopeTimer;
                    if (c.envelopeTimer == 0)
                    {
                        c.envelopeTimer = period;
                        if (env & 8)
                        {
                            if (c.envelopeVolume < 15) ++c.envelopeVolume;
                        }
                        else if (c.envelopeVolume > 0)
                            --c.envelopeVolume;
                    }
                }
            }
        }
    }
}

TInt NgbaAudioReadPcm(TInt16* aDestInterleaved, TInt aMaxFrames)
{
    if (aDestInterleaved == NULL || aMaxFrames <= 0)
        return 0;
    TInt count = 0;
    while (count < aMaxFrames && gReadFrame != gWriteFrame)
    {
        aDestInterleaved[count * 2] = gPcm[gReadFrame * 2];
        aDestInterleaved[count * 2 + 1] = gPcm[gReadFrame * 2 + 1];
        gReadFrame = (gReadFrame + 1) & KRingMask;
        ++count;
    }
    return count;
}

TInt NgbaAudioQueuedFrames()
{
    return (gWriteFrame - gReadFrame) & KRingMask;
}


void NgbaAudioWriteFifo8(TUint32 aAddress, TUint8 aValue)
{
    TInt fifo = -1;
    if (aAddress >= 0x040000A0u && aAddress <= 0x040000A3u)
        fifo = 0;
    else if (aAddress >= 0x040000A4u && aAddress <= 0x040000A7u)
        fifo = 1;
    if (fifo < 0 || gFifoCount[fifo] >= 32)
        return;

    gFifo[fifo][gFifoWrite[fifo]] = aValue;
    gFifoWrite[fifo] = (gFifoWrite[fifo] + 1) & 31;
    ++gFifoCount[fifo];
}

void NgbaAudioTimerOverflow(TInt aTimer)
{
    if (aTimer < 0 || aTimer > 1)
        return;
    const TUint16 control = ReadReg16(0x22);
    for (TInt fifo = 0; fifo < 2; ++fifo)
    {
        const TInt selectedTimer = (control & (fifo == 0 ? 0x0400u : 0x4000u)) ? 1 : 0;
        if (selectedTimer != aTimer)
            continue;
        if (gFifoCount[fifo] > 0)
        {
            gFifoLastSample[fifo] =
                static_cast<TInt8>(gFifo[fifo][gFifoRead[fifo]]);
            gFifoRead[fifo] = (gFifoRead[fifo] + 1) & 31;
            --gFifoCount[fifo];
        }
        else
            gFifoLastSample[fifo] = 0;
    }
}

TBool NgbaAudioFifoNeedsDma(TInt aFifo)
{
    if (aFifo < 0 || aFifo > 1)
        return EFalse;
    return gFifoCount[aFifo] <= 16;
}

void NgbaAudioFifoDmaWrite32(TInt aFifo, TUint32 aValue)
{
    if (aFifo < 0 || aFifo > 1)
        return;
    NgbaAudioWriteFifo8(aFifo == 0 ? 0x040000A0u : 0x040000A4u,
                        static_cast<TUint8>(aValue));
    NgbaAudioWriteFifo8(aFifo == 0 ? 0x040000A0u : 0x040000A4u,
                        static_cast<TUint8>(aValue >> 8));
    NgbaAudioWriteFifo8(aFifo == 0 ? 0x040000A0u : 0x040000A4u,
                        static_cast<TUint8>(aValue >> 16));
    NgbaAudioWriteFifo8(aFifo == 0 ? 0x040000A0u : 0x040000A4u,
                        static_cast<TUint8>(aValue >> 24));
}
