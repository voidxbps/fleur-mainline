# fleur mainline — System Architecture

This document describes how the `fleur` port is put together: the hardware,
the boot chain, the kernel, the userspace, and the host-side tooling.

## 1. Target hardware

| Item | Value |
|---|---|
| Device | POCO M4 Pro 4G / Redmi Note 11S 4G (`fleur`, variants `fleur_p`, `miel`, `miel_p`) |
| SoC | MediaTek Helio G96 (**MT6781**), 6× Cortex-A55 + 2× Cortex-A75 |
| GPU | Mali-G57 MC2 (Valhall), driven by Panfrost |
| RAM | ~8 GiB LPDDR4X |
| Storage | UFS 2.2 (`sdc` block device), A/B slots |
| Display | 1080×2400 @ 60 Hz, DSI video-mode burst, **DSC-only** panel |
| Main PMIC | MT6358 (rails, RTC, keys, AUXADC) |
| Sub PMIC | MT6370 (charger, fuel gauge `bat_gm30`, Type-C PD, DSV, BLED/RGB) |
| Touch | FocalTech FT3518/FT3418 on bit-banged I2C-0 |
| Fingerprint | FPC capacitive, SPI0 |
| Connectivity | CONSYS gen4m Wi-Fi/BT, GPS; **no NFC** |
| Bootloader | Unlocked, A/B slots, AVB enforced (hash footer with `NONE` algorithm accepted) |

Full hardware survey: [`fleur-hardware.md`](fleur-hardware.md).
Display/DSC register reference: [`fleur-display-dsc.md`](fleur-display-dsc.md).

## 2. Top-level workspace layout

```
/mnt/project/fleur
├── README.md                     project overview (this repo)
├── docs/                         documentation + engineering journal
├── patches/                      kernel changes vs upstream fork
├── configs/                      kernel config + board DTS + DTB
├── boot-usbstatic1.img           current checkpoint (AVB, 64 MiB, flash to boot_a)
├── boot-usbstatic1-avb.img       pre-footer image (13.9 MiB)
├── boot-*.img                    (historically: 1100+ experiment images — cleaned)
├── kernel/
│   ├── mt6785-linux/             mainline fork (v7.3.4, branch `fleur`) — the build tree
│   └── xiaomi-fleur-oss/         Xiaomi stock kernel source (reference only)
├── work/                         lab bench: scripts, C probes, DTS/DTB, vendor src
├── rom/                          stock MIUI recovery package (restore material)
├── backup-fleur/                 full stock partition dump (super, persist, vbmeta, …)
├── arch/                         Arch Linux ARM rootfs images
├── mtkclient/ + mtk-venv/        MediaTek BootROM / preloader / partition tooling
├── sysroot/                      helper binaries (mkbootimg, unpack_bootimg, busybox)
├── initramfs/ initramfs-root/    initramfs trees used while bringing up init
├── tools/avbtool.py              AVB footer helper
├── build-boot-image.sh           legacy pack script (kept for reference)
└── work/pack-usb-test.sh         current pack script
```

> Only text sources, documentation, patches and configs are tracked in Git.
> Firmware images, ROM dumps, kernel source trees and build outputs are
> deliberately excluded (see `.gitignore`). They stay on the workstation.

## 3. Boot chain

```
Power on
  └─ BootROM → preloader_a → LK (little kernel) on slot a
        └─ reads boot_a (64 MiB partition, header v2, AVB hash footer NONE)
              ├─ decompresses kernel (embedded initramfs, base 0x40000000)
              ├─ loads DTB at 0x4bc80000
              └─ jumps to Image @ 0x40080000
                    └─ Linux 7.3.4-mt6781 (mainline fork)
                          ├─ initramfs → mount /dev/block/sdc7 (ext4) → switch_root
                          │     └─ systemd → Arch Linux ARM → Plasma Mobile
                          └─ DRM/KMS: MMSYS → OVL0_2L → RDMA0 → COLOR0 → CCORR0
                                → AAL0 → GAMMA0 → POSTMASK0 → DITHER0
                                → DSC_WRAP0 → DSI0 → panel (DSC stream)
```

### Boot image parameters (fixed for this board)

| Field | Value |
|---|---|
| Header version | 2 (includes DTB) |
| Page size | 2048 |
| Base address | `0x40000000` |
| Kernel offset | `0x80000` (load `0x40080000`) |
| Ramdisk offset | `0x7c80000` (load `0x47c80000`) |
| DTB / tags offset | `0xbc80000` (load `0x4bc80000`) |
| OS version | `12.0.0` / patch `2024-12` |
| Cmdline | `bootopt=64S3,32N2,64N2 buildvariant=user` |
| Ramdisk | 50-byte empty cpio (`work/empty.cpio.gz`) — kernel has embedded initramfs |
| AVB | `avbtool add_hash_footer --partition_size 67108864 --partition_name boot --algorithm NONE` |

The active device tree is **the stock-derived** `work/stock-musb13-sfb.dtb`
(also copied to `configs/`). The mainline-generated
`mt6781-xiaomi-fleur.dtb` exists in the tree but has never booted on
hardware; it is kept for future work.

