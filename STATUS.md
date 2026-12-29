# TB378FC (`zhiyu`) macOS 27.3 Bring-Up Status

| Stage | Scope | Status | Evidence |
| --- | --- | --- | --- |
| **Stage 0 (Offline)** | Stock QFIL ROM (`TB378_ZUXOS_2.0.10.360`) extraction, DTS decompilation, UEFI MemoryMap & peripheral baseline | ✅ Verified | `SM8750P`, `zhiyu`, CSOT `NT36526` `3504×2190` (`0xfc800000` / 43 MiB), `UEFI_FD` (`0xa7000000` / `0xff300000`), `boot_a` 96 MiB v4, dual `AW99706B`, `NVT-ts-spi`, `cnss-peach`, 4× `AW882xx` |
| **Stage 0 (Live)** | Physical tablet probe (`adb`, `fastboot getvar all`, RAM/UFS SKU) | ✅ Verified | `TB378FC_SM8750P_12+512` (12 GB RAM / 512 GB UFS), `ZUXOS_2.0.10.169`, slot `_a`, unlocked, `userdata` (`sda18`, 448.25 GiB) |
| **Stage 1A** | Repo scaffold, `tb378fc.dts`, `PcdsFixedAtBuild.dsc.inc` (`3504×2190`), EDID 1.4 (`3504×2190`), CI audit | ✅ Verified | `dtc` compiles `tb378fc.dts` & `tb378fc-firmware-memory.dts`; `python3 tools/ci_audit.py` passes |
| **Stage 1B** | GitHub Actions `uefi.yml` Phase 1/2 UEFI + `tb378fc-uefi-phase1.img` | ✅ Verified (Hardware) | `ubuntu-24.04` build (`run 52291390780`) booted cleanly via `fastboot boot`; crisp `3504×2190` menu + volume/power keys verified on live TB378FC |
| **Stage 1C** | Native arm64e 4 KiB XNU + 8-core Oryon SMP + prelink (`macos-kernel.yml`) | ✅ Built (CI) | `macos-26` build (`run 52306214336`) compiled & prelinked all 19 archives + `kernel.macho.lzma` |
| **Stage 2** | UFS 4.0 DMA takeover, persistent APFS `Data`, `GopDisplay` (`3504×2190`) | ✅ Verified (Hardware) | Plan A LUN 0 GPT (`sda18 userdata` 32 GiB, `sda19 unixnu` 416.25 GiB); `NativeUfs` `SID60` + 90 GiB persistent APFS Data tail initialized & mounted |
| **Stage 3A** | Adreno 830 Metal (`gen80000_zap.mbn` from TB378FC stock ROM) + live macOS 27.3 Desktop | ✅ Verified (Hardware) | `macos-release.yml` (`run 52449777494`) booted live `3504×2190` macOS 27.3 Desktop with Adreno 830 Metal (`AGXAccelerator`), dual `AW99706B` backlight, physical keys |
| **Stage 3B** | Peripherals: `NVT-ts-spi` (`60A9`) touch, 4× `AW88480` (`0x2418`) audio, `cnss-peach` Wi-Fi/BT, USB Host (`piano-usbhost=6`), display pill/DPI cleanup | 🚧 In Progress | Driver fixes committed; rebuilding `boot.img` (`build_root_image=false`) |
