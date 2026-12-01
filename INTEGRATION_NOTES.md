# N-GBA implementation notes

N-GBA is an independent native C++ Game Boy Advance emulator for Symbian. The active implementation is maintained in `src/` and is built for Nokia E6 / Symbian Anna ARMv6.

## Main components

- `src/arm7tdmi.cc` and `src/arm7tdmi.h`: ARM7TDMI CPU implementation.
- `src/gba_memory.cc` and `src/gba_memory.h`: GBA memory and ROM access.
- `src/gba_ppu.cc` and `src/gba_ppu.h`: graphics/PPU and framebuffer generation.
- `src/rom_loader.cc` and `src/rom_loader.h`: ROM loading.
- `src/gba_screen_view.cc` and `src/gba_screen_view.h`: framebuffer conversion and native display.
- `src/window_server.cc` and `src/window_server.h`: Symbian Window Server interface.

N-GBA does not use mGBA as a backend or dependency. Keep changes to the working CPU, memory, PPU, ROM-loading and display paths isolated and test them on the Nokia E6 build before merging.
