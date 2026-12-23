# fleur — mainline Linux on the POCO M4 Pro 4G / Redmi Note 11S 4G (MT6781)

Port of a modern mainline Linux kernel (7.3.4) and an Arch Linux ARM userspace
to the Xiaomi `fleur` (MediaTek Helio G96 / MT6781). This repository collects
the board bring-up work: kernel patch, configuration, device trees, probe
tooling, flashing scripts and the full engineering documentation.

![status](https://img.shields.io/badge/kernel-7.3.4--mt6781-blue)
![status](https://img.shields.io/badge/display-DSC%20working-green)
![status](https://img.shields.io/badge/GPU-Panfrost-green)
![status](https://img.shields.io/badge/userspace-Arch%20%2B%20Plasma%20Mobile-blue)

## Overview

The device ships Android 12 / MIUI 13 on a MediaTek MT6781. This project boots
it with a mainline kernel, an embedded initramfs that switches to an Arch
Linux ARM install on the `userdata` partition, and Plasma Mobile on the
on-device display. It is a workbench repository: kernel-tree changes are
captured as a patch, while firmware images and vendor sources stay out of Git.

**Current checkpoint:** `boot-usbstatic1.img` (baseline before solving the
panel static-on-boot issue; derived from the known-good `usb469b` build).

## Key features

- **Display** — 1080×2400 DSC-only DSI panel (`k7s_38_0c_0a_video`) driven by
  an MT8186-class MMSYS routing map and a full DSC_WRAP0 encoder; fbcon works
  on the panel.
- **GPU** — Mali-G57 MC2 via Panfrost with EMI MPU programming and job
  submission fixes; OpenGL/EGL rendering proven.
- **CPUs** — all 8 cores online (PSCI), 6× A55 + 2× A75.
- **Touch** — FocalTech FT3518 on bit-banged I2C-0 (event1, 10 points).
- **Power key** — MT6358 PMIC keys via EINT 144 (GPIO202).
- **USB** — gadget ADB over MUSB; optional CDC-ECM networking.
- **Storage** — UFS fixes, Arch rootfs on `/dev/block/sdc7`.
- **Userspace** — Arch Linux ARM + systemd + Plasma Mobile (boot ~25 s).
- **Debug tooling** — raw register peek via `/dev/mem`, ramconsole/panic
  capture, DRM/I2C/GPIO probes, bounded fastboot helpers, stock restore.

## Architecture

```
┌──────────────────────────────────────────────────────────────────────┐
│  POCO M4 Pro 4G / Redmi Note 11S 4G  (fleur, MT6781, Helio G96)      │
│                                                                      │
│  BootROM → preloader_a → LK → boot_a (64 MiB, header v2, AVB NONE)   │
│                                   │                                  │
│                     ┌─────────────▼─────────────┐                    │
│                     │ Linux 7.3.4 (mainline fork)│                    │
│                     │  + fleur board patch       │                    │
│                     └─────────────┬─────────────┘                    │
│                                   │                                  │
│    ┌──────────────┬───────────────┼─────────────────┬─────────────┐  │
│    │ DRM/KMS      │ Panfrost      │ PMIC / clocks   │ USB / UFS   │  │
│    │ DSC → DSI ←──┤ Mali-G57      │ MT6358 + MT6370 │ MUSB/ADB    │  │
│    │ panel        │ EMI MPU       │ topckgen 0x40   │ ECM net     │  │
│    └──────────────┴───────────────┴─────────────────┴─────────────┘  │
│                                   │                                  │
│              initramfs → switch_root → systemd (Arch Linux ARM)     │
│                                   │                                  │
│                      Plasma Mobile (KWin / Panfrost GL)             │
└──────────────────────────────────────────────────────────────────────┘
```

Host data flow:

```
kernel/mt6785-linux  ──(LLVM 19 build)──► arch/arm64/boot/Image
work/stock-musb13-sfb.dtb + work/empty.cpio.gz + tools/avbtool.py
        └── work/pack-usb-test.sh <tag> ──► boot-<tag>.img (64 MiB)
                    └── work/reboot-to-bootloader.sh
                        fastboot flash boot_a boot-<tag>.img
```

More: [`docs/architecture.md`](docs/architecture.md).

## Repository layout

| Path | Description |
|---|---|
| `README.md` | this file |
| `docs/` | architecture, module/API reference, deployment, troubleshooting, hardware survey, display/DSC register doc, full debug journal |
| `patches/fleur-mainline-bringup.patch` | kernel diff vs. upstream fork (63 modified + 15 new files) |
| `configs/` | `mt6781-fleur.config`, `stock-musb13.dts`, `stock-musb13-sfb.dtb` |
| `work/` | build/pack/flash scripts, C probes, DTS/DTB experiments |
| `tools/avbtool.py` | AVB footer helper |
| `init`, `initramfs/init`, `initramfs-root/init` | early init scripts |
| `build-boot-image.sh` | legacy packer (reference) |

Not tracked (excluded by `.gitignore`): `kernel/` (separate fork, 3 GB),
`rom/`, `backup-fleur/`, `arch/`, `mtkclient/`, `mtk-venv/`, `sysroot/`,
firmware images (`*.img`, `*.gz`), compiled probes, build outputs, caches,
and device-unique data (`backup-fleur/hwparam.json`).

## Prerequisites

- Debian 13 x86_64 host, USB access to the phone (unlocked bootloader).
- LLVM/Clang 19 (`apt install clang-19 lld-19 llvm-19` or `/usr/lib/llvm-19/bin`).
- `bc bison flex libssl-dev libelf-dev cpio gzip python3 adb fastboot`
  (host `.deb`s cached in `debs/`, prebuilt helpers in `sysroot/usr/bin/`).
- Workspace assets present locally: `kernel/mt6785-linux` (branch `fleur`),
  `work/stock-musb13-sfb.dtb`, `work/empty.cpio.gz`.
- Phone: `slot a` for test kernels, `slot b` = TWRP 3.7.1.
- Optional: `qemu-system-aarch64`, `mtkclient` (`mtk-venv`).

## Installation / first build

```sh
# 1. Build the kernel
cd kernel/mt6785-linux
PATH=/usr/lib/llvm-19/bin:$PATH make LLVM=1 ARCH=arm64 \
     CROSS_COMPILE=aarch64-linux-gnu- -j$(nproc) Image

# 2. Pack the boot image (64 MiB, AVB footer NONE)
cd /mnt/project/fleur
./work/pack-usb-test.sh usbstatic1

# 3. Flash slot a
./work/reboot-to-bootloader.sh
sudo -S fastboot flash boot_a boot-usbstatic1.img <<< "0"
sudo -S fastboot set_active a <<< "0"
sudo -S fastboot reboot <<< "0"

# 4. Verify
adb wait-for-device
adb shell 'uname -a; cat /sys/devices/system/cpu/online'
```

Rebuilding the kernel from scratch when the tree is missing:

```sh
git clone https://github.com/kalpakprod/mt6785-linux.git -b fleur kernel/mt6785-linux
git -C kernel/mt6785-linux apply ../../patches/fleur-mainline-bringup.patch
```

Full guide: [`docs/deployment.md`](docs/deployment.md).

## Configuration

Environment variables (template in [`.env.example`](.env.example)):

| Variable | Used by | Default | Description |
|---|---|---|---|
| `DTB` | `work/pack-usb-test.sh` | `work/stock-musb13-sfb.dtb` | DTB packed into the boot image |
| `PATH` | kernel build | `/usr/lib/llvm-19/bin` | LLVM 19 toolchain |
| `SUDO` | `work/fb.sh`, `work/host-usbnet.sh` | `sudo -S` | privilege helper (password `0` typed) |
| `TAG` | `work/pack-usb-test.sh` (arg) | `usb1` | image tag → `boot-<tag>.img` |

Boot image header (fixed):

| Parameter | Value |
|---|---|
| header version | 2 (with DTB) |
| page size | 2048 |
| base / kernel / ramdisk / dtb+tags | `0x40000000` / `0x80000` / `0x7c80000` / `0xbc80000` |
| os version / patch | `12.0.0` / `2024-12` |
| cmdline | `bootopt=64S3,32N2,64N2 buildvariant=user` |
| AVB | hash footer, algorithm `NONE`, partition size 67108864 |

Kernel config highlights and DT nodes: [`docs/modules.md`](docs/modules.md).

## Usage examples

```sh
# raw register read on device (DSI PSCTRL)
adb push work/peek /tmp/peek && adb shell 'chmod +x /tmp/peek'
adb shell '/tmp/peek 0x1401301c 1'

# check display / GPU state
adb shell 'dmesg | grep -Ei "drm|panfrost|dsi|dsc"'
adb shell 'cat /sys/kernel/debug/clk/mfg_bg3d/clk_rate'

# enable GPU stage debug logs (temporary)
adb shell 'echo 1 > /sys/module/panfrost/parameters/fleur_debug_log'

# USB networking
adb push work/usb-ecm-setup.sh /tmp/ && adb shell 'sh /tmp/usb-ecm-setup.sh'
./work/host-usbnet.sh

# bounded fastboot wrapper
./work/fb.sh state
./work/fb.sh flash boot-usbstatic1.img

# restore stock MIUI
./work/restore-stock.sh
```

## Checkpoint naming convention

```
boot-usb<goal><n>.img    active problem/attempt      (e.g. boot-usbstatic1.img)
boot-<goal><n>.img       solved, permanent baseline
```

When the current issue is resolved, drop the `usb` prefix so the name becomes
the new baseline and `usb` is reused for the next goal.

## Documentation

- [`docs/architecture.md`](docs/architecture.md) — boot chain, hardware, data flow
- [`docs/modules.md`](docs/modules.md) — kernel module / API / script reference
- [`docs/deployment.md`](docs/deployment.md) — build, pack, flash, restore, checkpoints
- [`docs/troubleshooting.md`](docs/troubleshooting.md) — symptom → cause → fix table
- [`docs/fleur-hardware.md`](docs/fleur-hardware.md) — full hardware survey
- [`docs/fleur-display-dsc.md`](docs/fleur-display-dsc.md) — display DSC register map
- [`docs/boot-debug-status.md`](docs/boot-debug-status.md) — chronological debug journal

## Known limitations

- Panel can show static intermittently at boot (DSC lock race) — active work.
- GPU power domain `-110` on warm boots after SPM state change; GPU clock
  verification pending.
- No CPU cpufreq, audio, cameras, modem, fingerprint yet.
- Mainline DTS (`mt6781-xiaomi-fleur.dts`) not yet booted; the stock-derived
  DTB is used.
