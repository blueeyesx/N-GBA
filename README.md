# N-GBA — Stellar Dragon

**N-GBA is an independent, native C++ Game Boy Advance emulator for Symbian devices, targeting Nokia E6 / Symbian Anna ARMv6. It is not a port of mGBA and does not use mGBA as its emulation core.**

The emulator uses its own GBA implementation, including the ARM7TDMI CPU, memory system, PPU/framebuffer, ROM loader and native Symbian display integration. The project is optimized for the constraints of legacy Symbian hardware.

## Current project

- Native Symbian application and Window Server interface.
- ARM7TDMI CPU implementation and GBA memory/PPU components.
- ROM loading and game-library support.
- Framebuffer scaling and display rendering for Nokia E6.
- Target platform: Symbian Anna, ARMv6.

The active Symbian build is defined by `.github/workflows/ngba-native-gui.yml`. See [BUILD.md](BUILD.md), [CONFIGURATION.md](CONFIGURATION.md) and [README-INSTALASI.txt](README-INSTALASI.txt) for project and build details.

## Project identity

N-GBA is developed as its own emulator project. No mGBA source, binary, backend or runtime dependency is required.
