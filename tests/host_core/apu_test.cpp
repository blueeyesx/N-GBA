// Tes APU (suara) di PC. Dibangun oleh run.sh bersama inti emulator.
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <vector>
#include "e32std.h"
#include "gba_memory.h"
#include "gba_apu.h"

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("  FAIL: %s\n", msg); fails++; } \
                           else printf("  ok:   %s\n", msg); } while (0)

static TUint8 rom[0x1000];

struct Pcm { std::vector<int> l, r; };

// Menjalankan aCycles siklus CPU dalam potongan 960/272 siklus (seperti
// satu scanline) dan mengumpulkan keluaran APU.
static void Run(TInt aCycles, Pcm& aOut)
{
    static TInt16 buf[4096 * 2];
    TInt done = 0;
    bool hdraw = true;

    while (done < aCycles)
    {
        const TInt chunk = hdraw ? 960 : 272;
        hdraw = !hdraw;
        NgbaMemoryTickTimers(chunk);
        done += chunk;

        for (;;)
        {
            const TInt n = NgbaApuReadFrames(buf, 4096);
            if (n <= 0) break;
            for (TInt i = 0; i < n; ++i)
            {
                aOut.l.push_back(buf[i * 2]);
                aOut.r.push_back(buf[i * 2 + 1]);
            }
        }
    }
}

static void Setup()
{
    NgbaMemoryInit(rom, sizeof rom);     // juga me-reset APU
    NgbaApuSetVolume(100);
    NgbaApuSetStereo(1);
    NgbaApuSetOutputActive(1);
    NgbaApuFlush();
}

static double Freq(const std::vector<int>& v, size_t from, size_t to)
{
    double mean = 0;
    for (size_t i = from; i < to; ++i) mean += v[i];
    mean /= double(to - from);

    int crossings = 0;
    for (size_t i = from + 1; i < to; ++i)
        if (v[i - 1] < mean && v[i] >= mean) ++crossings;

    return crossings * double(KNgbaApuSampleRate) / double(to - from);
}

static int Peak(const std::vector<int>& v, size_t from, size_t to)
{
    int p = 0;
    for (size_t i = from; i < to && i < v.size(); ++i)
        if (abs(v[i]) > p) p = abs(v[i]);
    return p;
}

static double Rms(const std::vector<int>& v, size_t from, size_t to)
{
    double s = 0;
    size_t n = 0;
    for (size_t i = from; i < to && i < v.size(); ++i) { s += double(v[i]) * v[i]; ++n; }
    return n ? sqrt(s / n) : 0;
}

static const TInt KOneSecond = 16777216;
static size_t Ms(int ms) { return size_t(KNgbaApuSampleRate) * ms / 1000; }

