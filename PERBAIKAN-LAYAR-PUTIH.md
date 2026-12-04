# Perbaikan N-GBA untuk Nokia E6 (Symbian Anna)

## Penyebab layar putih
1. CPSR awal 0xDF (IRQ dimatikan). Game memakai VBlankIntrWait dan menunggu
   IRQ VBlank selamanya, layar tetap forced-blank = putih. Sekarang 0x1F.
2. KEYINPUT tidak pernah diisi (terbaca 0 = semua tombol ditekan). Sekarang 0x03FF.
3. DMA tidak ada (hanya dideklarasikan). Game menyalin tile/palet lewat DMA,
   jadi VRAM kosong. DMA 0-3 (immediate/VBlank/HBlank, IRQ, repeat) kini ada.
4. Timer 0-3 tidak ada. Kini ada (prescaler, cascade, IRQ overflow).
5. RFbsSession tidak pernah disambungkan; aplikasi memakai RWsSession tanpa
   CONE, sehingga CFbsBitmap::Create bisa gagal dan fungsi gambar langsung
   return (jendela tetap putih). Kini disambungkan, dan bila gagal tampil
   pesan "BITMAP ERR n" (bukan layar kosong).

## Tambahan
- Input game: keyboard (panah, Enter/Z=A, Space/X=B, A=L, S=R, C=Start,
  V=Select) dan tombol sentuh di layar (D-pad 8 arah, A, B, A+B, L, R,
  Start, Select, MENU untuk keluar).
- Baris status di bawah layar: F:frame PC:alamat DC:DISPCNT (HALT).
  DC:0080 terus-menerus berarti game masih forced-blank.
- HALTCNT, cache ROM 64x4KB (dulu 1 blok), jalur cepat RAM, siklus per
  instruksi realistis, lewati siklus saat HALT, pacing 59.7 fps.

## Keterbatasan (jujur)
- Belum diuji di perangkat Nokia E6 atau dengan ROM asli; belum dikompilasi
  dengan SDK Symbian (tidak ada akses jaringan di sini). Inti emulasi diuji
  di PC dengan program ARM uji (tests/host_core/run.sh): reproduksi layar
  putih dengan pengaturan lama, hilang dengan perbaikan.
- Belum ada: multi-touch. (Audio ditambahkan di Pembaruan 6.)
- Instruksi yang belum didukung CPU akan menampilkan "UNSUPPORTED OP:..".
- Jika build gagal (mis. RFbsSession tidak ter-link), kirim log lengkapnya.

## Pembaruan 2 (berdasarkan log dan foto dari E6)
Golden Sun dan Yu-Gi-Oh! GX sudah tampil, game lain masih putih/berhenti.

- IRQ bersarang: flag trampoline IRQ tadinya satu boolean sehingga IRQ yang
  bersarang merusak return (PC lompat ke area stack, seperti Crash Nitro Kart
  di PC:03007DAC). Sekarang berupa penghitung kedalaman.
- Kondisi ARM 0xF (NV) tadinya "UNSUPPORTED" dan menghentikan CPU; sekarang NOP
  seperti ARM7TDMI asli.
- SWI sound driver/lainnya (0x1A-0x1E, 0x20-0x24, 0x27-0x2A) tidak lagi
  menghentikan CPU.
- HALTCNT: hanya bit7=0 (Halt) yang menghentikan CPU; Stop diabaikan.
- Penyimpanan cartridge: SRAM, Flash 64K/128K (ID, program, hapus sektor,
  bank) dan EEPROM (lewat DMA3) kini diemulasikan. Tipe dideteksi otomatis
  dari penanda library di ROM (FLASH1M_V, EEPROM_V, dst). Data disimpan ke
  file .sav di samping ROM (tiap ~5 detik jika berubah, dan saat keluar game).
  Banyak game (Pokemon, Harvest Moon, Crash, Sims) menunggu chip save saat
  boot, sehingga dulu layarnya tetap putih.
- Kecepatan: -O2 pada build, jalur cepat baca ROM 16/32-bit, frame skip
  otomatis (maks 2 frame beruntun) saat emulasi lebih lambat dari 59,7 fps.
- Status dua baris di layar: F/PC/DC dan IE/IF/IME/CP (CPSR). Jika masih putih,
  foto kedua baris itu (dan sebutkan nama game) agar penyebabnya bisa dicari.