## 4. Slots and partitions

| Slot | Contents | Notes |
|---|---|---|
| `a` | Test kernels / mainline Linux | All test kernels are flashed to `boot_a` |
| `b` | TWRP 3.7.1 recovery | Kept as recovery path |

Key partitions (full dump in `backup-fleur/`): `boot_a/b`, `dtbo_a/b`,
`vbmeta_a/b`, `vbmeta_system_a/b`, `super` (9.1 GiB), `persist`, `nvdata`,
`nvcfg`, `protect1`, `proinfo`, `expdb`, `sec1`, `frp`, `metadata`, `para`.

Root filesystem for userspace is an ext4 filesystem on `/dev/block/sdc7`
(userdata-backed Arch Linux ARM install), mounted read-write by the initramfs.

## 5. Kernel architecture

Base: Linux **7.3.4** (`mt6785-linux` fork, branch `fleur`, remote
`kalpakprod/mt6785-linux`). The port adds **63 modified files + 15 new source
files** (≈ 3,900 added lines), captured in
[`patches/fleur-mainline-bringup.patch`](../patches/fleur-mainline-bringup.patch).

Subsystem areas:

| Area | Files | Purpose |
|---|---|---|
| Display/KMS | `drivers/gpu/drm/mediatek/*`, `panel-novatek-nt35695.c`, `mtk-mmsys.c`, `mtk-mutex.c`, `mt6781-mmsys.h` | MT8186-class MMSYS routing, DSC_WRAP0 encoder, DSI timings, panel init/re-lock |
| GPU | `drivers/gpu/drm/panfrost/*`, `mtk-emimpu-fleur.c` | Panfrost bring-up, EMI MPU programming, job submission fixes, devfreq |
| Power domains | `drivers/pmdomain/mediatek/mtk-pm-domains.*`, `mt6781-pm-domains.h` | MT6781 power-domain map |
| Clocks | `drivers/clk/mediatek/clk-mt6785-top.c`, `clk-mt6781-mm.c`, `clk-mt6781-imp_iic_wrap.c`, `include/dt-bindings/...mt6781-clk.h` | Correct MT6781 topckgen map (`CK_CFG_0 = 0x40`) |
| PMIC | `drivers/mfd/mt6397-core.c`, `rtc-mt6397.c`, `mt6359_gauge.c`, `mt6359-auxadc.c` | MT6358/MT6370 support, gauge |
| Input | `drivers/input/touchscreen/focaltech-ft3418.c` | FT3518 touch on bit-bang I2C |
| Storage | `drivers/ufs/core/ufshcd.c`, `ufs-mediatek.c`, `phy-mtk-ufs.c` | UFS completion stalls / timeouts |
| IOMMU/SMI | `drivers/iommu/mtk_iommu.c`, `drivers/memory/mtk-smi.c` | Display + GPU IOMMU |
| USB | `drivers/usb/musb/mediatek.c`, configfs gadget | ADB over USB, ECM networking |
| Pinctrl | `pinctrl-mt6781.c`, `pinctrl-mtk-mt6781.h` | MT6781 pin/EINT database |
| Watchdog / debug | `mtk_wdt.c`, `misc/fleur_debug.c`, `fleur_panic.c`, `fleur_ramconsole.c`, `init/main.c` | Early-stage logging, boot markers |

Detail: [`modules.md`](modules.md).

## 6. Userspace

- **Arch Linux ARM aarch64** rootfs (systemd) on `/dev/block/sdc7`.
- `initramfs-root/init`: mounts proc/sys/dev, mounts root, `switch_root` into
  `/usr/lib/systemd/systemd` (busybox static provides `/bin/busybox`).
- **Plasma Mobile** starts through `startplasmamobile` with dbus-launch env
  (see deployment guide). KWin composites via the Panfrost Gallium OpenGL
  stack.
- `adb` over the USB gadged (MUSB) is the debug/transport channel.
- Optional USB CDC-ECM networking: phone `10.42.0.2/24`, host `10.42.0.1/24`
  via `work/usb-ecm-setup.sh` + `work/host-usbnet.sh`.

## 7. Host-side tooling and data flow

```
kernel/mt6785-linux  ──(LLVM 19 cross build)──►  arch/arm64/boot/Image
work/stock-musb13-sfb.dtb ─┐
work/empty.cpio.gz ────────┼──(work/pack-usb-test.sh)──► boot-<tag>.img (64 MiB, AVB)
tools/avbtool.py ──────────┘
                                         │
                    work/reboot-to-bootloader.sh
                                         ▼
                              fastboot flash boot_a boot-<tag>.img
                                         ▼
                                   device boots
```

On-device debugging helpers (in `work/`): `peek.c` (raw register read/write
via `/dev/mem`), `drmmode.c`, `i2cprobe.c`, `gpiobb.c`, `bbprobe.c`,
`spmscan.c`, `spmpwr.c`, `dinsample*.c`, `regsample.c`, `stage1.c`
(minimal static PID1), `static-init*.c`.
