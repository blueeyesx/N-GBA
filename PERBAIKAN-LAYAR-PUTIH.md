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
- Belum ada: audio, penyimpanan SRAM/Flash ke file, multi-touch.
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

## Pembaruan 6: diuji dengan ROM Pokemon Emerald asli
Emulator (inti CPU/PPU/DMA/timer/Flash) dijalankan di PC dengan ROM Pokemon
Emerald 16 MB, lewat jalur RAM maupun jalur file (cache ROM) yang dipakai di
ponsel. Hasilnya identik dan benar: Flash 128K terdeteksi otomatis, layar putih
~170 frame (memang begitu pada Pokemon), lalu logo Game Freak, intro, layar
judul, dan pidato Prof. Birch tampil dengan teks dan sprite benar.
Artinya "putih terus" di ponsel hampir pasti karena KECEPATAN: Pokemon butuh
sekitar 190 frame sebelum gambar pertama, dan ponsel yang lambat membuat masa
putih itu terasa sangat lama.

Optimasi kecepatan (PC: 269 fps -> 417 fps pada 240 frame pertama Pokemon):
- cek Ready/Halt/IRQ per instruksi kini inline (tanpa pemanggilan fungsi)
- jalur baca ROM/RAM 16/32-bit lebih langsung
- konversi warna dengan tabel LUT, bitmap 2x siap pakai + BitBlt (tanpa stretch)
- redraw parsial: tiap frame hanya area game digambar ulang; tombol/status
  tiap ~15 frame atau saat tombol berubah
- fungsi memset/memcmp/memmove diganti Mem:: Symbian (menghindari error build)

Tampilan status kini memuat FPS (frame per detik nyata). Kirim angka FPS itu
agar kecepatan di E6 bisa dinilai. File gba_bios.bin tidak dipakai (emulator
memakai BIOS HLE) dan tidak disertakan di zip.

## Pembaruan 7: fitur suara (Volume, Mono/Stereo) untuk Nokia E6 ARMv6
Menu PENGATURAN kini punya: SUARA (hidup/mati), VOLUME (0-100%, langkah 10%),
KELUARAN (stereo/mono). Semuanya disimpan (C:\Data\N-GBA\sound.dat,
volume.dat, output.dat). Default: suara MATI (aman), nyalakan di Pengaturan.

Emulasi (gba_apu.cc, teruji di PC dengan ROM Pokemon Emerald asli):
- PSG kanal 1 (kotak + sweep), 2 (kotak), 3 (wave RAM), 4 (noise), envelope,
  length counter, frame sequencer 512 Hz
- Direct Sound A/B: FIFO 8-bit diumpan timer 0/1 + DMA khusus (timing 3)
- mixer stereo/mono, volume utama, filter pembuang offset DC, 32 kHz 16-bit
- hasil: nada 440 Hz terukur 438 Hz; volume 50% = amplitudo setengah; kanal
  kiri/kanan terpisah; musik Emerald terdengar utuh (lihat klip demo WAV)

Keluaran ke perangkat (gba_audio_out.cc): thread audio Symbian terpisah
dengan CMdaAudioOutputStream, buffer 3x32 ms. Backend ini hanya dibangun bila
SDK build memiliki MdaAudioOutputStream.h dan mediaclientaudiostream (dideteksi
otomatis di workflow). Jika tidak ada, build tetap berhasil tanpa suara dan menu
menampilkan "SUARA: TIDAK TERSEDIA". Workflow punya input enable_audio
(Run workflow -> matikan) bila link library audio bermasalah.

Belum teruji di E6: keluaran audio asli. Bila emulasi lebih lambat dari
kecepatan nyata (lihat FPS di layar), suara akan terputus-putus.
