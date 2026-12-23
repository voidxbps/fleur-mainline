# fleur — Module and API Reference

Reference of every source module, script and helper in the workspace, grouped
by responsibility. Line counts and file paths match the current tree.

## 1. Kernel modifications (`kernel/mt6785-linux`, branch `fleur`)

Full patch: [`patches/fleur-mainline-bringup.patch`](../patches/fleur-mainline-bringup.patch).

### 1.1 New source files

| File | Role |
|---|---|
| `drivers/gpu/drm/panel/panel-novatek-nt35695.c` | Panel driver for the DSC-only `k7s_38_0c_0a_video` panel: DSC PPS init (`0x9D`, 89-byte `0x9E`), 140 ms settle, and deterministic **DSC re-lock** on `enable()` (display off → sleep in/out → `0xF1` unlock → `0x9D 0x01` → re-push PPS → `0x29`). Writes retried 3×. |
| `drivers/misc/fleur_debug.c` | Shared early-boot logging helpers (`fleur_stage_*`) used by panfrost/UFS bring-up. |
| `drivers/misc/fleur_panic.c` | Panic notifier staging output into persistent RAM buffers. |
| `drivers/misc/fleur_ramconsole.c` | Writes a valid MTK `ram_console_buffer` header + pstore console record at early_initcall and on panic. |
| `drivers/soc/mediatek/mtk-emimpu-fleur.c` | EMI MPU region programming for GPU/display (the blocker behind the Panfrost job wedges). |
| `drivers/soc/mediatek/mt6781-mmsys.h` | MT6781 (MT8186-class) DISP routing/mux tables. |
| `drivers/clk/mediatek/clk-mt6781-mm.c` | MT6781 MM clock controller. |
| `drivers/clk/mediatek/clk-mt6781-imp_iic_wrap.c` | MT6781 IMPSYS IIC wrap clocks. |
| `drivers/pinctrl/mediatek/pinctrl-mt6781.c` + `pinctrl-mtk-mt6781.h` | MT6781 pinctrl + EINT map (needed for PMIC INT = EINT 144). |
| `drivers/pmdomain/mediatek/mt6781-pm-domains.h` | MT6781 power-domain table. |
| `include/dt-bindings/clock/mediatek,mt6781-clk.h` | Clock IDs. |
| `arch/arm64/boot/dts/mediatek/mt6781-xiaomi-fleur.dts` | Mainline board DTS (experimental; not the booted DTB yet). |
| `configs/mt6781-fleur.config` | Kernel config fragment/base config (also copied to `configs/` at repo root). |

### 1.2 Modified subsystems

**Display (DRM/KMS)**

| File | Change |
|---|---|
| `drivers/gpu/drm/mediatek/mtk_dsi.c` (+702) | DSC compressed video mode: `PS_SEL` 3-bit field (`GENMASK(18,16)=5`), `SIZE_CON = height<<16 + ps_wc/3` (360), uncompressed-byte porch formulas (`HSA_WC = hsa*3-4`, `HBP_WC=(hbp+hsa)*3-10`, `HFP_WC=hfp*3-12`), fixed 1100 Mbps/lane link rate, PHY timcons, PSCTRL custom header `0xB`. |
| `mtk_ddp_comp.c` (+222) | DSC_WRAP0 driver: CON/PIC/SLICE/CHUNK/BUF/MODE/CFG/OBUF/SHADOW + PPS0..PPS19 packing, `mtk_dsc_start()`. |
| `mtk_disp_ovl.c`, `mtk_disp_rdma.c`, `mtk_crtc.c`, `mtk_drm_drv.c` | Routing (0xF04..0xF38), packet/underflow handling, component registration. |
| `mtk_disp_aal.c`, `color.c`, `ccorr.c`, `gamma.c` | PQ chain registration in fixed order. |
| `drivers/soc/mediatek/mtk-mmsys.c`, `mtk-mutex.c` | MT6781 mux tables and module bit map. |
| `drivers/gpu/drm/sysfb/simpledrm.c`, `drm_fbdev_dma.c` | Simple-framebuffer hand-off before DRM. |

**GPU (Panfrost)**

| File | Change |
|---|---|
| `panfrost_device.c` (+237) | MT6781 init, clock/power sequencing, runtime-suspend forbidden, debug plumbing. |
| `panfrost_job.c` (+461) | Job submission fixes for MT6781, staged debug logs (`fleur_debug_log` module param, default 0), timeout diagnostics. |
| `panfrost_drv.c` (+166), `panfrost_gpu.c`, `panfrost_mmu.c`, `panfrost_devfreq.c`, `panfrost_gem.c` | Device init, stack/probe ordering, devfreq OPP handling. |
| `drivers/gpu/drm/drm_gem.c`, `drm_gem_shmem_helper.c`, `drm_file.c`, `drm_ioctl.c` | Debug-gated logging so the hot path is quiet. |