Belum bisa dipastikan: game yang putih dengan "DC:0080 HALT" (menunggu IRQ
yang tak pernah datang). Tanpa ROM-nya saya hanya bisa menambah diagnosa.

## Pembaruan 3: bug CpuSet (penyebab banyak game putih/crash)
SWI 0x0B (CpuSet) membaca bit kontrol terbalik: bit 24 = sumber tetap (fill),
bit 26 = mode 32-bit. Salinan 32-bit sebelumnya berubah menjadi pengisian
halfword yang sama, sehingga kode yang disalin ke IWRAM/EWRAM rusak
(log Sims 2 / Urbz: PC:030031D0 berisi pola 5FF65FF6; Harvest Moon: EWRAM
kosong). Sudah diperbaiki dan diuji (tests/host_core: tes 11 dan 12, plus
LZ77 dan RLE).

## Pembaruan 4: kecepatan dan audit
- Setiap instruksi CPU tadinya membaca IME/IE/IF lewat jalur baca per-byte
  (6 pembacaan lambat per instruksi). Kini langsung dari register I/O.
  Di PC kecepatan interpreter naik sekitar 3-4x pada benchmark sederhana
  (belum diukur di E6; hasil di ponsel akan lebih kecil).
- Audit tambahan terhadap nilai referensi (tests/host_core/audit.cpp):
  Div, DivArm, Sqrt, ArcTan2, BitUnPack, Diff8, mode 3/4, sprite, alpha blend
  semuanya benar. Bug CpuSet adalah satu-satunya selisih yang ditemukan.

## Pembaruan 5: Pokemon (Emerald / FireRed) masih putih
Catatan penting: Pokemon SENGAJA membuat backdrop putih saat boot
(`*(vu16*)BG_PLTT = RGB_WHITE`), jadi putih terus berarti game belum lolos
tahap inisialisasi (bukan sekadar forced blank).

- RegisterRamReset (SWI 1) menghapus SELURUH IWRAM, padahal BIOS asli menyisakan
  512 byte terakhir (0x03007E00-0x03007FFF: vektor IRQ, flag BIOS, stack).
  Sekarang dipertahankan. Flag register juga me-reset status DMA/timer internal
  dan mengatur DISPCNT=0x0080 serta matriks affine BG2/BG3 seperti BIOS.
- Tipe Flash dari game_config.ini (Pokemon: 128 KB) kini dipakai langsung.
- Log kini berisi cuplikan keadaan emulator pada frame 30, 120, 400, 1500 dan
  saat keluar game: baris "SNAP", "SNAP2", "SNAP3" (PC, CPSR, DISPCNT, DISPSTAT,
  IE/IF/IME, vektor IRQ, SP/LR, timer, DMA, tipe save).

Cara membantu: jalankan Pokemon sekitar 1-2 menit, tekan MENU (keluar game),
lalu kirim file log. Baris SNAP menunjukkan apakah game macet di loop, menunggu
IRQ, atau hanya lambat.

## Pembaruan 6: Suara, volume, mono/stereo
Emulasi audio GBA baru di `src/gba_apu.cc` (+ `src/audio_out.cc` untuk keluaran).

- 4 kanal PSG: persegi 1 (dengan sweep) dan 2, wave (RAM 2x16 byte), noise;
  length counter, envelope, frame sequencer 512 Hz.
- Direct Sound A/B: FIFO 32 byte, digerakkan Timer 0/1, diisi ulang DMA 1/2
  (timing "special"). Mixer memakai SOUNDBIAS dan penjepitan 10-bit.
- Menu: PENGATURAN > SUARA. Baris: SUARA hidup/mati, VOLUME 0-100%
  (Enter = naik 20%, kiri/kanan = 10%), KELUARAN stereo/mono. Tersimpan di
  C:\Data\N-GBA\ (sound_on.dat, volume.dat, stereo.dat).
- Keluaran 22050 Hz stereo 16-bit lewat thread audio terpisah
  (CMdaAudioOutputStream). Mono = kiri dan kanan digabung di mixer.
- Bila suara mati atau backend gagal, sampel tidak dihitung (hemat CPU);
  FIFO/DMA suara tetap berjalan agar perilaku game tidak berubah.