int main()
{
    printf("[1] Kanal 1: gelombang persegi 440 Hz\n");
    {
        Setup();
        NgbaMemoryWrite8(0x04000084, 0x80);
        NgbaMemoryWrite16(0x04000080, 0xFF77);     // vol 7/7, semua kanal L+R
        NgbaMemoryWrite16(0x04000082, 0x0002);     // PSG 100%
        NgbaMemoryWrite16(0x04000062, 0xF000 | (2 << 6)); // duty 50%, vol 15
        NgbaMemoryWrite16(0x04000064, 1750 | 0x8000);
        Pcm o; Run(KOneSecond, o);
        const double f = Freq(o.l, Ms(300), Ms(900));
        printf("  frekuensi terukur = %.1f Hz (target 439.8)\n", f);
        CHECK(fabs(f - 439.8) < 5.0, "frekuensi 440 Hz +/- 5 Hz");
        printf("  puncak = %d (1 kanal PSG, vol 15 x master 7: ~3840 setelah penyaring DC)\n", Peak(o.l, Ms(300), Ms(900)));
        CHECK(Peak(o.l, Ms(300), Ms(900)) > 3000, "amplitudo terdengar");
        CHECK(o.l.size() > 21500 && o.l.size() < 22600, "~22050 frame per detik");
        CHECK((NgbaMemoryRead8(0x04000084) & 0x81) == 0x81, "SOUNDCNT_X: master on + kanal 1 aktif");
    }

    printf("[2] Length counter menghentikan kanal\n");
    {
        Setup();
        NgbaMemoryWrite8(0x04000084, 0x80);
        NgbaMemoryWrite16(0x04000080, 0xFF77);
        NgbaMemoryWrite16(0x04000082, 0x0002);
        NgbaMemoryWrite16(0x04000062, 0xF000 | (2 << 6) | 48);  // length = 16 langkah
        NgbaMemoryWrite16(0x04000064, 1750 | 0x8000 | 0x4000);  // length enable
        Pcm o; Run(KOneSecond / 33, o);                          // ~30 ms
        CHECK((NgbaMemoryRead8(0x04000084) & 1) == 1, "30 ms: kanal masih aktif");
        Pcm o2; Run(KOneSecond / 10, o2);                        // +100 ms
        CHECK((NgbaMemoryRead8(0x04000084) & 1) == 0, "130 ms: kanal berhenti sendiri (62,5 ms)");
    }

    printf("[3] Envelope menurun\n");
    {
        Setup();
        NgbaMemoryWrite8(0x04000084, 0x80);
        NgbaMemoryWrite16(0x04000080, 0xFF77);
        NgbaMemoryWrite16(0x04000082, 0x0002);
        NgbaMemoryWrite16(0x04000062, 0xF000 | 0x0100 | (2 << 6)); // vol 15, turun, periode 1
        NgbaMemoryWrite16(0x04000064, 1750 | 0x8000);
        Pcm o; Run(KOneSecond / 2, o);
        const double early = Rms(o.l, Ms(20), Ms(60));
        const double late = Rms(o.l, Ms(350), Ms(450));
        printf("  RMS awal=%.0f akhir=%.0f\n", early, late);
        CHECK(early > 800, "awal: terdengar");
        CHECK(late < early * 0.1, "akhir: envelope sudah meredam suara");
    }

    printf("[4] Kanal wave 256 Hz (bank dipilih lewat RAM wave)\n");
    {
        Setup();
        NgbaMemoryWrite8(0x04000084, 0x80);
        NgbaMemoryWrite16(0x04000080, 0xFF77);
        NgbaMemoryWrite16(0x04000082, 0x0002);
        // CPU menulis ke bank yang tidak diputar (bank 1 saat bank 0 dipilih).
        for (int i = 0; i < 16; ++i)
            NgbaMemoryWrite8(0x04000090 + i, i < 8 ? 0xFF : 0x00);
        NgbaMemoryWrite8(0x04000070, 0xC0);        // enable + pilih bank 1
        NgbaMemoryWrite16(0x04000072, 0x2000);     // volume 100%
        NgbaMemoryWrite16(0x04000074, 1792 | 0x8000);
        Pcm o; Run(KOneSecond, o);
        const double f = Freq(o.l, Ms(300), Ms(900));
        printf("  frekuensi terukur = %.1f Hz (target 256)\n", f);
        CHECK(fabs(f - 256.0) < 4.0, "frekuensi wave 256 Hz +/- 4 Hz");
    }

    printf("[5] Kanal noise menghasilkan sinyal acak\n");
    {
        Setup();
        NgbaMemoryWrite8(0x04000084, 0x80);
        NgbaMemoryWrite16(0x04000080, 0xFF77);
        NgbaMemoryWrite16(0x04000082, 0x0002);
        NgbaMemoryWrite16(0x04000078, 0xF000);
        NgbaMemoryWrite16(0x0400007C, 0x8000 | 0x0050);   // shift 5, rasio 0
        Pcm o; Run(KOneSecond / 4, o);
        int changes = 0;
        for (size_t i = Ms(50) + 1; i < o.l.size(); ++i)
            if (o.l[i] != o.l[i - 1]) ++changes;
        CHECK(Rms(o.l, Ms(50), Ms(240)) > 500, "noise terdengar");
        CHECK(changes > 500, "noise berubah-ubah (bukan nada tetap)");
    }

    printf("[6] Direct Sound A: FIFO + timer 0 + DMA1 special\n");
    {
        Setup();
        // 1 kHz pada laju 16384 Hz, amplitudo 100, di EWRAM.
        for (int i = 0; i < 16384; ++i)
        {
            const int s = int(lrint(100.0 * sin(2.0 * M_PI * 1000.0 * i / 16384.0)));
            NgbaMemoryWrite8(0x02000000 + i, TUint8(s));
        }
        NgbaMemoryWrite8(0x04000084, 0x80);
        NgbaMemoryWrite16(0x04000082, 0x0306);            // DSA 100%, R+L, timer 0
        NgbaMemoryWrite16(0x04000100, 0x10000 - 1024);    // 16384 Hz
        NgbaMemoryWrite16(0x04000102, 0x0080);
        NgbaMemoryWrite32(0x040000BC, 0x02000000);
        NgbaMemoryWrite32(0x040000C0, 0x040000A0);
        NgbaMemoryWrite32(0x040000C4, 0xB640u << 16);     // enable|special|repeat|32bit|dst tetap
        Pcm o; Run(KOneSecond / 2, o);
        const double f = Freq(o.l, Ms(100), Ms(450));
        const int pk = Peak(o.l, Ms(100), Ms(450));
        printf("  frekuensi=%.1f Hz puncak=%d (target 1000 Hz, ~25600)\n", f, pk);
        CHECK(fabs(f - 1000.0) < 15.0, "nada 1 kHz utuh (FIFO terisi DMA tanpa putus)");
        CHECK(pk > 23500 && pk < 26500, "amplitudo 100 x4 x64 ~ 25600");
        CHECK(NgbaApuRead8(0x84) == 0x80, "master on, tidak ada kanal PSG");
    }

    printf("[7] Pengaturan: volume, mono/stereo, kiri saja\n");
    {
        Setup();
        for (int i = 0; i < 16384; ++i)
        {
            const int s = int(lrint(100.0 * sin(2.0 * M_PI * 1000.0 * i / 16384.0)));
            NgbaMemoryWrite8(0x02000000 + i, TUint8(s));
        }
        NgbaMemoryWrite8(0x04000084, 0x80);
        NgbaMemoryWrite16(0x04000082, 0x0206);            // DSA hanya KIRI
        NgbaMemoryWrite16(0x04000100, 0x10000 - 1024);
        NgbaMemoryWrite16(0x04000102, 0x0080);
        NgbaMemoryWrite32(0x040000BC, 0x02000000);
        NgbaMemoryWrite32(0x040000C0, 0x040000A0);
        NgbaMemoryWrite32(0x040000C4, 0xB640u << 16);

        Pcm st; Run(KOneSecond / 3, st);
        const int pl = Peak(st.l, Ms(100), Ms(300));
        const int pr = Peak(st.r, Ms(100), Ms(300));
        printf("  stereo: kiri=%d kanan=%d\n", pl, pr);
        CHECK(pl > 20000, "stereo: kiri keras");
        CHECK(pr < 500, "stereo: kanan senyap");

        NgbaApuSetStereo(0);
        Pcm mo; Run(KOneSecond / 3, mo);
        const int ml = Peak(mo.l, Ms(100), Ms(300));
        const int mr = Peak(mo.r, Ms(100), Ms(300));
        bool same = true;
        for (size_t i = Ms(100); i < mo.l.size(); ++i) if (mo.l[i] != mo.r[i]) same = false;
        printf("  mono: kiri=%d kanan=%d\n", ml, mr);
        CHECK(same, "mono: kiri dan kanan identik");
        CHECK(ml > 9000 && ml < 14500, "mono: kiri+kanan dirata-rata (~separuh)");

        NgbaApuSetStereo(1);
        NgbaApuSetVolume(50);
        Pcm v50; Run(KOneSecond / 3, v50);
        const int p50 = Peak(v50.l, Ms(100), Ms(300));
        printf("  volume 50%%: puncak=%d\n", p50);
        CHECK(p50 > pl * 0.45 && p50 < pl * 0.55, "volume 50% = separuh amplitudo");

        NgbaApuSetVolume(0);
        Pcm v0; Run(KOneSecond / 5, v0);
        CHECK(Peak(v0.l, Ms(50), Ms(180)) == 0, "volume 0% = senyap");
        NgbaApuSetVolume(100);
    }

    printf("[8] Hemat CPU: keluaran nonaktif tidak membuat sampel, FIFO tetap jalan\n");
    {
        Setup();
        NgbaApuSetOutputActive(0);
        for (int i = 0; i < 4096; ++i) NgbaMemoryWrite8(0x02000000 + i, TUint8(i));
        NgbaMemoryWrite8(0x04000084, 0x80);
        NgbaMemoryWrite16(0x04000082, 0x0306);
        NgbaMemoryWrite16(0x04000100, 0x10000 - 1024);
        NgbaMemoryWrite16(0x04000102, 0x0080);
        NgbaMemoryWrite32(0x040000BC, 0x02000000);
        NgbaMemoryWrite32(0x040000C0, 0x040000A0);
        NgbaMemoryWrite32(0x040000C4, 0xB640u << 16);
        Pcm o; Run(KOneSecond / 10, o);
        CHECK(o.l.empty(), "tidak ada sampel di ring buffer");
        CHECK((NgbaMemoryRead16(0x040000BC) | 0) != 0xFFFF, "DMA tetap membaca sumber (FIFO berjalan)");
        CHECK((NgbaApuStatus() & 0x100) != 0, "FIFO A berisi data");
    }

    printf("[9] Master off mengosongkan register PSG\n");
    {
        Setup();
        NgbaMemoryWrite8(0x04000084, 0x80);
        NgbaMemoryWrite16(0x04000080, 0xFF77);
        NgbaMemoryWrite16(0x04000062, 0xF000);
        NgbaMemoryWrite16(0x04000064, 1750 | 0x8000);
        CHECK((NgbaMemoryRead8(0x04000084) & 1) == 1, "kanal 1 aktif");
        NgbaMemoryWrite8(0x04000084, 0x00);
        CHECK(NgbaMemoryRead8(0x04000084) == 0, "master off: semua status 0");
        CHECK(NgbaMemoryRead16(0x04000080) == 0, "SOUNDCNT_L terhapus");
        Pcm o; Run(KOneSecond / 20, o);
        CHECK(Peak(o.l, 0, o.l.size()) == 0, "senyap");
    }

    printf("[10] Ring buffer: latensi dapat dipangkas\n");
    {
        Setup();
        NgbaMemoryWrite8(0x04000084, 0x80);
        NgbaMemoryWrite16(0x04000080, 0xFF77);
        NgbaMemoryWrite16(0x04000082, 0x0002);
        NgbaMemoryWrite16(0x04000062, 0xF000 | (2 << 6));
        NgbaMemoryWrite16(0x04000064, 1750 | 0x8000);
        for (int i = 0; i < 3000; ++i) NgbaMemoryTickTimers(960);  // ~170 ms, tanpa dibaca
        const TInt before = NgbaApuBufferedFrames();
        NgbaApuTrimTo(500);
        const TInt after = NgbaApuBufferedFrames();
        printf("  sebelum=%d sesudah=%d\n", before, after);
        CHECK(before > 2000 && after == 500, "dipangkas ke 500 frame");
        NgbaApuFlush();
        CHECK(NgbaApuBufferedFrames() == 0, "flush mengosongkan");
    }

    printf(fails ? "\nGAGAL: %d\n" : "\nSEMUA TES AUDIO LULUS (0 gagal)\n", fails);
    return fails ? 1 : 0;
}