**Power / clocks / PMIC**

- `drivers/clk/mediatek/clk-mt6785-top.c`: MT6781 topckgen map (`CK_CFG_0 = 0x40`,
  stride 0x10, per-mux update bits; MFG parents `clk26m, mfgpll_ck, mainpll_d3,
  mainpll_d5`; removed the MT6785 MFG mux notifier).
- `drivers/pmdomain/mediatek/mtk-pm-domains.c` (+196): MT6781 domains.
- `drivers/mfd/mt6397-core.c`, `drivers/rtc/rtc-mt6397.c`,
  `drivers/power/supply/mt6359_gauge.c` (+150), `mt6359-auxadc.c`:
  MT6358 main PMIC + MT6370 sub-PMIC support.
- `drivers/soc/mediatek/mtk-pmic-wrap.c`: wrapper IRQ routing.

**Input / USB / storage / IOMMU**

- `drivers/input/touchscreen/focaltech-ft3418.c`: FT3518 driver, bit-bang I2C-0
  at 0x38, EINT 15, lift-frame `4a f8 0a f8 00 00` → UP, 10 points, 3 keys.
  **Never unbind it on a live panel** (bitbang bus wedge, reboot only).
- `drivers/usb/musb/mediatek.c`: MUSB host/gadget glue; configfs ADB + ECM.
- `drivers/ufs/core/ufshcd.c`, `drivers/ufs/host/ufs-mediatek.c`,
  `drivers/phy/mediatek/phy-mtk-ufs.c`: UFS completion stall fixes.
- `drivers/iommu/mtk_iommu.c`, `drivers/memory/mtk-smi.c`: display/GPU IOMMU.
- `drivers/watchdog/mtk_wdt.c`: watchdog behaviour/tuning.
- `drivers/i2c/busses/i2c-mt65xx.c`: I2C adapters for PMIC/touch/audio.
- `drivers/power/reset/reboot-mode.c`: reboot-to-bootloader reason.
- `init/main.c` (+57): early boot stage markers.

### 1.3 Kernel configuration (`configs/mt6781-fleur.config`)

9,935 lines, Linux 7.3.4, clang 19. Key options:

| Option | Value |
|---|---|
| `CONFIG_DRM_MEDIATEK` | `y` |
| `CONFIG_DRM_DISPLAY_DSC_HELPER` | `y` |
| `CONFIG_DRM_PANEL_NOVATEK_NT35695` | `y` |
| `CONFIG_DRM_SIMPLEDRM` | `y` |
| `CONFIG_DRM_PANFROST` | `y` (module/driver) |
| `CONFIG_MTK_SCPSYS` / `_PM_DOMAINS` | `y` |
| `CONFIG_COMMON_CLK_MT6785*` | `y` |
| `CONFIG_MFD_MT6397`, `CONFIG_REGULATOR_MT6358`, `CONFIG_RTC_DRV_MT6397` | `y` |
| `CONFIG_MT6359_GAUGE` | `y` |
| `CONFIG_MTK_PMIC_WRAP`, `CONFIG_MTK_IOMMU`, `CONFIG_MTK_SMI` | `y` |
| `CONFIG_USB_MUSB_MEDIATEK`, `CONFIG_USB_CONFIGFS`, `_F_ECM` | `y` |
| `CONFIG_EXT4_FS`, `CONFIG_ARM_PSCI_FW` | `y` |
| `CONFIG_LOCALVERSION` | `"-mt6781"` |

## 2. Device tree

| File | Notes |
|---|---|
| `work/stock-musb13.dts` (→ `configs/stock-musb13.dts`) | Decompiled stock DTS, used as the live board DTB source. Contains the PSCI node, PMIC/MT6358 keys, panel, touch, etc. |
| `configs/stock-musb13-sfb.dtb` | The DTB actually packed into every image (`work/pack-usb-test.sh` default). |
| `work/stock.dts` | Raw stock DTS dump for reference. |
| `work/stock-*.dtb/.dts` | Historical probe variants (kept, small). |
| `kernel/.../mt6781-xiaomi-fleur.dts` | Mainline board file under development. |

Important DT facts (see journal for register-level detail):
- `psci { compatible = "arm,psci-1.0"; method = "smc"; }` is required for 8 CPUs.
- `main_pmic` interrupt is EINT 144 = GPIO202; `pmic_keys` is a **direct child**
  of the MT6358 node.
- Display uses MT8186-class MMSYS routing + `disp_dsc_wrap@14012000`.

## 3. Userspace probes and tools (`work/*.c`)