- Workflow mendeteksi header/target audio di SDK. Jika build dengan backend
  gagal, workflow otomatis membangun ulang TANPA keluaran audio dan memberi
  peringatan (file symbian-targets.txt dan build-first-try.log ikut di artifact).

Pengujian di PC: `tests/host_core/run.sh` menjalankan apu_test.cpp (frekuensi
440 Hz / 256 Hz / 1 kHz tepat, length, envelope, noise, FIFO+DMA tanpa putus,
mono/stereo, volume, flush/trim ring buffer).

Belum diuji: kompilasi dengan SDK Symbian dan suara di Nokia E6 asli. Jika
emulasi belum mencapai 59,7 fps, suara akan terputus-putus (ini wajar).

## Pembaruan 7: aplikasi tidak bisa dibuka di E6
Gejala: setelah v6 (suara), ikon N-GBA tidak membuka apa pun di E6.

Penyebab (dari inspeksi .exe hasil build v6):
- Backend audio selalu ikut terkompilasi: audio_out.cc punya
  `#ifndef NGBA_AUDIO_OUT / #define NGBA_AUDIO_OUT 1` di baris atas, jadi
  "build tanpa audio" di workflow tidak pernah benar-benar tanpa audio.
- Akibatnya .exe mengimpor `mediaclientaudiostream.dll` secara statis. Impor
  statis dicek loader Symbian SEBELUM kode kita jalan; bila DLL/ordinal tidak
  cocok dengan firmware E6, proses gagal dimuat tanpa pesan apa pun.
- Impor lain (euser, ws32, gdi, fbscli, efsrv, libc, libpthread, drtaeabi)
  sama seperti build sebelumnya yang sudah terbukti jalan di E6.

Perbaikan:
- audio_out.cc: backend audio sekarang MATI kecuali NGBA_AUDIO_OUT
  didefinisikan eksplisit.
- Workflow: input `audio` (workflow_dispatch, bawaan false). Tanpa audio,
  Symbian::AudioStream tidak di-link dan NGBA_AUDIO_OUT tidak didefinisikan.
- Workflow menampilkan daftar DLL impor dan GAGAL bila build tanpa audio
  masih mengimpor mediaclientaudiostream.dll.
- Emulasi suara (APU) tetap ada; hanya keluaran ke speaker yang dimatikan.

Keterbatasan: belum dikompilasi/diuji di sini (tidak ada SDK Symbian dan
jaringan) dan belum diuji di E6 asli. Setelah build, pastikan daftar DLL di
log "Inspect E32 executable" tidak memuat mediaclientaudiostream.dll.
Untuk mencoba suara lagi: Run workflow, centang `audio`.

## Pembaruan 8: suara dibangun sebagai varian terpisah
Emulasi suara (APU), volume dan mono/stereo sudah ada sejak Pembaruan 6; yang
belum ada di build V7C hanya keluaran ke speaker (dimatikan di Pembaruan 7
karena aplikasi tidak bisa dibuka setelah .exe mengimpor
`mediaclientaudiostream.dll`).

Perubahan: workflow kini membangun DUA varian sekaligus, tanpa input manual.
- `N-GBA-Nokia-E6-Symbian-Anna-ARMv6-SUARA`  -> berkas `N-GBA-E6-SUARA.sis`
  (keluaran suara CMdaAudioOutputStream aktif).
- `N-GBA-Nokia-E6-Symbian-Anna-ARMv6-SENYAP` -> berkas `N-GBA-E6-SENYAP.sis`
  (sama dengan V7C, tanpa impor audio; dipakai bila SUARA tidak mau dibuka).
- Tiap artifact memuat `imports-<varian>.txt` (daftar DLL impor). Bila varian
  SUARA gagal dibangun, workflow mengulang tanpa audio dan menaruh
  `AUDIO-GAGAL.txt` di artifact.

Cara menguji di E6: hapus N-GBA lama, pasang SUARA, mainkan game, buka
PENGATURAN > SUARA. Jika ikon tidak membuka apa pun, hapus lalu pasang SENYAP
dan kirim `imports-SUARA.txt` serta `ngba-e32-inspection.txt` varian SUARA.

Belum diuji di sini: kompilasi dengan SDK Symbian dan suara di E6 asli (tidak
ada SDK/jaringan). Tes APU di PC (`tests/host_core/run.sh`) lulus semua.
