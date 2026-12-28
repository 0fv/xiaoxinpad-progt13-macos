# UniXNU-tb378fc · Native macOS 27.3 (`26C5035r`) on Lenovo Xiaoxin Pad Pro GT 13

Clean-room, source-only [UniXNU](https://github.com/UniXNU/UniXNU) device port for bringing native **macOS 27.3 (`26C5035r`, arm64e, 4 KiB XNU)** to the **Lenovo Xiaoxin Pad Pro GT 13 (`TB378FC` / `zhiyu`, Qualcomm Snapdragon 8 Elite `SM8750P`)** with GitHub Actions `macos-26` cloud builds.

> **Strict Source-Only Policy:** Zero Apple binaries, IPSW files, vendor firmware blobs, device CPUIDs, or signing keys are stored in this repository.

## Hardware Target (`TB378FC` / `zhiyu` / `SM8750P`)

| Component | Specification |
| --- | --- |
| **SoC** | Qualcomm Snapdragon 8 Elite (`SM8750P`, 6× E-role + 2× P-role Oryon cores) |
| **Display** | CSOT 13" `NT36526` **`3504 × 2190`** Dual-DSI + DSC Video (`120/144 Hz`, `280 × 175 mm`), GOP splash framebuffer `0xfc800000` (`0x2b00000` / 43 MiB, stride `14016`, `a8r8g8b8`) |
| **UEFI** | `sunflower2333/mu_wide_platforms@3e1d0520` (`PakalaPkg/PakalaNoSb.dsc`, `SimpleFbDxe` at `3504×2190`, `0xFF300000` / 4 MiB) + `UniXNU` + `DarwinBoot` (LZMA) |
| **Storage** | UFS 4.0 (`0x1d84000`, SPI 265, SMMU SID `0x60`), `boot_a`/`boot_b` 96 MiB (Header v4) |
| **Peripherals** | Dual `AW99706B` backlight (`0x76`), `novatek,NVT-ts-spi` touch + stylus (`IRQ=162`, `RST=161`), 4× `AW882xx` SmartPA (`0x34..0x37`), `WCN7851/7861` (`cnss-peach`), `lenovo_keyboard` Pogo UART, 3× Hall sensors |
| **OS Profile** | `macos-27.3-26C5035r` (`UniXNU/UniXNU@f383c9fa`, `xnu-12377.121.6@ac9718fb`) |

## Cloud Build Workflows (GitHub Actions `macos-26`)

1. **`checks.yml`** (`ubuntu-24.04`): Runs `python3 tools/ci_audit.py` (clean-room scan, TOML/JSON validation, boot-args budget, patch series, Python syntax, `dtc` compilation).
2. **`uefi.yml`** (`macos-26`, **no secrets needed**): Builds `SILICIUM_UEFI-phase1.fd` + `tb378fc-uefi-phase1.img` for immediate non-destructive `fastboot boot` verification, plus Phase 2 FD.
3. **`macos-kernel.yml`** (`macos-26`): Compiles and prelinks the native arm64e `macos-27.3-26C5035r` kernel (`kernel.macho.lzma`).
4. **`macos-release.yml`** (`macos-26`): Full `age`-encrypted Draft Release pipeline.

## Safe Hardware Bring-Up Order

Always test via non-destructive RAM boot (`fastboot boot`) before writing any partition:

```sh
# Stage 1: Verify UEFI + UniXNU menu + 3504x2190 SimpleFbDxe + volume keys (writes nothing)
fastboot boot tb378fc-uefi-phase1.img
```

See [STATUS.md](STATUS.md) for current verification evidence and milestone tracking.