| Source | Purpose |
|---|---|
| `peek.c` | Raw physical register read/write via `/dev/mem` mmap. Usage: `peek [w] <addr> <count> [offset]`. |
| `drmmode.c` | Query/set DRM modes via the KMS API. |
| `minigl.c` | Minimal EGL/GLES2 probe to exercise Panfrost rendering. |
| `gpiobb.c` | Bit-bang GPIO probe (pinctrl). |
| `bbprobe.c` | I2C bit-bang bus probe. |
| `i2cprobe.c`, `i2cprobe2.c` | I2C bus scan / register read. |
| `dinsample.c`, `dinsample2.c`, `dinsample3.c` | Digital-in (bin) sample/readback tests. |
| `regsample.c` | Clock/regulator sample dump. |
| `spmscan.c`, `spmpwr.c` | SPM register scan and power kick experiment. |
| `gpu-poweron.c` | Manually enable GPU power rails/clocks. |
| `stage1.c` | Minimal static PID1 for kernel 7: mounts `/dev/block/sdc7`, execs systemd. |
| `static-init.c`, `static-init-v2.c` | Earlier static PID1 prototypes. |
| `reboot-bl.c`, `reboot-bootloader.c` | RTC/WDT RESTART2 helper to enter fastboot from Arch. `reboot-to-bootloader.sh` pushes `reboot-bootloader`. |
| `mkinit2.c` | PID1 that mounts `/data` and execs a script. |

Compiled binaries (untracked build outputs) use the same names.

## 4. Scripts

### `work/pack-usb-test.sh [tag]`
Build a boot image from the built kernel + DTB + empty ramdisk.
- Inputs: `kernel/mt6785-linux/arch/arm64/boot/Image`, `work/stock-musb13-sfb.dtb` (override with `DTB=...`), `work/empty.cpio.gz`.
- Calls `sysroot/usr/bin/mkbootimg` (header v2, base 0x40000000, pagesize 2048, os 12.0.0/2024-12, cmdline `bootopt=64S3,32N2,64N2 buildvariant=user`).
- Adds AVB hash footer with `tools/avbtool.py` → `boot-<tag>.img` (64 MiB) and `boot-<tag>-avb.img` (13.9 MiB).

### `work/reboot-to-bootloader.sh`
Reboot the phone into fastboot regardless of current state (Arch/ADB, TWRP,
already fastboot). For Arch it pushes the RESTART2 helper to
`/run/reboot-bootloader`, sets the bootloader reason and triggers a watchdog
reset. **Always use this** instead of `adb reboot bootloader`.

### `work/fb.sh {flash IMG | bootloader | state | erase PART}`
Bounded fastboot/adb wrapper (`sudo fastboot` with 25 s timeouts, auto-check
slot a, `set_active a`, reboot).

### `work/host-usbnet.sh` + `work/usb-ecm-setup.sh`
Enable USB CDC-ECM between host and phone: host side configures the `enx*`
interface to `10.42.0.1/24`, enables forwarding + NAT; device side adds the
ECM function to gadget `g1` and sets the phone to `10.42.0.2/24`.
Rebind survives ADB disconnect; phone USB gadget name `musb-hdrc.1.auto`.

### `work/restore-stock.sh`
Restore stock firmware from `rom/fleur_global_images_OS1.0.9.0.TKEMIXM_13.0/images`
(flashes boot/dtbo/vbmeta/lk/gz/tee/sspm/scp/md1img/audio_dsp/pi_img/spmfw/logo
on both slots, super, preloader, erases state/userdata, flashes userdata+cust).

### `build-boot-image.sh` (legacy)
First-generation packer for the mainline DTS build. Kept for reference; the
current packer is `work/pack-usb-test.sh`.

### `initramfs/init`, `initramfs-root/init`, top-level `init`
Early init scripts used during bring-up. The current one mounts proc/sys/dev,
mounts `/dev/block/sdc7` rw, marks root and `switch_root`s to systemd using
busybox.

### `tools/avbtool.py`
AVB footer/signing helper (used with `--algorithm NONE` because the device
accepts hash footers with no signing key).

## 5. Build environment

| Tool | Location |
|---|---|
| Clang/LLVM 19 | `/usr/lib/llvm-19/bin` (the `work/llvm-bin` symlinks are stale) |
| mkbootimg / unpack_bootimg | `sysroot/usr/bin/` (from AOSP `mkbootimg` package) |
| Busybox (static) | `sysroot/usr/bin/busybox` and `initramfs-root/bin/busybox` |
| Python 3 | host python3 (for `avbtool.py`) |
| adb / fastboot | `/usr/local/bin/` |
| mtkclient | `mtkclient/` + `mtk-venv/` (Python venv) |
| QEMU aarch64 | `qemu-system-aarch64` (optional early boot repro) |
