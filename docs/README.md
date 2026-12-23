# fleur documentation index

Start here. The docs are split into reference guides and the raw engineering
journal.

| Document | What it covers |
|---|---|
| [`../README.md`](../README.md) | Project overview, features, quick start, config, usage |
| [`architecture.md`](architecture.md) | Target hardware, workspace layout, boot chain, kernel/userspace architecture, host data flow |
| [`modules.md`](modules.md) | Kernel module/API reference (new + modified files), device tree facts, C probe tools, scripts, build environment |
| [`deployment.md`](deployment.md) | Host prerequisites, kernel build, image packing, flashing, verification, USB networking, stock restore, checkpoint policy, repo publishing |
| [`troubleshooting.md`](troubleshooting.md) | Symptom → cause → fix tables for boot, display/DSC, GPU, CPU/power, touch, storage/USB, recovery matrix, open issues |
| [`fleur-hardware.md`](fleur-hardware.md) | Full hardware survey; MT6781 vs MT6785 differences; PMIC, display, touch, audio, camera, storage, connectivity |
| [`fleur-display-dsc.md`](fleur-display-dsc.md) | Verified register-level reference for the DSC-only display pipeline (MMSYS, DSI, DSC_WRAP0, PPS, panel init) |
| [`boot-debug-status.md`](boot-debug-status.md) | Chronological engineering journal of the entire bring-up (all attempts, dead ends, root causes) |

## Quick links

- Kernel patch: [`../patches/fleur-mainline-bringup.patch`](../patches/fleur-mainline-bringup.patch)
- Kernel config: [`../configs/mt6781-fleur.config`](../configs/mt6781-fleur.config)
- Active board DTS/DTB: [`../configs/stock-musb13.dts`](../configs/stock-musb13.dts), [`../configs/stock-musb13-sfb.dtb`](../configs/stock-musb13-sfb.dtb)
- Checkpoint image: `../boot-usbstatic1.img`

## Conventions

- **Checkpoint naming**: `boot-usb<goal><n>.img` while a problem is active;
  once solved the `usb` prefix is dropped (`boot-<goal><n>.img`) and reused
  for the next goal.
- **Slots**: test kernels go to `boot_a`; `boot_b` stays TWRP.
- **Flashing**: always use `work/reboot-to-bootloader.sh` from Arch.
