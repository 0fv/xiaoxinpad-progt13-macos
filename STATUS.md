# TB378FC (`zhiyu`) macOS 27.3 Bring-Up Status

| Stage | Scope | Status | Evidence |
| --- | --- | --- | --- |
| **Stage 0 (Offline)** | Stock QFIL ROM (`TB378_ZUXOS_2.0.10.360`) extraction, DTS decompilation, UEFI MemoryMap & peripheral baseline | ✅ Verified | `SM8750P`, `zhiyu`, CSOT `NT36526` `3504×2190` (`0xfc800000` / 43 MiB), `UEFI_FD` (`0xa7000000` / `0xff300000`), `boot_a` 96 MiB v4, dual `AW99706B`, `NVT-ts-spi`, `cnss-peach`, 4× `AW882xx` |
| **Stage 0 (Live)** | Physical tablet probe (`fastboot getvar all`, live `/sys/firmware/fdt`, LUN 0 GPT geometry, `cpuid`) | ⏳ Pending Device | To be captured once physical TB378FC is connected |
| **Stage 1A** | Repo scaffold, `tb378fc.dts`, `PcdsFixedAtBuild.dsc.inc` (`3504×2190`), EDID 1.4 (`3504×2190`), CI audit | ✅ Verified | `dtc` compiles `tb378fc.dts` & `tb378fc-firmware-memory.dts`; `python3 tools/ci_audit.py` passes |
| **Stage 1B** | GitHub Actions `uefi.yml` Phase 1/2 UEFI + `tb378fc-uefi-phase1.img` | ✅ Built (CI) | `ubuntu-24.04` cloud build passed (`run 52291390780`); ready for physical `fastboot boot` verification |
| **Stage 1C** | Native arm64e 4 KiB XNU + 8-core Oryon SMP + early GOP console | 📋 Planned | Requires Stage 1B + live device |
| **Stage 2** | UFS 4.0 DMA takeover, persistent APFS `Data`, `GopDisplay` (`3504×2190`) | 📋 Planned | Requires Stage 1C |
| **Stage 3A** | Adreno 830 Metal (`gen80000_zap.mbn` from TB378FC stock ROM) + live macOS 27.3 Desktop | 📋 Planned | Requires Stage 2 |
| **Stage 3B** | Peripherals: `NVT-ts-spi` touch/stylus, dual `AW99706B` backlight, `cnss-peach` Wi-Fi/BT, 4× `AW882xx` audio, `lenovo_keyboard` | 📋 Planned | Requires Stage 3A |
