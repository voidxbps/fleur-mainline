# fleur mainline boot debug status (2026-12-07)

## Tools set up this session

- **GhidraMCP 2.0 + Ghidra 12.1.4** under `ghidra-mcp/`. Start with
  `ghidra-mcp/start.sh [binary]`. Project config `opencode.json` registers the
  MCP server at `http://127.0.0.1:8081/mcp`. LK is loaded with
  `GHIDRA_LANG='ARM:LE:32:v8'` and base `0x40000000` (code starts at file
  offset `0x200`); `analyze_lk.py` creates an entry function and re-analyses.
- **QEMU** (`qemu-system-aarch64`)可用于复现早期启动:
  ```
  qemu-system-aarch64 -M virt -cpu cortex-a57 -m 2G -display none \
    -serial file:/tmp/serial.out -kernel arch/arm64/boot/Image \
    -dtb arch/arm64/boot/dts/mediatek/mt6781-xiaomi-fleur.dtb \
    -append 'console=ttyAMA0 earlycon=pl011,0x09000000 panic=10'
  ```
  With QEMU's own DTB the kernel boots to userspace-init fine. With the fleur
  DTB it reaches `initmem setup node 0` and then spends a very long time in
  `__pi_map_range` (6 GiB linear map) — no panic there.

## Confirmed on hardware

- TWRP (`twrp-3.7.1_12-0-fleur.img`) boots on slot **a** and **b**.
- Unmodified stock `boot.img` boots on slot **a** (MTP mode, ADB off) but
  **fails on slot b** — slot b has an Android-boot problem independent of us.
  Keep test kernels on slot **a**, TWRP on slot **b**.
- Our AVB footer (`avbtool add_hash_footer --algorithm NONE`, as in TWRP) is
  accepted: the phone attempts to boot our image instead of rejecting it.
- Boot header now matches stock byte-for-byte except kernel/ramdisk/DTB sizes
  and cmdline: base `0x40000000`, offsets `0x80000`/`0x7c80000`/`0xbc80000`,
  tags `0xbc80000`, header v2, page 2048, no board name, os_version 12.0.0.
- Tested and all failed: GCC and LLVM builds; raw and gzip kernels; our DTB,
  stock DTB; our ramdisk, stock ramdisk; with and without AVB footer;
  slot a and slot b.

## LK findings (Ghidra)

- `FUN_40039d3c` at `0x40039d3c` is the partition/boot-image loader wrapper;
  it checks the "ANDROID!" magic (`0x4007cc0c`) and page-aligns sizes.
- LK strings confirm header validation (`boot image header magic error`) and
  that it logs all header fields. No UART capture exists to read those logs.

## Not productive / reverted

- Writing stage markers into ramoops: TWRP's pstore stays empty (console/pmsg
  zones are zapped on probe; dmesg-zone kmsg header format also not accepted).
- Writing markers from init to block devices: unsafe (can corrupt partitions)
  and produced no marker — reverted. Keep `initramfs-root/init` free of writes
  to block devices.

## DTB defects found and fixed this session

- `mt6785.dtsi`'s seninf endpoints referenced undefined sensors
  (`imx355_out`, `ov13b10_out`, `ov64b40_out`); the DTB was only produced
  because of `-f` in `DTC_FLAGS_mt6781-xiaomi-fleur`. Added disabled dummy
  sensor nodes and removed `-f`, so the DTB now builds without errors.
- Removed the vendor-style `LEVEL_HIGH` override for the ARM arch timer
  (mainline GIC requires `LEVEL_LOW` PPIs).
- Added back an empty `reserved-memory` node (LK expects it).
- MT6781 IRQ differences from the MT6785 base that are now overridden:
  UART0 112, pwrap 194, UFS 289, I2C5 354, **system timer 207** (base: 224),
  I2C0 105, MMC1 101 (base: 102), xHCI 97, LVTS thermal 99 (base: 100).
  All LEVEL_HIGH on fleur.
- Compared every enabled-node IRQ in our DTB against the real stock DTB
  (extracted from stock `boot.img` at file offset `0x1f04040`). Display blocks
  (OVL/RDMA/color/CCORR/mutex) still carry MT6785 IRQ numbers, but no display
  driver is enabled yet; those can be fixed when display bring-up starts.
  *(Superseded: display is fully working as of usb460 — see the Dec-18
  addendum at the end of this file. The MT6785 IRQ numbers are harmless.)*
- Also added `watchdog.stop_on_reboot=0` back to the boot cmdline (used by the
  working rosemary kernel).

## QEMU panic reproduction

With the fleur DTB in QEMU, boot panics very early. After patching GIC addresses
to QEMU virt values (`0x08000000`/`0x080a0000`), the next panic is in
`mtk_sysirq_set_type` from `mtk_syst_init` — a QEMU-only artifact (no MTK
registers), but it confirms the workflow: a board DTB + QEMU serial output can
surface early panics. The hardware failure still has no captured log.

## RAM-console writer implemented (no output => dies before early_initcall)

Fetched the exact upstream source from Xiaomi's `fleur-s-oss` branch:
`drivers/misc/mediatek/ram_console/mtk_ram_console.c` and `fs/pstore/ram.c`
(saved under `/tmp/mtk-rc/` and `/tmp/ram.c` for reference). Key facts:

- `struct ram_console_buffer` is 64 bytes, sig `REBOOT_REASON_SIG = 0x43474244`,
  `sz_buffer` must equal the region size (`0x800` at `0x11d000`). A header that
  passes `ram_console_check_header()` makes `/proc/last_kmsg` dump the raw
  buffer. The console text path on this build goes through
  `pstore_console_show()`.
- Stock ramoops defaults: `record_size = 0x1000`, two console zones. Layout:
  dmesg[80] `0x4d010000`, console `0x4d060000`, bconsole `0x4d0a0000`,
  pmsg `0x4d0e0000`. The earlier attempts targeted `0x4d010000` and
  `0x4d090000`, i.e. the wrong zones.

Implemented `drivers/misc/fleur_ramconsole.c` (compiled in) which writes:
1. a valid `ram_console_buffer` header + text at `0x11d000` (`early_initcall`),
2. a valid `persistent_ram_buffer` pstore console record at `0x4d060000`,
3. both again from a panic notifier.

Tested on hardware: `/proc/last_kmsg` still shows only
`ram console header, hw_status: 6, fiq step 0. Not Clear, old status is 6.`
and pstore is empty. Since the writer is in `System.map` and uses the exact
upstream formats, the most likely explanation is that **the kernel never
reaches `early_initcall` on the device** — it fails earlier than all our
instrumentation. This is consistent with no UART/pstore/marker ever appearing.

## Definitive isolation result

A full cross-matrix was run on hardware:

| Kernel | Ramdisk | DTB | Cmdline | Result |
|---|---|---|---|---|
| stock | stock | stock | stock | **boots** (Android MTP) |
| stock | stock | stock | ours | **boots** (Android MTP) |
| stock | stock | stock + one extra file | ours | **boots** |
| stock | stock | stock, /init = shell script exec'ing original init | ours | **boots** |
| ours (LLVM) | stock | stock | stock | **fastboot/reboot loop** |
| ours (GCC) | ours | ours | ours | fastboot/reboot loop |
| ours (generic defconfig) | ours | ours | ours | BootROM |

Therefore **the mainline kernel Image itself is the sole failing component**.
It is not the boot header, AVB footer, DTB, ramdisk, cmdline, slot state, or
toolchain. It fails before `early_initcall`, before pstore, and before any
marker we can plant — even an MMU-off write at the first instruction of
`head.S` was not observable afterwards.

No further progress is possible without an external trace (UART/JTAG, or a
BootROM-level memory read). All kernel-side instrumentation has been reverted.

## Assembly-level probe (also negative)

Added a probe at the very first instructions of `primary_entry`
(`arch/arm64/kernel/head.S`) that, with the MMU off, writes a valid MTK RAM
console header plus `FLEUR_ASM_ENTRY` to physical SRAM `0x11d000` using only
caller-saved registers and without touching x0 (the FDT pointer). The Image was
built and booted on hardware. TWRP's `/proc/last_kmsg` still showed only the
header summary — no marker.

Conclusion: either LK never transfers control to our kernel image, or the
bootloader overwrites the RAM console region during its own boot. Since even
an MMU-off write at the first kernel instruction is not visible afterwards,
this path cannot diagnose the failure. The instrumentation has been reverted.

## SOLVED — native Arch/systemd boots on the phone (2026-12-10)

Final working recipe (all objective markers verified on hardware):

1. Kernel config: `configs/mt6781-fleur.config` plus
   `CONFIG_INITRAMFS_SOURCE` pointing at `work/embedded-init` (a static ARM64
   `/init` compiled from `work/static-init.c`).
2. Two kernel patches in `init/main.c`:
   - call `devtmpfs_mount()` in `kernel_init_freeable()` (this kernel only
     mounts devtmpfs from `prepare_namespace()`, which is skipped when an
     initramfs `/init` exists).
   - hard-override the command line at the start of `setup_command_line()`
     to drop LK's `slub_debug=OFZPU page_owner=on`, which caused SLUB
     corruption (`object_err` → `__refill_obj_stock` Oops) during systemd
     startup. `CONFIG_CMDLINE_FORCE` does **not** work on this arm64 path.
3. Boot image (`boot-v2clean-avb.img`) built with the **stock** boot-image
   cmdline `bootopt=64S3,32N2,64N2 buildvariant=user`. A placeholder cmdline
   such as `x` prevents LK from booting the image at all.
4. `/init` mounts `/dev/block/sdc7` (the `cust` partition holding
   `arch/rootfs-small.img`), bind-mounts `/dev`, `/proc`, `/sys`, then
   `chroot`s and execs `/usr/lib/systemd/systemd`.

Verified on device: `fleur-v2-marker` with content `V2`, and
`/arch-boot-marker` containing `ARCH_SYSTEMD_ALIVE Tue Dec 8 14:30:44 UTC
2026`. The phone's systemd journal (`/var/log/journal/.../system.journal`)
contains a complete multi-user boot with the MT6781 DTB. ADB is not available
in this rootfs (no adbd unit), but the console/root login path is native.

Slot `a` is active with `boot-v2clean-avb.img` (the verified-good image);
slot `b` holds TWRP as a recovery fallback. A native glibc `adbd` (Debian
arm64 `adbd` 34.0.5 plus its Android libraries) was later installed into the
rootfs at `/opt/fleur-adb` together with a `fleur-adbd.service` unit that sets
up a configfs gadget via `adbd-usb-gadget`. The phone journal confirms **adbd
starts** (`adbd started`, listening on tcp:5555 and vsock:5555). USB ADB does
not appear because this kernel exposes no UDC device (no `musb-hdrc` gadget
probe), so the configfs gadget cannot be bound. TCP ADB is available on port
5555 if the phone gains network connectivity. The boot itself remains complete
and stable.

Key detail discovered late: the boot-image cmdline must be the stock
`bootopt=64S3,32N2,64N2 buildvariant=user`. A placeholder cmdline such as `x`
makes LK refuse to boot the image entirely, which masked several later tests.

## Phone-side breakthrough (2026-12-10, still in progress)

- Embedded the initramfs directly in the kernel via `CONFIG_INITRAMFS_SOURCE`
  with a static ARM64 `/init`. This removes LK's separate-ramdisk handling.
- Added a kernel patch in `init/main.c`: call `devtmpfs_mount()` in
  `kernel_init_freeable()`. This kernel only mounts devtmpfs from
  `prepare_namespace()`, which is skipped when an initramfs `/init` exists —
  without this patch `/dev/block/*` never appears and no rootfs can be mounted.
  With the patch, `/dev/block/sdc7` appears and the static `/init` mounts the
  Arch rootfs from UFS and execs `/usr/lib/systemd/systemd` on the **phone**
  (confirmed by `fleur-devtmpfs-marker` on `sdc7` and `expdb` logs).
- Phone then reaches systemd startup but the kernel Oopses
  (`__refill_obj_stock` → `__memcg_slab_free_hook` → `kfree` →
  `scm_detach_fds`) around 3.4 s; init is killed and the phone reboots.
  QEMU with the same kernel/rootfs continues to a login prompt.
- LK appends `slub_debug=OFZPU page_owner=on`; `CONFIG_CMDLINE_FORCE` does not
  work on this arm64 path, so a hard override was added in
  `setup_command_line()`. Attempts to disable `CONFIG_MEMCG` and
  `CONFIG_SLUB_DEBUG` are in progress.
- `/dev/pmsg0` markers and pstore were unreliable because clean boots do not
  flush a fresh record and ramoops params come from LK's cmdline.

## Later alternatives (2026-12-09/10)

- Built a real arm64 initramfs with `mkinitcpio` inside an emulated chroot
  (`work/arch-initramfs.img`, 15 MB) and installed kernel modules into the
  Arch image. Booted **that exact initramfs + rootfs** in QEMU: reaches a full
  login prompt. So the initramfs is also correct.
- Tried patching LK's appended `root=/dev/ram`; both string-patch variants
  bricked the phone. Recovered twice via `mtkclient --skipwdt` BootROM writes
  of the stock `lk.img`. **Do not patch LK again.**
- mtkclient needs `--skipwdt` to hold the BootROM link; `peek` of the pstore
  region did not connect reliably.
- Device restored to TWRP on `boot_a`. Final conclusion unchanged: kernel,
  rootfs and initramfs all boot in QEMU; the phone's LK→kernel handoff is the
  only failure and needs a UART/JTAG trace.

## Decisive QEMU result (2026-12-08)

Booting the **same kernel 7 Image and the same Arch rootfs image** in QEMU
(`-M virt,gic-version=3`, root=/dev/vda, init=/usr/lib/systemd/systemd) reaches
a full Arch Linux ARM login prompt on the serial console:

```
[ OK ] Reached target Multi-User System
Arch Linux ARM 7.3.4-mt6781-... (ttyAMA0)
fleur login:
```

This proves the kernel and rootfs are correct. The phone-only failure is the
root/init handoff: LK appends `root=/dev/ram` after our cmdline, and custom
initramfs stage‑2 handoff never produces evidence on the device. Forcing the
kernel cmdline and using direct device paths/UUID did not change the phone
result. TWRP has no kexec and no netconsole, so those trace options are
unavailable. The next reliable step is a UART/JTAG capture of the phone's
stage‑2 failure.

Disk cleanup: removed redundant boot images, the Arch tarball/extracted tree,
and the Ghidra install directory (~9.6 GB freed).

## Final isolation (2026-12-08)

With a repacked initramfs containing the repo's original 66 KB static ELF, the
stage-1 marker `K2-ELF mount=` still appears on each boot — so repacking and
kernel 7 both work. A hand-compiled 2 KB static ELF using the same raw-syscall
pattern does **not** produce its marker, so the remaining failure is confined to
the custom ELF payload. Every other layer has been verified independently:

- kernel 7 + no-PSCI DTB + slim image → reaches `Run /init as init process`;
- UFS → 128 GB `sdc` with all partitions, ext4 root mounts;
- Arch rootfs → `/sbin/init` → systemd, present on `sdc7` and `/data/gentoo.img`.

The device is left in TWRP with a working kernel in `boot_a`. A UART/JTAG trace
of the custom ELF's first instructions is required to go further.

## Final kernel-7 status (2026-12-08)

- Kernel 7 + no-PSCI DTB + slim (~11 MB) image **boots to userspace** with the
  unmodified ramdisk (pstore: `Run /init as init process`).
- Arch rootfs is present on `sdc7` and `/data/gentoo.img`, with systemd.
- Repacking any initramfs (root ownership, dirs-first cpio, clean gzip, static
  ELF, devtmpfs paths) causes stage 1 to write its marker but stage 2 never
  produces its `/data` marker. The failing element is the custom initramfs, not
  the kernel, storage, DTB or rootfs.
- Verified reference: `voidxbps/poco-m4-pro-gentoo` uses stock 4.14 kernel;
  its 6.18 notes confirm the same kernel-7-class blockers (size, PSCI/SMC,
  no USB after boot).

State: TWRP restored on boot_a, active a. No blind changes beyond this point.

## Kernel 7 + native init: verified progress (2026-12-08)

- **TrustZone crash root cause found and fixed**: removing the `psci` node from
  the DTB (`work/fleur-nopsci.dtb`) makes `expdb` GZ panic count go to **0**.
  PSCI SMC calls from mainline were crashing the secure world.
- **Kernel size fixed**: slimming the config to ~11 MB compressed
  (`work/Image-slim2.gz`) removed the bootloader kernel-slot constraint.
- **Kernel 7 reaches userspace**: with the no-PSCI DTB, slim kernel and the
  *unmodified* stock/repo ramdisk, pstore shows `Run /init as init process`
  and Android init messages. So kernel 7 itself is now viable.
- Arch rootfs is on internal storage: `arch/rootfs-small.img` (900 MB ext4,
  752 MB used, systemd PID1, empty root password) written to `sdc7` and also
  pushed to `/data/gentoo.img`. ADB key installed in `/data/misc/adb/adb_keys`
  with trailing newline. `/data` restored as f2fs from the stock image.
- **Remaining blocker**: with our custom/repacked initramfs (shell or static
  ELF), no boot marker appears and no USB comes up, while the unmodified ramdisk
  runs. The difference is specifically our repacked initramfs, not the kernel.
  Repacking with `gzip -n`, clean cpio paths, static ELF with writable PT_LOAD,
  devtmpfs device paths and direct systemd exec were all tried without success.
- Reference project `voidxbps/poco-m4-pro-gentoo` validated the boot chain
  (static ELF stage1, stage2 loop mount, configfs ADB, framebuffer TTY) and
  confirmed the bootloader appends `root=/dev/ram` after our cmdline.

State: TWRP restored on boot_a, active a. Kernel 7 builds cleanly.

## Arch Linux ARM attempt (2026-12-08)

- Arch Linux ARM aarch64 rootfs downloaded and extracted to `arch/rootfs/`,
  trimmed to 752 MB (removed firmware, modules, docs, locales, headers),
  packaged as `arch/rootfs-small.img` (900 MB ext4) with systemd as default
  target, empty root password, hostname and fstab.
- UFS was made to work: stock DTB patched to drop `resets`, `vcc-supply`,
  `clocks`/`clock-names`/`freq-table-hz` from the ufshci node, and
  `lanes-per-direction = <1>` added. Kernel patches make UFS PHY clocks optional
  and skip reset lookups. Result: `sdc` 128 GB and all 60 partitions appear,
  UFS links up, ext4 rootfs written successfully.
- Arch image was placed on `cust` (sdc7), `userdata` and `super` at various
  times. Boot command line used `root=/dev/sdc7 rootfstype=ext4 rw rootwait
  init=/usr/lib/systemd/systemd selinux=0`.
- **Blocker:** every boot with our kernel produces a TrustZone (`GZ`) exception
  in `expdb`: `GZ kernel exception: current instruction abort!`, EL2 backtrace
  PC `0x200`, LR `0x0`, leading to HWT reboot into BootROM. Verified objectively
  via expdb panic counts; not dependent on screen observation. Disabling SELinux,
  KASLR, SMP, SMC-using MTK drivers, and the diagnostic panic init did not stop it.
- Restoring stock `super`, preloader, vbmeta, dtbo, lk, gz, tee, sspm, scp,
  md1img, audio_dsp and pi_img did not stop it either. With no kernel that boots,
  the Arch userspace cannot be validated beyond the image being present on disk.

State: TWRP restored on both slots, active b. Device usable. No blind kernel
changes are justified without a UART/JTAG trace of the GZ exception.

## Best remaining log path: MTK RAM console

TWRP's kernel exposes MediaTek's RAM console at `/proc/last_kmsg`. Its own
dmesg gives the exact region:

```
ram_console:[DT] 0x800@0x11d000, 0x1(0xec0)
ram_console: using sram:0x11d000
ram_console: buffer start: 0xffffff800814b000, size: 0x800
```

So a tiny driver in our kernel that writes a valid MTK ram-console header plus
panic text to physical SRAM `0x11d000` (size `0x800`) should make the message
survive into TWRP's `/proc/last_kmsg`. The header layout is still to be derived
from the TWRP kernel (`ram_console` strings are at file offsets `0x15ffdfe`,
`0x1509505`, `0x151db6f` in the decompressed `Image`). Ghidra currently
cannot finish analysis of the 31 MB kernel without exhausting RAM, so a
targeted disassembly of the `ram_console_read` function is needed.

## SOLVED — USB gadget / ADB over USB works (2026-12-10, kernel #108)

Verified on hardware: host enumerates `18d1:0100 ADB device`, `adb devices`
shows the phone, `adb shell` works as root. UDC is `musb-hdrc.1.auto` at
high-speed, gadget state `configured`, `fleur-adbd.service` active.

Key facts established this session:

- **MT6781 USB is a USB2-only Inventra MUSB controller, not MTU3.** Proof
  from the live TWRP system: vendor module `musb_hdrc`, UDC `musb-hdrc`,
  `/proc/iomem` `11200000-1120ffff`. All MTU3 attempts were the wrong IP.
- **The stock-DTB lineage is the working base.** Every image that reached
  systemd used a stock-derived DTB (v2clean, stockmtu3, revertall). The
  mt6785.dtsi-based `mt6781-xiaomi-fleur.dts` has never reached systemd
  (dies before early_initcall; still unresolved — candidates are early
  clock/GIC/timer differences vs. stock). Do not debug USB there until
  that DTB boots at all.
- **Working recipe (boot-usb20):**
  1. Kernel: current tree + `.config` with `CONFIG_USB_MUSB_HDRC=y`,
     `CONFIG_USB_MUSB_GADGET=y`, `CONFIG_USB_MUSB_MEDIATEK=y`,
     `CONFIG_MUSB_PIO_ONLY=y`, `CONFIG_TYPEC=m` (builtin Type-C broke
     boot in bisect), `CONFIG_BLK_DEV_RAM` off. Saved to
     `configs/mt6781-fleur.config`.
  2. Kernel patch in `drivers/usb/musb/mediatek.c`: clocks via
     `devm_clk_bulk_get_optional()` — with the stock DTB there are no
     mainline clock providers for USB, and the mandatory bulk get
     deferred probe forever (the original musbdtb failure).
  3. DTB: `work/stock-nopsci.dtb` edited (`work/stock-musb2.dts` is the
     full decompiled/edited source, `work/stock-musb2.dtb` compiled):
     usb0 compatible += `mediatek,mtk-musb`, `clocks`/`clock-names`
     properties deleted, second `reg` entry (0x11ca0000 PHY window)
     deleted so it does not collide with the tphy node, `dr_mode =
     "peripheral"`, `usb-role-switch` removed. PHY is the stock
     `generic-tphy-v1` node at 0x11ca0000 (mainline tphy-v1 driver
     probes it, ref clock is stock `clk26m` fixed-clock).
  4. Embedded init: the exact `/init` binary extracted from the #85
     (v2clean) kernel. Newly compiled static inits (gcc -static,
     diag3 and a V2 rewrite) did not boot — reason not isolated (a
     stray `init.diag3.bak` file was also removed from the initramfs
     tree at the same time). Keep the #85 binary.
  5. Userspace: `/opt/fleur-adb/adbd-usb-gadget` in `arch/rootfs-adb.img`
     made idempotent (`ln -sf`, skip ffs mount if mounted) and
     `activate` retries the UDC write for up to ~20 s — FunctionFS
     bind fails with ENODEV until adbd has opened ep0. The image was
     edited via loop mount and flashed to `cust` (sdc7).
  6. Boot image: same v2clean header parameters as before;
     `boot-usb20-avb.img` is on slot a, TWRP on slot b.

Remaining USB work: dual-role/host mode (needs the MT6370 TCPC role
switch, `CONFIG_TYPEC_TCPCI_MT6370` + connector node; currently
gadget-only peripheral), and removing the debug `CONFIG_FLEUR_RAMCONSOLE`
SRAM logger once the mainline DTS boot problem is understood.

## Root moved to userdata (2026-12-10)

The rootfs now lives on `userdata` (`/dev/sdc59`, 107 GiB) instead of the
2 GiB `cust` partition (`sdc7`, whose 1.2 GiB ext4 filesystem showed only
215 MiB free). Stock f2fs userdata was reformatted to ext4 on-device
(`mkfs.ext4 /dev/sdc59`) and the rootfs copied over with tar. Booting uses
a binary-patched copy of the #85 embedded `/init`: its first mount path
string `/dev/block/sdc7` was rewritten to `/dev/sdc59` (the plain node —
`/dev/block/sdc59` does not exist without udev symlinks), keeping
`/dev/sdc7` as fallback. Verified: `/dev/sdc59 on /` 106 GiB, 99 GiB
available, USB ADB `configured`. The old sdc7 rootfs is left intact as a
fallback. Note the host-side `arch/rootfs-adb.img` still contains the
small cust image; the live root is the sdc59 copy.

Also added `work/reboot-to-bootloader.sh` (+ on-device helper
`/usr/local/bin/fleur-reboot-bootloader`, source `work/reboot-bootloader.c`):
the Debian adbd ignores `adb reboot bootloader`, so the helper issues the
Android `RESTART2("bootloader")` syscall on-device. The script re-pushes
the helper if it is missing/empty (unclean reboots can truncate it to
0 bytes via ext4 journal replay) and `sync`s before rebooting.

## GPU: panfrost probes, EGL works, jobs still wedge (2026-12-11)

Mali-G57 MC2 (Valhall, ID 0x90930010) probed by panfrost: `/dev/dri/card0`
+ `renderD128` exist, Mesa 26.3.1 EGL surfaceless reports
`Mali-G57 MC2 (Panfrost)` GLES 3.1. Job execution still fails
(`SHADER_READY` never sets in-kernel, `AS_ACTIVE bit stuck`, sched
timeouts; glmark2 wedges on first job).

What works / was established (all empirically, via `/dev/mem` helpers
`work/peek.c`, `work/spmpwr.c`, `work/spmscan.c`, `work/gpu-poweron.c`):

- MT6781 SPM mapping is **sequential**, unlike MT6785's scrambled map:
  domain *n* → ctl reg `0x300+4n` (SPM base 0x10006000), STA bit *n* at
  `0x160`, STA2nd bit *n* at `0x16c`. GPU chain: 0=MFG_ASYNC, 1=MFG,
  2=MFG_CORE0, 3=MFG_CORE1. Implemented in
  `drivers/pmdomain/mediatek/mt6781-pm-domains.h` (new
  `mediatek,mt6781-power-controller` compatible) — the driver now
  probes and powers the domains (with the earlier
  missing-domain-supply `-ENODEV` tolerated).
- SRAM power-down bits on MT6781 are **inverted** vs MT6785
  (`MTK_SCPD_SRAM_PDN_INVERTED` needed on CORE0/CORE1): with BIT8 set
  (SRAM on) the shader/L2 READY bits set instantly from userspace
  (`SHADER_PWRON_LO=0x5` → `SHADER_READY_LO=0x5`).
- Panfrost data for `mediatek,mt6781-mali` reuses MT6785 features
  with 2 pm domains (core0/core1). DTB `work/stock-musb7.dtb` (stock
  lineage + mt6785-topckgen/mfgcfg/apmixedsys compatibles + SPM
  subtree + GPU node) boots and probes cleanly.
- Clock framework reports mfgpll/top_mfg/mfg_bg3d at 300 MHz enabled,
  topckgen mux gate latches from userspace, but the **GPU timestamp
  counter stays at 0 in every configuration tried** (all 4 mux
  parents, both mfgcfg banks) — core clocking is still not reaching
  the GPU, or the timestamp domain is separately gated. Writes to
  mfgcfg bank0 SET (`+0x4`, MT6785-style) reliably wedge the GPU bus
  on next access; bank1 (`+0x14`) latches a gate group (`0xc03f` at
  `+0x10`) safely but doesn’t start the timestamp either.
- Infracfg TOPAXI_1 protection bits 19–20 stay set; MT6785 CLR
  offsets (0x2ac) do not clear them on MT6781.

Next step for GPU execution: extract the vendor `clk-mt6781-mfg`
gate table / gpufreq power sequence from the stock kernel
disassembly (`/tmp/opencode/fleur-usb/stock-disasm.txt`, clk
registration region around 0x404c8000) and implement the exact
MT6781 clock sequence in-kernel. Current `boot_a` is usb32
(panfrost probes + EGL, no job execution), `work/Image-usb34.gz` +
usb34 DTB is the resume-without-soft-reset variant.

Addendum (same day): timestamp counter stays at 0 in every clock
configuration tried (all top_mfg mux parents, both mfgcfg banks,
PWR_OVERRIDE bits, cycle-count-start), yet `SHADER_READY` sets from
userspace after the SPM sequence. Jobs wedge with `AS_ACTIVE bit
stuck` + sched timeouts (JS_HEAD written, never advances). The
remaining unknown is the exact MT6781 mfgcfg gate bank/layout
(bank0 at +0x0 vs bank1 at +0x10 semantics) and/or mfgpll lock —
needs the vendor gate table. Infracfg TOPAXI protection bits
auto-release on domain power-on and are not the blocker.

Also discovered: the mainline `mt6781-xiaomi-fleur.dts` never
reached the kernel in earlier tests because **LK applies the stock
dtbo overlay onto the boot DTB and fails on missing symbols**
(`ufdt_overlay_do_fixups(): Couldn't find 'xiaomi_touch' symbol`,
visible in expdb LK logs). 36 placeholder symbol nodes were added
to the DTS for the overlay link, and a valid-empty dtbo
(stock header template, 0 entries) also works around it. With
those, LK jumps to the kernel; the remaining mainline-DTB death
is later (pre-pstore, still under bisect: timer/clocks/GIC/cpu
nodes have been largely exonerated by disable-tests). Stock dtbo
has been restored to `dtbo_a`; `boot_a` is usb31 (healthy).

## GPU update (2026-12-11, usb75): domains fixed, jobs still never dispatch

Breakthroughs this session (all verified on hardware):

- **Real shader-core SPM domains are ctl 0x310/0x314** (sta2nd bit4/5 at
  0x16c), not 0x308/0x30c. Sequential map ctl `0x300+4n` -> sta2 bit *n*
  holds for n=0..5: 300 async, 304 mfg, 308 mid0, 30c mid1, 310 core0
  (SHADER_READY bit0), 314 core1 (bit1). Core ack requires BOTH mids on.
  Fixed in `mt6781-pm-domains.h` (6 domains, chained DT nesting
  async->mfg->mid0->mid1->cores in `work/stock-musb9.dts`+) plus a new
  `MTK_SCPD_FLEUR_PWRSEQ` cap: single full-width ctl write
  (RST_B|ON|ON_2ND|SRAM set, ISO|CLK_DIS clear) then poll — the kernel's
  poll-before-release order never acks for domains 2-5. Result:
  `SHADER_READY 0->5` in-kernel at resume, panfrost probes clean.
- **MT6358 PMIC now probed**: added `mediatek,mt6781-pwrap` (mt6785 ops)
  to mtk-pmic-wrap, DTB pmic compatible `mediatek,mt6358`, removed pmic
  interrupt-parent/interrupts (walk-up), made pwrap reset optional,
  mt6397-core continues without IRQ domain (no mt6781 pinctrl driver),
  `regulator_ignore_unused` in cmdline override. VGPU=900mV and
  VSRAM_GPU=1.0V are both enabled (LK state) — voltage is NOT the issue.
- Soft reset at runtime resume **hangs GPU register reads** (verified
  twice, usb70/74) — keep the no-soft-reset resume path. Probe-time soft
  reset in gpu_init is fine.
- Jobs still never dispatch: JS_STATUS=ACTIVE, SHADER/TILER_PWRACTIVE=0,
  L2_PWRACTIVE=1, READY=5, affinity=5, no faults, TS counter=0 (TS may
  simply not tick when shaders inactive — unreliable probe). Ruled out:
  all top_mfg mux parents (job-probed), top_mfg_52m parents, mfgcfg
  bank0/bank1 gates (SET=disable semantics confirmed by hang), vendor
  gpufreq cg pokes to mfgcfg (+0x20 bits22-25, +0xb0 ANDs, +0xb4 bit4,
  +0x24 bit0, +0xf60 bit0 — applied, no effect), PWR_OVERRIDE0/1
  (incl. Amlogic 0x200fff and all-ones), infracfg TOPAXI protection
  (bits 0x224.10/0x254.11 auto-release on domain power-on), TOPRGU
  resets (SWSYSRST bit2 clear), infracfg resets (all zero), flush bits
  in JS_CONFIG (stall persists without them), soft reset at resume.
  Remaining suspect: the real `mfg_cfg_bg3d` gate is not mfgcfg bank0
  bit0 as mainline MT6785 assumes (vendor clk-mt6781-mfg table not yet
  extracted — .data pointer RE blocked by unknown link VA base;
  gpufreq cg function at stock 0x40603e70 pokes mfgcfg but that alone
  is insufficient, so the vendor clock driver's own enable writes
  elsewhere). Timeout-dump debug prints in panfrost_job_timedout.
- Current boot_a: **usb75** (usb69 config + richer timeout dump +
  PMIC/pwrap). DTB: `work/stock-musb11.dtb`. Boot hangs intermittently
  on first boot after flash (watchdog/manual restart recovers).

More GPU findings (same day, later):
- Cycle counter ticks at ~300MHz after CYCLE_COUNT_START — core clock
  IS on. TS register (0x98) stays 0 always (not a valid clock probe).
- AS probe at timeout (kernel FLUSH_PT): MMU responds (AS_ACTIVE
  pulses) — MMU command path works for non-walk commands.
- Issuing AS_COMMAND_UPDATE or CLEAN_CACHES from kernel at timeout
  **hangs the bus** (MMIO load never returns, watchdog reboot) —
  page-table walks / L2 flushes to DRAM hang. JM descriptor fetch
  (also a walk) presumably hangs the same way, explaining ACTIVE
  forever with PWRACTIVE=0. So the GPU→DRAM AXI path is broken
  despite clocks/voltages/protection appearing released.
- Infracfg TOPAXI protect bits 0x224.10/0x254.11 toggle with GPU
  domain on/off (auto-release ✓). STA1_1 (0x258) bits20,21 stay set
  and ignore CLR writes at MT6785 offsets (0x2a4/0x2ac) in steady
  state and pre-power-on — identity/offset for MT6781 unclear.
- Adding MT6785-style bp_cfg to the mfg domain (usb81, and usb86 with
  NULL-regmap guards + `mediatek,infracfg` DTB property) **bootloops
  to fastboot** both times — do not retry without first capturing the
  panic (pstore is empty; no log). bp macros remain in the header
  unused. Writing all-ones to infracfg SET 0x2a0 also hangs the
  device (asserts protection system-wide) — avoid blind protect pokes.
- Current tree = usb85 (safe dump-only AS probe FLUSH_PT in timeout
  handler; CLEAN/UPDATE tests removed). boot_a = usb75/85-equivalent
  healthy image. Next: capture usb81 panic via pstore mounting or
  netconsole to properly enable bp release, or find MT6781 protect
  CLR offsets via vendor scpsys disassembly.

## GPU update 2 (2026-12-11 late): EMI MPU was the blocker — fragment jobs WORK

Breakthroughs (vendor source `fleur-s-oss` fetched from GitHub):

- **EMI MPU**: LK leaves GPU domain(s) FORBIDDEN in DRAM region 31.
  Vendor kernel reapplies DTB `ap_apc` via SMC at late_initcall
  (`drivers/memory/mediatek/emimpu.c`). Ported minimal applicator
  `drivers/soc/mediatek/mtk-emimpu-fleur.c` (SMC 0xC200050B SET per
  domain group, lock bit) — after this, GPU AXI works and
  **fragment jobs complete** (spin test pixel=66,65,66 correct).
- **SRAM polarity was wrong**: vendor sequences (clk-mt6781-pg.c)
  clear SRAM_PDN bit8 to power SRAM *on* (non-inverted, ack bit12
  follows). Removed `MTK_SCPD_SRAM_PDN_INVERTED`; status regs are
  0x16c/0x170 for MFG domains (vendor PWR_STATUS/PWR_STATUS_2ND).
- **bp_cfg crash root-caused via SRAM panic log** (TWRP last_kmsg +
  fleur_ramconsole): NULL deref in scpsys_bus_protect_clear because
  legacy bp lookup finds no regmap (`bus_prot=NULL` array deref in
  get_regmap). Fixed with NULL guards in get_regmap/_sta_regmap +
  modern `access-controllers` DTB property + soc_data
  bus_prot_blocks (musb13 DTB). bp_cfg (MT6785 masks) now boots.
- Vendor clock facts (clk-mt6781.c): bg3d = mfgcfg bank0 bit0
  (setclr, same as mainline ✓); mfg_sel mux at topckgen+0x40
  shift16 (NOT mainline's 0x50 — framework writes wrong lane,
  harmless because LK already programs real lane to mfgpll);
  parents [clk26m, mfgpll_ck, mainpll_d3, mainpll_d5].
- **Remaining blocker: tiler (JS1) jobs stall/hang bus.** Fragment
  (JS0) works. Reproduces at framebuffer height >64px (128x64 OK,
  64x128 stalls/timeouts, 128x128 and weston-GL hang bus hard).
  Tiler act never asserts; JS1 ACTIVE forever. Ruled out post-emimpu:
  +0x20 divider bits, +0xb0 bank values, PWR_OVERRIDE0/1 (incl.
  Amlogic value), TILER_CONFIG clock-gate bit, L2_MMU_CONFIG
  (0=no-limit ✓, snoop-disparity bit), XAFFINITY (kernel writes it,
  JM consumes; vendor affinity=0-for-tiler-only also tried in
  usb95 — still stalls; affinity hack currently in tree, harmless).
  Next: kernel-side tiler descriptor/heap dump at timeout, or
  vendor kbase tiler submission differences (mali_kbase_jm_hw.c
  submit path already compared — same cfg/affinity pattern).
- Bootloop management: repeated hard hangs exhaust LK slot retries
  → fastboot fallback; reflashing the slot resets retries. Slot a =
  TWRP (twrp-fleur.img), slot b = usb95 (emimpu+bp+SRAM fixes,
  kernel #162). Tree currently = usb95 + XAFFINITY/affinity hacks.
  Ramoops cmdline params bootloop (even with zeroed zones) — do not
  re-add; SRAM fleur_rc console + TWRP last_kmsg capture panics.

## Next step

Either capture UART, or implement the RAM-console writer above. QEMU proves the
kernel image is healthy, so the remaining failure is board-specific.

## GPU FIXED + slot-b death + recovery (2026-12-12, session 2)

### GPU rendering works (usb119, slot a)

Two compounding bugs caused the JS1 stall in all kernels since usb92:

1. **bg3d clock gate**: mfgcfg gate regs live in the MFG power domain and
   reset on every genpd cycle, while the clk core counts bg3d enabled
   (probe-time `clk_prepare_enable` SET-write is lost when the domain is
   off). GPU core clock ends up gated (cycle counter frozen, STA=0) yet
   registers readable. Fix: re-assert mfgcfg SET bit0 (`writel(1, base+0x4)`)
   in the MT6781 runtime-resume branch of `panfrost_device.c`, after genpd
   power-on. (Direct STA address 0x13fbf000+0x0; SET at +0x4.)
2. **TOPAXI bus-protect masks/placement**: bp_cfg was on the wrong domain
   (`mfg`, ctl 0x304) with MT6785 masks. Vendor (`clk-mt6781-pg.c`
   `spm_mtcmos_ctrl_mfg1`) steps: SET on power-off in order
   `_1 bits27,28` → `TOPAXI bits21,22` → `TOPAXI bit25` → `_1 bit29`;
   CLR in reverse on power-on (mainline auto-reverses bp_cfg iteration).
   MFG1 = our `mfg_mid1` (ctl 0x30c, index 3) — bp_cfg moved there with
   exactly those masks (`mt6781-pm-domains.h`). Infracfg offsets shared:
   STA1 0x228, SET 0x2a0, CLR 0x2a4, STA1_1 0x258, SET_1 0x2a8, CLR_1 0x2ac.
3. Removed the timeout-path AS probe (`AS_COMMAND_FLUSH_PT` in
   `panfrost_job_timedout`): issuing AS commands at timeout with an
   active job wedges the bus. Also raised `JOB_TIMEOUT_MS` 500 → 4000
   (first resume after idle can exceed 500 ms in this tree; harmless).
4. Resume branch: power-on only (no soft reset, no mmu_reset) — all
   variants were tested; clock SET + bp masks were the real fixes.

Verified: spin tests (heavy-loop shader) correct pixel at 64x64, 64x128,
128x64, 128x128, 512x512; `weston-simple-egl` client runs 15 s clean
against pixman weston.

### Remaining blocker: GBM-platform wedge

`weston --renderer=gl` (headless → GBM platform), `eglinfo -p gbm`,
`glmark2-es2-drm` hard-wedge the whole SoC within ~1 s: kernel prints
(FLDBG instrumentation in usb121–126: dumb_create, prime_import,
shmem_mmap/any_fault, submit entry, ioctl-entry trace) show init cycles
of CREATE_BO/MMAP_BO/WAIT_BO/GEM_CLOSE completing normally, then total
lockup after a GEM_CLOSE burst (bo_cache destroy), before any SUBMIT
ioctl and before postclose. Surfaceless EGL and Wayland EGL work.
Suspect GBM dumb/prime BO lifecycle (dumb create, prime import,
cpu-map fault on imported BO with GEM-pinned pages). Next: capture
stack at wedge via in-kernel snapshotter thread (previous attempt
self-deadlocked on `kthread_stop` misuse — fixed to
`kthread_should_stop`, D-state only, usb130; not yet successful).

### Slot b died during lockdep experiments — recovery notes

- A `PROVE_LOCKING` lockdep kernel (usb131) bootlooped (too slow for
  LK's boot window). Repeated wedge deaths then exhausted LK slot
  retries for slot b: **every** slot-b boot (even byte-identical
  known-good usb119, hash-verified) failed before/without a kernel
  jump log in expdb, while slot a (TWRP) kept booting. This is the
  Dec-07 "slot b has an Android-boot problem" — it is retry/state
  exhaustion, not image corruption.
- **Rule (re-confirmed): test kernels on slot a, TWRP on slot b.**
  Reflashing a slot resets its retries in principle, but slot b stayed
  broken after reflashes; slot a worked immediately. Keep TWRP image
  (`~/Downloads/twrp-3.7.1_12-0-fleur.img`) flashable to slot b and
  bootable via `fastboot boot twrp-pstore.img` (complete 47 MB image
  in repo root; `twrp-fleur.img` 6.6 MB is TRUNCATED — do not use).
- Damage done while debugging (all since repaired): misc zeroed
  (bootctrl rebuilt by LK `set_active`), userdata (sdc59) formatted
  ext4 twice, root restored by copying intact sdc7 ("cust" fallback
  root) onto sdc59 from TWRP. sdc59's Dec-11/12 root (Mesa packages,
  spin binaries, ECM gadget script) was LOST. Kernel-side GPU fixes
  were never in userdata — they live in boot images (usb119 verified
  byte-identical on slot a).
- ECM networking: at-boot composite (FFS+ECM linked in gadget
  `setup()` while unbound) binds and enumerates on host, usb0 appears
  but stayed DOWN (fleur-usbnet.service inactive — never started;
  cause TBD), and adbd on the sdc7-copy root flakes out minutes later.
  Runtime rebind (`work/usb-ecm-setup.sh`) wedges the Dec-10 adbd.
  Manual bring-up works instantly and reliably:
  `ip link set usb0 up; ip addr add 10.42.0.2/24 dev usb0; ip route add default via 10.42.0.1`
  (host side: re-run `work/host-usbnet.sh` after every gadget
  re-enumeration — iface name is MAC-based and rules go stale).
  Mesa 26.3.1 reinstalled via pacman over ECM (fresh pacman.conf +
  mirrorlist: the sdc7-copy ones were corrupt/binary garbage;
  `pacman-key --init && --populate archlinuxarm` required).
- Host `/tmp/opencode/fleur-usb/` (mesa clone, vendor xos tree, build
  logs, spin binaries) was wiped by tmp cleaning — re-clone as needed
  (`git clone --depth 1 --filter=blob:none --sparse` mesa; vendor
  `fleur-s-oss` sparse clone). Spin sources rewritten parametrized
  (`-DWIDTH/-DHEIGHT`), cross-built with `aarch64-linux-gnu-gcc`
  against device-pulled headers/libs.

### Current state (2026-12-12)

- Slot a: usb119 (GPU fixes; FLDBG debug prints still in tree builds
  usb120+ — production kernel should drop those).
- Slot b: TWRP 3.7.1 (safe zone; do not overwrite).
- Root: sdc59 = copy of sdc7 snapshot + pacman -Syu + mesa 26.3.1.
- Network: ECM via gadget FFS+ECM composite at boot, manual/service
  bring-up TBD; adbd over USB transport (FFS) present.
- misc: zeroed (LK defaults; `set_active` works regardless).

## Next step

Either capture UART, or implement the RAM-console writer above. QEMU proves the
kernel image is healthy, so the remaining failure is board-specific.

### Addendum 2026-12-13 (idle-reboot bug hunt, usb135-179)

- GBM wedge narrowed further (usb135-141): `eglinfo -p gbm` actually
  initializes fully when GPU stays awake (strace-proven); plain runs
  often fail init because panfrost autosuspends at 50 ms mid-init.
  Wedge point moved to close(fd) -> `panfrost_postclose` ->
  `panfrost_perfcnt_close` -> `pm_runtime_get_sync` resume. Synchronous
  stage-logs in suspend/resume/genpd paths pinpointed: genpd power-on
  completes, then resume dies at the manual bg3d SET `writel`
  (mfgcfg+0x4) -- reads error-return 0, kernel writel+dsb stalls the
  fabric. Reordering resume (all GPU writes with bg3d still off,
  bg3d last, usb157) lets resume complete; submit then wedges at
  `job_read(JS_COMMAND_NEXT)` -- GPU accesses hang after a bg3d
  off->on toggle in the same suspend cycle. (Dec-12 warm spins never
  toggled bg3d: gate stayed on from probe.)
- **Idle self-reboot bug (usb141-173 kernels):** device left idle
  reboots via HW watchdog (31 s, `mtk-wdt`; expdb preloader log:
  `RAM_CONSOLE detect abnormal boot wdt_status:0x5`, `BOOT_REASON: 4`
  -- kernel freezes first, watchdog fires second). Bisect from
  usb179-era tree, one change at a time, idle-test = boot + 55 s
  in-shell idle watch (usb119 passes, all 141-178 fail):
  (1) stage helpers -> empty stubs (174) fail; (2) pm-domain
  skip-off removed (175) fail; (3) devfreq init restored (176)
  fail; (4) UFS caps/auto-hibern8 restored (177) fail;
  (5) folio_lock_wait printk removed (178) fail -- snapshotter was
  already off; (6) **manual bg3d SET writel at probe (clock-init)
  removed (179) PASS** -- 20.5 s -> 75.5 s continuous, then 100 s
  unconnected idle -> 181 s uptime. Root cause: at probe the mfgcfg
  block can be unreachable (domain HW state varies); the bare
  writel+dsb stalls the fabric -> freeze -> watchdog. The clk-core's
  own setclr enable write does not hang the same way (hence Dec-12
  probe was fine). **Do not re-add manual mfgcfg writes at probe.**
- Rootfs mitigations applied during hunt (keep): journald
  `Storage=volatile` + `SystemMaxUse=50M`
  (`/etc/systemd/journald.conf.d/10-limit.conf`; ~800 MB of corrupted
  archives pruned -- journal IO storms at boot were a contributing
  stall source); `fleur-noreadahead.service` sets
  `/sys/class/bdi/8:32/read_ahead_kb=0` (rootfs BDI is 8:32, default
  was 1024 KB -- async readahead IO stalls in folio_lock_wait were
  seen repeatedly on Mesa page-ins); experimental
  `fleur-netconsole.service` **removed** (never persisted: hard
  freezes kill writeback before flush; stage file logs only flushed
  in fsync era).
- Kernel tree state (usb179): snapshotter OFF, stage helpers empty
  stubs, any_fault FLDBG print removed, folio_lock_wait print
  removed, bg3d-probe writel removed, devfreq init present,
  pm-domain skip-off REMOVED (real off/on), UFS gating/hibern8 caps
  restored (usb154 edits reverted), PM enabled with 50 ms
  autosuspend, resume in Dec-12 form (bg3d writel -> power_on, no
  mmu_reset/jm, no soft reset), init_quirks plain write. expdb also
  shows `psci: no cpu_on method, not booting CPU1-7` -- device has
  always run single-core (CPU0 only) on mainline; harmless so far,
  note for performance expectations.
- `work/reboot-to-bootloader.sh` rewritten (v3, proven): TWRP/
  recovery detected via `adb devices` state -> direct
  `adb reboot bootloader` (TWRP adbd implements the service; Arch
  adbd ignores it); Arch path pushes the tiny dynamically-linked
  RESTART2 helper (70 KB, was 705 KB static -- keep
  `work/reboot-bootloader-static.bak` if ever needed), verifies size,
  runs it in a single adbd session, retries across boot-loop adbd
  windows. On-device helper path `/usr/local/bin/fleur-reboot-bootloader`
  gets truncated to 0 bytes by unclean reboots -- always re-push+sync.
- **Current state (2026-12-13): slot a = usb179** (idle-stable
  181 s+ unconnected; spin after 100 s idle still wedges at submit
  JS read -- cold-resume bug, see below), **slot b = TWRP** (safe
  zone, untouched). Stock backups in `~/Downloads` (`boot_a.bin`/
  `boot_b.bin`); BROM recovery via `~/mtkclient/mtk.py --skipwdt`
  works (printgpt proven; device entered BROM once after a dead
  battery scare -- battery gauge reads capacity -1 in TWRP but
  voltage 4.18 V / health Good; charge before any BROM flashing).
- Remaining GPU bug (cold submit): first submit after a long idle
  suspend wedges at `job_read(JS_COMMAND_NEXT)` in
  `panfrost_job_hw_submit` (stage-pinned, usb159/167). Warm submits
  (GPU already active) work: spin pixel `66,65,66,255` rc:0 and
  clean `eglinfo -p gbm` rc:0 both seen on usb161 (PM-disabled,
  gate off -- jobs silently dropped, black pixel) and correct-pixel
  spin on usb168 (PM disabled + bg3d writel at probe -- that writel
  is the idle poison above, do not restore it). Fix candidates when
  resumed: keep GPU unsuspended via autosuspend delay only while
  testing (not PM-disable), or soft-reset after bg3d enable in
  resume (Dec-12 note says soft reset at resume killed tiler --
  retest in current resume order). Any new kernel change must pass
  the 55 s idle gate before spin/eglinfo testing.

### Addendum 2026-12-13 (UFS completion stalls, usb192-195)

- Spin/weston wedges traced to **UFSHCI completion loss under mmap-fault
  storms** in mainline ufshcd-mtk (legacy queue): witness6 stacks show
  spin stuck in `folio_wait_bit_common` <- `filemap_fault` /
  `filemap_read_folio` <- `ext4_mpage_readpages` -> `submit_bio`
  (blk-mq delay-run busy loop, single-core CPU0 saturated, watchdog
  fires). Sequential reads (cat/dd) complete fast (TWRP stock kernel
  418 MB/s; mainline cat Vinyl ~435 MB/s warm) — loss is rate/burst
  dependent: strace pacing (slows fault rate) makes spin pass
  (pixel correct, twice on usb192); unpaced cold faults wedge <1 s.
  Readahead size (0/128/1024), nr_requests (8), hibern8 off, clk-gating
  off, RPM-autosuspend off, journal volatile, true battery power-cycle
  — none cure it. Stock-DTB domain clocks (usb194, top_mfg=74 on
  mfg/mid/core nodes) made paced spin wedge too — reverted.
- Standing state left: slot a = usb192 (stock DTB; idle-stable proven
  55 s and 180 s+, boots with ~40% probe-flake retries), slot b =
  TWRP. GPU workarounds that function today: warm pagecache
  (`cat /usr/lib/*.so*`) + strace-paced spin/simple-egl; weston
  pixman + simple-egl renders clean. `weston --renderer=gl` still
  wedges at first composite submit (JS1) even paced/warm.
- Rootfs now: journal volatile+capped (later reverted to persistent
  capped 50M during bisect — check `10-limit.conf` before relying),
  readahead-off service REMOVED (default 1024 restored), netconsole
  service removed. Battery gauge capacity reads -1 in TWRP (voltage
  4.18 V healthy); charge on wall power during long sessions.
- Ramoops/pstore attempts (usb193/193b/196): DT node @0x46000000
  probed OK but pstore empty after wedge (region scrubbed/overwritten
  by LK boot staging); @0x56000000 and @0x4d010000 (LK mblock-16
  pstore region) both bootloop (LK rejects/conflicts) -> fell back
  to fastboot. **Do not add reserved-memory DT nodes to
  stock-musb13.dts** (stock DTB only). Durable wedge capture remains
  witness6 fsynced stack dumps + netconsole live tails.
- UFS deep-dive status: completions flow normally at low rate
  (IRQ sampling during spin storm: +35-99 IRQs/100ms, DBR toggling,
  IE=0x71af5 enabled, IS=0 sampled — then freeze within ~1 s of
  storm start, tag outstanding). Interrupt aggregation reg = 0
  (ruled out). Stock-kernel dd reads 418 MB/s; mainline stalls are
  burst-rate dependent (strace pacing avoids). Standing kernel:
  usb192 (see addendum above).
- UFS deep-dive (usb192-199): spin freezes <1 s after launch on cold
  mmap-fault/read IOs (witness6 stacks: folio_wait in
  filemap_fault/filemap_read_folio/ext4_mpage_readpages->
  submit_bio->blk_mq). Live IRQ sampling (netconsole, /proc/interrupts
  + UFSHCI IS/IE/DBR @0x11270020/24/58): completions flow at
  ~35-99 IRQs/100ms during exec, doorbell bits toggle, IE=0x71af5
  enabled, INT_AGG_CONTROL=0 (aggregation ruled out), then freeze
  with a tag outstanding. Sequential cat/dd reads complete fast
  (435 MB/s mainline, 418 MB/s stock) — loss is rate/burst dependent
  (strace pacing avoids it: spin passes strace-paced on usb192,
  pixel correct, twice). Ruled out: readahead size (0/128/1024),
  nr_requests (4/8/64), hibern8 (quirk off), clk-gating (off),
  RPM-autosuspend (off), journal volatile/persistent, true battery
  power-cycle, domain DT clocks (usb194: paced spin wedged too).
  Remaining suspect: mainline ufshcd-mtk legacy (non-MCQ) completion
  handling wedging under fault-storm tag pressure (device stops
  completing; blk-mq delay-run loops saturate single CPU0 ->
  watchdog). Stock kernel unaffected. Proper fix needs ufshcd
  completion-path instrumentation (counters in EH/completion IRQ
  via netconsole) — parked.
- Standing state left 2026-12-13: slot a = usb199 (idle-stable,
  boots with ~40% probe-flake retries), slot b = TWRP untouched.
  GPU usable via warm-cache + strace pacing (spin pixel correct,
  simple-egl on pixman weston clean); weston --renderer=gl still
  wedges at first composite submit (JS1 after resume).
- Submit hang narrowed (usb206): with full warm cache spin reaches
  userspace compile completion (witness6f 2 ms dumps: userspace ->
  freeze within 2 ms of next kernel entry = first submit ioctl).
  Post-suspend userspace peeks prove JS/MMU blocks alive: JS reads
  return 0, JS_HEAD_NEXT writes land (0x1234 persisted),
  AS_TRANSTAB writes land, AS_COMMAND writes accepted (null job
  silently dropped, no fault). Relaxed job/mmu macros (usb197/199)
  and soft-reset-in-resume (usb189/204) and mmu_reset/jm (usb190)
  all still wedge at submit. Remaining suspects for job execution
  not starting: JS_CONFIG/JOB_CHAIN enablement, cycle-counter clock
  (JD_REQ_CYCLE_COUNT), or firmware power FSM state requiring
  explicit JS reset sequence at resume (jm_init equivalent).
  Standing kernel: usb206 (idle-stable; warm/paced spin and
  simple-egl work; weston-gl wedges at first composite submit).
- Cold-submit wedge refined (usb207): JOB_INT_MASK (0x13001008)
  reads 0 post-suspend (suspend masks it, RAWSTAT 0x20000 pending)
  while JS/MMU blocks accept peek read/writes post-suspend
  (JS_HEAD_NEXT write 0x1234 persists, AS_TRANSTAB/COMMAND writes
  land). usb207 restores jm_reset+jm_enable in resume (removed in
  usb198 bisect) -- spin still wedges, but warm-cache runs show
  spin reaching userspace compile (witness6f el0 samples) then
  freezing on next kernel entry; cold runs wedge earlier in
  folio_wait IO (UFS completion loss, rate-dependent -- strace
  pacing avoids and spin passes pixel-correct on usb192).
  Standing kernel: usb207 (idle-stable proven). Proper fixes
  pending: JS execution enablement after suspend (jm sequence at
  resume is necessary but not sufficient) + ufshcd completion loss
  under fault storms (mainline legacy queue; stock unaffected).
- UFS completion deep-dive (usb200-207): netconsole IRQ sampling
  during spin storms shows completions flowing (+35-99/100ms,
  IE=0x71af5 enabled, IS=0 between batches, DBR bits toggling,
  RSR=1, HCS=0x10f, agg reg=0) then freeze <1s after storm start
  with a tag outstanding. Cold metadata reads (getdents/iget in
  witness stacks) stall the same way; sequential data reads are
  fast (400 MB/s). Ruled out: hibern8, clk-gating, RPM-autosuspend,
  readahead size, nr_requests (clamped >=4), journal mode, battery
  power-cycle, domain DT clocks (usb194), soft-reset/mmu_reset/
  jm in resume, relaxed job/mmu accessors (usb197/199). Spin
  reaches submit only when IO is paced (strace) or fully warm;
  submit then wedges (JS1, first composite/vertex job) on every
  kernel incl. Dec-12-form resume (usb207 = 192 + jm_reset/enable
  in resume + tiler poll 20ms + UFSDBG counters). JOB_INT_MASK
  reads 0 post-suspend with RAWSTAT pending (0x20000) while
  suspended — jm_enable in resume (207) is necessary but spin
  still wedges (point masked by IO stalls in most runs).
  Standing: slot a = usb207 (idle-stable proven), slot b = TWRP.
  Next: in-kernel UFS completion instrumentation under netconsole
  (usb203 counters are in tree: UFSDBG2 every 100ms via delayed
  work — enable netconsole-from-boot service to capture storm
  timeline), then JS1 execution enablement.
- Spin-storm freeze refined (usb207 + netconsole UFSDBG2): completions
  flow healthy (calls==poll, compl=calls+6, zero=2, eh/lkrec/tout=0)
  until freeze <1s after spin launch faults; no puffs of EH/timeout
  prints, no softlockup dumps (detectors =y but watchdog threads
  starved => CPU0 hard-stuck in IRQ-off loop, likely level-IRQ
  livelock on IRQ321 with device holding a completion/error bit the
  handler cannot clear (IS sampled 0 pre-freeze, DBR tag outstanding).
  SysRq-trigger from userspace never runs (same starvation).
  Instrument next: in-handler IS/DBR snapshot print (direct registers
  at storm entry, ratelimited) via netconsole, or disable UFS IRQ
  (poll-only mode) as workaround test.
- Cmdline experiments invalid: MTK LK ignores boot-image cmdline
  (kernel /proc/cmdline is LK/preloader-generated: console, panic,
  clk_ignore_unused etc.; bootopt/systemd.unit/cpuidle.off from
  mkbootimg never reach the kernel). Earlier cpuidle.off "test"
  (usb170-cpidle) therefore never disabled cpuidle. Do not rely on
  mkbootimg --cmdline for anything on fleur.
- Standing state (2026-12-13 late): slot a = usb208 (UFSDBG2
  counters + ISR counters in-tree, folio print present, PM enabled
  50ms, devfreq present, skip-off-all domains, bg3d-probe writel
  absent, snapshotter off, stage helpers file-write (pan) / stub
  (pm)); slot b = TWRP. Rootfs: journal volatile+capped, sshd
  masked, netconsole service installed+enabled (unmasked; it was
  found masked by a dangling-symlink artifact — verify enabled=1
  after any TWRP rm). Idle-stable proven; boots flake ~40% at probe
  (UFS completion stall during boot IO burst -> watchdog -> retry
  succeeds). Spin wedges: cold faults (UFS stall) or first submit
  after resume (JS1); paced (strace) spin passes pixel-correct.
- JS1 submit hang refined (usb207-210): post-suspend peeks prove
  JS/MMU/JOB_INT blocks alive (reads sane, writes land:
  AS_TRANSTAB 0x1000 persisted, JS_HEAD_NEXT 0x1234 persisted,
  JOB_INT_MASK 0xffffffff -> 0x70007 readback). jm_reset+jm_enable
  in resume (usb207) is correct (MASK=0 suspended + RAWSTAT
  pending proves masking was real) but spin still wedges at first
  submit (witness6f: userspace compile completes, freeze on next
  kernel entry). Relaxed job/mmu accessors (usb197/199), soft
  reset (usb189), rstc toggle (usb208), mmu_reset (usb190) all
  tested -- none cure it. Remaining suspect: tiler execution
  activation (TILER_PWRACTIVE-class, cf. original Dec-11 JS1 stall
  fixed then by bg3d+TOPAXI; now bg3d retained via skip-off but
  tiler still dead post-suspend, PWRON poll passes). Standing
  kernel: usb210 (idle-stable; warm/strace-paced spin + simple-egl
  work; weston-gl wedges at composite submit).
- Session 2026-12-13 late (usb211-234): mmu_reset restored in resume
  (211); RTRACE dev_info tracing (212-214); UFSDBG2 periodic print
  removed + ISR threshold (213/218, ISR rarely fires - poll-driven);
  per-ioctl print flood removed (220); pan stage fsync implementation
  (221, durable trail survives watchdog - key diagnostic advance).
  Stage trails pinpointed resume freezes stepwise:
  (221) soft_reset at resume wedges with cores off ->
  (222) removed soft_reset+rstc toggle, freeze moved to
  GPU_SHADER_CONFIG write in init_quirks -> (223 deferred quirks)
  freeze at L2_PWRON write. All with bg3d SET FIRST.
  Dec-12 form restored (224: power_on->mmu_reset->jm->bg3d SET last,
  quirks upstream-first): resume completes, freeze in post-bg3d
  timestamp_read. bg3d=1 gates GPU TOP clock on MT6781 (reads stall;
  peek-verified JS+TOP stall, TOPAXI protects clear/absent).
  (227) no bg3d SET: 15/15 probe suspend/resume cycles pass, spin
  completes rc0 but pixel BLACK (tiler dead post-resume).
  (228) bg3d SET at resume end + CLR at suspend entry: cycles pass,
  spin wedges at hw_submit JS_COMMAND_NEXT read (bg3d=1).
  (230-232) full genpd cycles (Dec-12 regime): first GPU write after
  genpd-on stalls ~50% (SHADER_CONFIG / L2_PWRON varies) - worse.
  (233) pm_runtime_forbid for MT6781 (never suspend, Dec-12 probe
  state): spin still wedges before hwsubmit stage (submit ioctl
  path); (234, pan fsync off) same. Docs confirm Dec-12 spins never
  suspended (1h delay) - cold-resume JS hang is the unsolved core
  bug since Dec-12; usb119 comparison inconclusive (boot flakes).
  Standing at session end: slot a = usb119 (flashed for comparison,
  boots to adb), slot b = TWRP. Images kept: boot-usb{119,227,234}-avb.img.
  Next: bisect 234-tree vs usb119 submit path (quirks order, genpd
  regime, mmu_reset) with fsync stage trail in hw_submit-ioctl path;
  consider UFS poll-path livelock as submit wedge trigger.
- usb235 poll-only UFS test (skip IRQ + poll handles UIC/TM + 10ms
  work poll): hangs at boot (UIC waits before host registered /
  poller races probe) - abandoned, do not retry as-is; proper
  poll-only needs poller inside ufshcd_init after host alloc or
  IRQ-parked-after-probe design. Host USB also glitched during this
  test (user recovered phone to fastboot manually) - recovered by
  flashing 234 back to slot a.
- usb119 comparison invalid: wedges post-drirc with current Mesa
  26.3.1 rootfs (Dec-12 spins predated pacman -Syu/Mesa upgrade;
  newer Mesa expects newer panfrost ioctls e.g. JM_CTX).
- 234 status: boots idle-stable, GPU kept active (forbid suspend),
  weston pixman + weston-simple-egl runs clean 15 s (light GL jobs
  submit+complete OK); spin (heavy tiler+fragment) still wedges
  before hwsubmit stage; weston --renderer=gl (GBM) still wedges
  at init. Standing: slot a = usb234, slot b = TWRP.
  Next candidates: (a) stage-trace ioctl_submit BO-pinning path with
  fsync pan stage (re-enable) to catch spin wedge site;
  (b) GBM BO lifecycle (dumb/prime, GEM_CLOSE burst) per Dec-12;
  (c) vendor ufshcd diff for completion-loss (poll/IRQ hybrid).
- usb236 (234 + submit/mmumap stages + pan fsync ON): fails to boot
  repeatedly (probe-path fsync journal writes stall at boot IO
  burst - fsync in stage writes is unsafe at probe; 221-era fsync
  worked only with skip-once genpd regime). Abandoned; 234 restored
  to slot a via fastboot (user manually recovered fastboot twice -
  host USB also glitches on re-enumeration storms).
- 234 spin (cache off, storm2-warm): consistently START then wedge
  before hwsubmit stage (submit ioctl path); cache-on sampler run
  froze earlier during init BO creation (after wait_bo/shmem_mmap
  prints, sampler n=2 never arrived - hard CPU freeze, not D-state).
  weston pixman+simple-egl still clean on 234.
- Standing: slot a = usb234 (boots idle-stable, GPU active via
  forbid, simple GL works), slot b = TWRP.
  Next: sampler with kworker stacks (drm_sched thread) on cache-off
  spin to catch submit wedge site; vendor ufshcd diff for
  completion-loss; consider IRQ-mask-after-probe poll-only design.
- Sampler237 attempts (cache-off spin on 234, kworker stacks):
  environment flake rate very high (boot/warm deaths before spin
  launch in most attempts); one run froze during init BO phase
  (after wait_bo/shmem_mmap prints). No kworker stack captured yet.
- UFS probe dmesg (234): is=0x400 unexpected-bit prints during
  linkup (UIC link-startup class, cleared by ISR W1C - benign);
  dme-set attr 0x15d4 val 3 FAILED at probe (non-fatal, no retry
  for local attr) - power-mode change incomplete, candidate
  contributor to completion stalls; vendor (fleur-s-oss) UFS init
  sequence diff still the systematic next step. ISR does fire
  (~2000 calls by 7.6 s at boot) - poll/IRQ hybrid active.
- Standing: slot a = usb234 (boots, idle-ok, GPU active, simple-egl
  clean), slot b = TWRP.
- Vendor diff (fleur-s-oss sparse clone in work/vendor-fleur):
  attr 0x15d4 = PA_TXHSADAPTTYPE; mainline sets PA_NO_ADAPT(3)
  pre-FASTAUTO (fails at probe, benign - vendor sets INITIAL_ADAPT
  only for G4 final, else NO_ADAPT after gear select; mainline
  FASTAUTO-to-G1B-then-desired is the divergence, adapt-type
  failure itself likely harmless). Vendor final gear G3 (G4 opt).
  Doorbell writes identical (writel both trees). Completion math
  equivalent (vendor XOR doorbell^outstanding vs mainline
  ~doorbell clear). Vendor ufshcd.c has 116 MTK PATCHes (4.14 base)
  - full diff impractical; targeted deltas (agg, clk gating/XO,
  pmc notify) remain candidates. Mainline dmesg: clk-scaling not
  ready (disabled), legacy IP 0x10380000.
- Standing verified: slot a = usb234, uptime 552 s+, GPU active,
  idle-stable. Slot b = TWRP.
- SAMPLR237B (234, cache-off cold spin, kworker sampler): freeze
  inside create_bo for 128MB BO (flags=3) right after enter print
  (974.688579), during Mesa init - allocation/reclaim writeback
  path suspected (dirty stage pagecache + UFS write stall).
  Pattern across all Dec-13 wedges: hard CPU freeze triggered by
  UFS WRITE bursts (journal/fsync/writeback) - reads mostly fine.
  Vendor diff ruled out: doorbell writel identical, DL timeouts
  identical (8191/65535/32767), aggregation identical, gear
  already G3 (UFS2.2 device), adapt-type failure benign.
  Remaining UFS suspects: mainline FASTAUTO pre-trip in
  pre_pwr_change (vendor single-transition), clk-gating/XO
  differences, MTK PATCHes in vendor completion/EH paths.
- Standing: slot a = usb234 (boots idle-stable, simple-egl clean),
  slot b = TWRP. Vendor tree at work/vendor-fleur (fleur-s-oss).
- usb236/237 boot failure: neither boots (0/~10 attempts) while
  usb234 boots instantly (4/4 same-day flashes). 236 = 234 + submit/
  mmumap stage writes + pan fsync ON; 237 = fsync only for submit
  stages (separate file), pan buffered. Code inspection shows no
  submit-stage call executes at boot (callers: ioctl_submit,
  hw_submit, mmu_map, postclose only) and pan stage code is
  byte-equivalent to 234. Suspect layout/timing-sensitive UFS
  probe race (boot success is marginal on this device; +stage
  code shifts timing). Repackage md5 identical - not a packaging
  fluke. Host USB also glitched repeatedly during these episodes
  (user recovered to fastboot manually 3x); LK bootloop attempts
  don't enumerate USB, confounding adb waits.
- DECISION: stop kernel iteration for this session. Standing:
  slot a = usb234 (boots first-try, idle-stable, GPU active,
  weston pixman + simple-egl clean 15 s; spin heavy job and
  weston-gl GBM still wedge), slot b = TWRP. Tree = usb237 state
  (DO NOT FLASH usb236/237 images; boot-usb234-avb.img is standing).
  Next session: UFS write-path root cause (vendor MTK PATCH diff
  in completion/EH, FASTAUTO pre-trip removal test on 234 base
  WITHOUT stage-code additions), then submit-path wedge.
- usb239 poll-only (IRQ parked post-probe IE=0 + 10ms work poller
  incl UIC/TM handling in ufshcd_poll): boots reliably, load phase
  survives cold (2/2 reached START vs frequent pre-START deaths on
  234) - IRQ livelock was the load-phase killer. Submit wedge
  persists (GPU-side, UREGS clean at freeze). usb244-diag prints
  (set_label/jm_ctx_create): freeze consistently right after
  BO#7 (20K) shmem_mmap exit-ok, before submit-handler print -
  in Mesa upload/submit gap or dispatch; stkcmp (C sampler, 5ms)
  shows spin in folio_wait (load) at freeze-adjacent samples with
  poller/sampler also frozen (CPU hard-stuck, watchdog reboot).
- usb238 FASTAUTO pre-trip removal: fails boot (required on MTK
  host) - reverted. Tree currently = 239 + 244 diag prints.
  Standing image remains boot-usb234-avb.img in slot a (boots
  first-try every flash), slot b = TWRP. DO NOT flash 236/237/238.
- Battery driver done (usb246/247): mt6359_gauge adapted for MT6358
  (chip variant: CAR 0xd14/0xd16 vendor reconstruction >>11/<<5
  signed20, IAVG 0xd30/0x32, UNIT_FGCAR 108507, UNIT_FGCURRENT 381470,
  UNIT_FG_IAVG 190735, CUR 0xd8a), MFD cell in mt6358_devs, DT gauge
  node (io-channels vbat=13/ntc=2) + simple-battery (vendor T0 OCV
  table DESCENDING - ascending returns 1%), CONFIG_MT6359_GAUGE=y.
  Verified on device: capacity anchored from LK atag OCV, temp OK,
  charge_counter sane, voltage_now via raw IMP masked math.
  Known limits: capacity drifts until rest-reanchor (no plug-event
  reanchor yet); charger is PMIC-HW autonomous (no kernel enable
  needed - voltage rose 3.83->4.31V across sessions; CHR_CON0=0x62
  USB-detected; wall charger recommended over host USB for net charge).
  DA-mode FG programming blocked: mtkclient DA pwrap SWINF_2 broken
  (INIT_DONE never set, reads return 7/0) despite local patches.
  Stock-ROM flash recalibrated LK FG (boots normal again since).
- Standing: slot a = usb247 (poll-only UFS + gauge + diag prints),
  slot b = TWRP. Rootfs rebuilt from scratch (Arch ARM tarball +
  /opt/fleur-adb from host stage dirs + ECM patch in gadget setup,
  journald volatile, sshd masked), mesa 26.3.1 + weston installed.
- Battery driver complete (usb246/247/249): MT6358 adaptation of
  mt6359_gauge (vendor CAR reconstruction >>11/<<5 signed20, IAVG
  0xd30, LSBs 381470/190735/108507, DT gauge node + simple-battery
  vendor T0 OCV table DESCENDING, MFD cell, =y builtin). Verified:
  capacity anchored from LK atag OCV, temp/current/counter sane.
- FG poison root cause + fix (usb249): mainline mt6359-auxadc
  probe pulses HK_TOP_RST (mt6359_auxadc_reset) wiping FG CAR/CARTH
  every Arch boot -> LK SOC=0 loop next boot. Fix: .no_reset=true
  for MT6358 + gauge probe sets RSTB_STATUS=1 (FGADC_RST_CON0 bit0)
  after FG_ON. Reboot cycle proven (249 boots back-to-back, cap 77-78%).
- Charger: PMIC HW autonomous (voltage rose 3.83->4.31V across
  sessions; CHR_CON0=0x62 USB-detected). No kernel enable needed;
  host-USB sessions net-discharge (load>500mA) - use wall charger.
  voltage_now scaling for MT6358 IMP still off (reads ~4.9V) - use
  capacity% + TWRP BMS voltage for monitoring; daily timer installed
  (~/check-battery.sh + systemd user timer, warn <3.55V).
- netconsole service gets masked by pacman preset-all hooks -
  add /usr/lib/systemd/system-preset/99-fleur.preset enable line.
- Standing: slot a = usb249 (poll-only UFS + gauge + no_reset),
  slot b = TWRP. Rootfs rebuilt from scratch (Arch ARM tarball,
  /opt/fleur-adb from host stage dirs, mesa 26.3.1 + weston).

## Dec-15 addendum (usb251-271): submit wedge ROOT-CAUSED + fixed; black pixel remains

### Submit wedge (SOLVED)
- usb251/252 fsync submit-trail (fleur_stage_submit in panfrost
  submit/hw_submit/mmu/shmem paths, boot-safe: runtime-only):
  freeze inside panfrost_gpu_get_latest_flush_id (gpu_read
  GPU_LATEST_FLUSH_ID 0x13000038) between pre/post-flushid stages.
- usb253: skip that read on MT6781 -> submit advances to
  hw_submit, wedges on job_read_relaxed(JS_COMMAND_NEXT) in the
  HW_SUBMIT dev_info args (and WARN_ON read).
- usb254: drop both diagnostic cmdnext reads -> wedges in
  panfrost_mmu_as_get -> mmu_enable -> AS_STATUS poll (readl).
  All GPU-block reads stall in steady state.
- usb255: ROOT CAUSE: manual bg3d SET writel at MT6781 resume
  end (panfrost_device.c, added usb221 era) gates GPU TOP clock
  on MT6781 (sta=1: APB reads/writes stall fabric; sta=0: clock
  on; gate resets on domain power cycle while clk core counts
  mfg_bg3d enabled). MT6781 has no GPU_PM_RT so clk core never
  re-SETs; the manual writel was the only SET writer. Changed
  SET(+0x4) -> CLR(+0x8). Spin then completes rc:0 (both JS jobs
  enqueued), repeatedly. usb256 restored flush-id read (safe
  with sta=0; skip was not the black-pixel cause).
- usb257 (SET sta=1 after GO, CLR at done): wedges at job2 JS
  writes with sta=1. Reverted. usb258 (remove pm_runtime_forbid):
  wedges pre-START in Mesa init (suspended-GPU reg read trap).
  NOTE: 258's forbid removal REMAINS in tree (259-271 all run
  autosuspend regime; spins complete via per-submit resume).

### Black pixel (pixel=0,0,0,255, spin rc:0) - narrowed, NOT solved
- usb259-262 BO/FBD dumps: all 4 jobs (MallocVertex type11 JS1,
  Fragment type9 JS0-main, Fullscreen type12, Fragment blit)
  complete (irq, exception_status=1 = COMPLETE per pandecode).
  Descriptors sane: fragment bounds MaxX=3/MaxY=7 tiles, FBD
  Width=64/Height=128, color BO = bo2 (0xa008000, 20KB) via FBD
  RT Buffer, Tiler ctx shared vertex/fragment.
- bo2 (color) all-zero after every job. Vertex input floats
  (bo3) intact pre/post. Heap header updated by tiler at vertex
  done (q2/q3 -> bo5 slab ptrs 0x2010400/0x21ffd80): tiler ran.
- usb266: SHADER_READY=5, TILER_READY=1 at submit; explicit
  power_on no-op. NOT core power.
- usb267: affinity shader_present=5 correct; req JS0=1 JS1=0.
- usb268/269: dc civac all BO pages pre-GO: NO effect. NOT
  CPU->GPU coherency (or ACE works).
- usb270/271 bin-region dumps: diag code itself wedges spin in
  init (printk-heavy dumps in job path bad; 264 also wedged).
  Bins content still UNKNOWN.
- Prime remaining suspects: (a) vertex shader output wrong ->
  bins degenerate (tiler header updated but prims empty);
  (b) fragment shader not executing; (c) Mesa 26.3.1 vs this
  kernel feature mismatch (Dec-12 usb119+old Mesa rendered
  pixel-correct; usb119+Mesa26 = init-incompatible).
- Next steps: build older Mesa (24.x) panfrost-only for rootfs
  -> spin on 256 kernel (decisive mesa-vs-kernel split); and/or
  bins dump via fsync stage file (not printk); weston headless
  screenshot as alt pixel oracle.

### Standing state
- Slot a = usb256 (bg3d CLR + flushid read restored + cmdnext
  diagnostic reads removed + autosuspend allowed + poll-only
  UFS + gauge/no_reset). Boots, idle gate, spin rc0 black.
  Slot b = TWRP untouched. Battery 100% (charged in TWRP).
- Tree contains diag code (BODUMP/IOVADUMP/CORESTAT/civac-cap
  from 259-271, fleur_bg3d_set helper, read_iova) - clean up
  before production. Mesa sparse clone at work/mesa-src
  (pan_jc/genxml v9 layouts decoded there).
- DO NOT flash: 257 (sta-set-after-GO wedge), 258 (init wedge),
  264/268/270/271 (diag wedges). 255/256/259/262/263/265/266/
  267/269 spin rc0 (black).

## Dec-15 (late) addendum: GPU RENDERING PROVEN; spin black = spin artifact

- usb272 restored pm_runtime_forbid (258 unforbid caused
  autosuspend-init wedges). usb273 stripped printk BO dumps
  from job path (printk floods in hw_submit/done wedge/hang
  spin - 264/268/270/271/272 lesson); bins via fsync stage.
- Bins ARE written by tiler (heap-header alloc ptrs, bin
  headers at bo5+0x1ffd80) - fragment-side data exists.
- Mesa A/B: built Mesa 24.3.4 panfrost aarch64 cross on host
  (work/mesa24-src, work/mesa24-install, /opt/mesa24 on
  device). Spin STILL black on Mesa24 (renderer string
  verified). usb119 kernel A/B impossible (mesa24 eglInitialize
  fails on usb119; mesa26 wedges init on usb119).
- NEW ORACLE work/minigl.c (clear red -> 255,0,0; triangle
  center 129,129,64 + corner 34,34,64 = exact varyings) on
  kernel usb274 with BOTH mesa24 and mesa26: CORRECT.
  Weston headless --renderer=gl (renderD128) + simple-egl
  client: runs clean 12s (timeout kill rc124, no errors).
  => GPU pipeline (vertex/tiler/fragment/readback) WORKS.
  Spin black pixel is spin-specific (1x1-FBD blit readback
  job in its submit stream); retire spin as pixel oracle.
- Cycle counter ticks 301MHz (peek-proven). Devfreq inactive
  (no devfreq device). CIVAC/power_on/affinity all innocent.
- Standing: slot a = usb274 (boots, idle, minigl correct,
  weston-gl ok), slot b = TWRP. Tree still has diag helpers
  (unused BODUMP/IOVADUMP fns, read_iova, stage trails) -
  strip before production. /opt/mesa24 + minigl/minigl26 in
  /usr/local/bin are test artifacts on device.
- NEXT: display bring-up (simple-framebuffer -> DSI/NT35695
  panel -> Plasma Mobile). Network off unless pacman.

## Dec-15 (late-2) addendum: fb0/simpledrm + I2C alive; DSI panel next

### Simple-framebuffer (usb275-281)
- LK leaves scanout FB ("videolfb") at 0x7e605000 (25MB,
  in UNRESERVED RAM) and kernel FB pool mblock-18 at
  0x7c010000 (32MB, LK-reserved). Panel = NT35695 FHD CMD
  Truly (atag lcmname nt35695_fhd_dsi_cmd_truly_rt5081_drv;
  glass 1080x2400 per touch coords, vendor FRAME_HEIGHT=1920
  in source - resolve at DSI bring-up).
- Adding reserved-memory children BOOTLOOPS LK (275/277).
  LK runtime mblock-18 already reserves 0x7c010000.
- simpledrm probe failed -12: arm64 ioremap/memremap refuse
  RAM ranges. Fix (usb278-280, simpledrm.c): fallback chain
  ioremap_wc -> ioremap -> memremap(MEMREMAP_WB) + vaddr map.
  fb0 1080x2400 (/dev/fb0, DRM card1) works on 0x7c010000.
- fb0 writes don't appear: CMD panel holds LK logo in GRAM
  (no continuous scanout of RAM). Real DSI driver required.

### I2C + clocks (usb282-285) - all adapters alive now
- i2c-mt65xx: added "mediatek,i2c" -> mt8183_compat.
- Main clock via imp_iic_wrap: wrote clk-mt6781-imp_iic_wrap.c
  (clone mt8186, parent infra_imp_iic) + added infra_imp_iic
  gate (INFRA1 bit29, new ID 107) to clk-mt6785-infra.c.
- DMA clock: stock cell 43 -> 40 (CLK_INFRA_AP_DMA).
- ROOT: infracfg_ao provider never matched (stock compatible
  lacks "mediatek,mt6785-infracfg") - added to DTB. Enabling
  it did NOT break UFS/USB/GPU. /dev/i2c-0..8 all live.
- MT6370 found at i2c5 addr 0x34 (5-0034). Needs: DT node
  under i2c5 (compatible mediatek,mt6370, reg 0x34, IRQ
  GPIO4 via pio) + regulators{dsvpos,dsvneg} children +
  CONFIG_REGULATOR_MT6370=y (set in .config usb282+).

### Remaining for display (next arc)
- pinctrl-mt6781 port: mainline pinctrl-mt6785 lacks mt6781
  compatible; stock pio node uses reg_bases phandles (no reg)
  - port pin tables from vendor drivers/pinctrl/pinctrl-mt6781.c
  + DT reg adaptation. Blocks MT6370 IRQ + panel reset GPIO99.
- mtk_dsi: add "mediatek,mt6781-dsi" -> mt6785 data.
- mtk_drm: add MT6781 comp data (mt8183-like + DSC) + DT
  compatibles harmonization for disp comps.
- Panel driver panel-novatek-nt35695 (Truly): init table from
  vendor lcm nt35695_fhd_dsi_cmd_truly_rt5081.c (checked out
  in work/vendor-fleur), bias via MT6370 dsv_pos/dsv_neg 5.4V,
  reset GPIO99, backlight via disp_pwm.
- Standing: slot a = usb285 (GPU+fb0+i2c proven, boots),
  slot b = TWRP. Tree: work/stock-musb13.dts now has
  simplefb node + i2c clk fixes + infra compatible;
  stock-musb13-sfb.dtb = 280/285 DTB; .bak-274 = pristine.
  DO NOT flash 275/277 (LK bootloop), 281 (fb in unreserved
  RAM - corruption risk), 282/284 (i2c dead, superseded).

## Dec-15 (late-3) addendum: reboot-to-bootloader script FIXED (usb300)

- Root cause chain: mainline PSCI reboot notifier (prio 129)
  resets before reason writers run; LK only honours fastboot
  on WATCHDOG reset with bits set (vendor mtk_wdt flow), not
  on PSCI warm reset. Fixes in tree: rtc-mt6397 reboot-mode
  (RTC_PDN1 bit13, DT mode-bootloader=0x2000, IRQ made
  optional in probe - DT interrupts prop on rtc node broke
  irq lookup -> deferred -> no notifier), mtk_wdt notifier
  (NONRST_REG2 bit2 + LENGTH=0x808 + SWRST loop, prio 190
  below rtc 200, above psci 129), reboot-mode.c prio 200.
- work/reboot-to-bootloader.sh Arch path: RESTART2 helper
  pushed to /run (tmpfs, RO-proof), 60s fastboot wait.
  VERIFIED on usb300: attempt 1 -> fastboot. No more combos.
- SysRq 'b' in script was WRONG (only reached fastboot via
  UFS-crash fallback); reverted to helper method.
- UFS poll-only write reliability remains the top stability
  risk (emergency_ro episodes, boot failures under load);
  e2fsck -n on sdc59 = CLEAN (no disk damage). Mind write
  bursts; boots recover via journal replay.
- Standing: slot a = usb300 (boots, rw, GPU/fb0/i2c-adapters
  alive, bitbang buses work, HW i2c controllers still NACK
  everything - unresolved), slot b = TWRP.
- I2C status: HW controllers dead (no SCL toggling despite
  clocks/pins/programming verified); bitbang adapters on all
  buses work (real ACKs: bb0 0x38/0x68, bb1 0x2c/0x38, bb2
  0x50, bb4 0x51, bb5 0x66/0x6a, bb8 0x4e; bb7 pins200/201
  stuck-low). MT6370 NOT found at 0x34 on any bus (may be
  held in reset or different addr/bus; DSV rails likely
  already on from LK - panel may not need its driver).
- NEXT: DSI panel bring-up (mtk_dsi mt6781 match done in
  296-tree? NO - 296 kernel was never flashed successfully
  as standing; 300 tree INCLUDES 296 DRM patches + 297/298/
  300 reboot fixes. DRM comps matched but clocks deferred
  on missing MM provider registration order - check dmesg
  mediatek-drm on 300). Then NT35695 panel driver.

## Dec-15 (late-4) addendum: DRM bound, DSI link dead on first write

### Reboot-to-bootloader script FIXED (usb300, verified)
- Kernel: rtc-mt6397 reboot-mode (PDN1 bit13; IRQ made
  optional - bogus DT interrupts prop on rtc subnode broke
  platform_get_irq -> probe deferred forever), mtk_wdt
  notifier (NONRST_REG2 bit2), both prio 200/190 > PSCI 129,
  DT mode-bootloader=<0x2000> on mt6358_rtc. Script Arch
  path: RESTART2 helper via /run (tmpfs, RO-proof).
  Verified fastboot entry attempt 1. NO more combos needed.
- SysRq 'b' script variant was WRONG (only reached fastboot
  via UFS-crash fallback); do not use.

### Display bring-up progress (usb296-315 kernels, sfb DTB)
- mtk_drm comps for MT6781 added (ovl/ovl2l mt6785 data,
  rdma mt6785, color mt8173, ccorr mt8183, aal generic,
  gamma mt8183, dither generic, dsi mt6785, mutex mt6785,
  phy mt8183, mmsys mt6785 clone incl. routing).
- DT: disp clock cells vendor->mainline IDs, phandles
  0x2f(mmsys_config)->0x113(dispsys_config provider),
  #clock-cells on dispsys_config (provider unreachable
  without it), ovl0_2l compatible rollover.
- SMI: mtk-smi larb/common matched to stock generics
  (mediatek,smi_larb->mt6785 data, mediatek,smi_common->
  gen2); disp larbs need mediatek,smi phandle + apb/smi
  clock names (DT: clocks duplicated entries pointing at
  MM SMI clocks 0x1/0x2/0x0 on dispsys provider).
- Panel driver panel-novatek-nt35695.c written from vendor
  Truly LCM init table (526 cmds), reset GPIO99, vci=166/
  vddi=8 GPIOs, bias regs optional (MT6370 absent).
  Bound to panel1 (LK overlay node, compatible matches
  via "dsi_panel_k7s_38_0c_0a_video" fallback entry).
- mediatek-drm BOUND, card2-DSI-1 connected 1080x1920.
- BLOCKER: first DCS write times out (-110 "VM command
  0x15 not sent"); lane swap per vendor params applied
  in phy-mtk-mipi-dsi-mt8183.c power_on (SEL0-3 regs +
  D0 CKMODE) + vendor MT6781 PLL seq (PRESERVED=0,
  PLL_CON4=0x00FF12E0, LANE_CON 0x3FFF0180/80,
  VOLTAGE_SEL=0x444423EA, SW_CTRL_CON4 bit8) gated on
  mt6781-mipi-tx compatible. Still dead. Screen goes
  black after reset pulse (panel logic powered, logo
  cleared) but no DCS ACK ever.
- printk in panel prepare HANGS boot (313/314 looped);
  use fleur_stage_submit (fsync) for debug prints only.
  Stage writes from prepare not seen yet (initramfs loss
  at boot fbcon time; later modesets via drmmode tool hang
  in flip wait before/without prepare stage lines).
- MT6370 (DSV bias PMIC) NOT FOUND on any I2C bus at 0x34
  (bitbang scan all buses; HW i2c controllers never toggle
  SCL despite clocks/pins/programming verified - root
  cause open; bitbang adapters work and are the current
  I2C path). Bias rails may already be on from LK.
- Standing: slot a = usb315 (boots; DRM bound; panel bound;
  DSI link dead; fb0 simpledrm + GPU fine), slot b = TWRP.
  sfb DTB in work/stock-musb13-sfb.dtb (current DTS =
  bak-274 + simplefb + infra-compat + i2c clk fixes +
  pinctrl reg lists + bitbang buses + MT6370 node moved
  under i2c-gpio-5 + panel1 node + disp clock remaps).

## Dec-15 (late-5) addendum: DRM bound; DSI first-write timeout

- usb300: reboot-to-bootloader FIXED (rtc PDN1 bit13 +
  WDT NONRST bit2 + watchdog-bite via notifier SWRST loop;
  script via /run helper, attempt-1 success). No combos.
- usb301-310: DRM comps bound after fixes: disp clock
  phandles 0x2f(mmsys_config)->0x113(dispsys_config),
  #clock-cells on dispsys_config, SMI matches (mediatek,
  smi_larb->mt6785 data, smi_common->gen2) + larb clocks
  (MM SMI clocks on dispsys provider) + mediatek,smi link.
  mediatek-drm BOUND, card2-DSI-1 connected 1080x1920.
  Mutex match added (mt6781-disp-mutex -> mt6785 data);
  without it mtk_crtc_create NULL-derefs.
- Panel driver panel-novatek-nt35695 bound to panel1
  (LK overlay node; driver matches novatek,nt35695 and
  the overlay's dsi_panel_k7s_38_0c_0a_video string).
  Init table from vendor Truly LCM (526 cmds). Lane swap
  per vendor params implemented in phy-mtk-mipi-dsi-mt8183
  power_on_signal (SEL0-3 + D0 CKMODE) gated on
  mt6781-mipi-tx; vendor MT6781 PLL seq also ported
  (PRESERVED=0, PLL_CON4=0x00FF12E0, LANE_CON vendor
  values, VOLTAGE_SEL=0x444423EA, SW_CTRL_CON4 bit8).
- BLOCKER: first DCS write times out. vm_cmd_writes=true
  (mt6785 data): VM path "VM command 0x15 not sent -110".
  vm_cmd_writes=false (usb316 clone data): switch-to-cmd
  path fails -62 (ETIME). MODE_CTRL reads back 0 (cmd
  mode) now. Screen black after reset pulse (panel logic
  powered, logo cleared) but DCS never ACKs.
- printk in panel prepare hangs boot (313/314 looped) -
  use fleur_stage_submit only. DCS read in prepare also
  loops boot (313). Keep prepare free of reads/printk.
- HW I2C controllers still never toggle SCL (root cause
  open; bitbang buses work). MT6370 not found on any bus
  at 0x34 (bitbang scan); DSV bias rails status unknown
  (may persist from LK).
- Standing: slot a = usb316 (boots slow/flaky UFS, DRM
  bound, panel bound, DSI link dead, screen black on
  Arch boot), slot b = TWRP. sfb DTB = current work DTS
  (simplefb + infra compat + i2c fixes + pinctrl regs +
  bitbang buses + disp clock remaps + panel1 node).
- NEXT: dump DSI host regs (CON/INTSTA/CMDQ) at write
  timeout via stage prints in mtk_dsi error path; try
  hs_rate lower; try no-swap A/B; verify panel rails
  (MT6370 hunt via reset pulse + bitbang at 0x34/0x36).

## Dec-15 (late-6) addendum: DSI switch-to-cmd poll timeout

- usb317/318: mediatek-drm BOUND (card2-DSI-1 1080x1920).
  Panel prepare fails: vm_cmd_writes=true path -> VM cmd
  timeout -110 (engine not in video yet at prepare).
  vm_cmd_writes=false (usb316+): switch_to_cmd_mode poll
  (FRAME_DRAIN|BUSY clear, 33ms) times out -ETIME/-62;
  INTSTA stuck at 0x790 (LK-leftover sticky drain bits).
  Pre-clearing FRAME_DRAIN before poll (usb318) did NOT
  fix (bits or BUSY reassert / engine mid-frame state).
- Stage prints from DSI prepare paths not landing in
  /root/fleur-stage-submit.log (initramfs timing at boot;
  post-boot drmmode trigger hangs in commit before reaching
  switch prints). dmesg is the reliable channel on device.
- Standing: slot a = usb318 (boots, DRM+panel bound,
  DSI link dead, screen black after reset pulse), b=TWRP.
  Script works (usb300+ kernels). ALL fastboot/adb ops
  must use hard timeouts (user directive after hangs).
- NEXT (fresh session): dump DSI regs (CON/MODE/INTSTA/
  CMDQ) around switch via stage prints triggered post-boot
  (drmmode), compare vendor ddp_dsi switch sequence
  (mt6785/dispsys/ddp_dsi.c DSI_set_cmd_mode / stop), try
  vendor-style INTSTA clear (write 0xffffffff) + BUSY-only
  poll (vendor polls bit31 only), try hs_rate 200MHz.

## Dec-16 addendum: clocks fixed properly; panel init completes except 0x3b

- ROOT CAUSE (clocks): clk-mt6785-mm/top drivers DO NOT match MT6781
  silicon. Ported vendor-accurate clk-mt6781-mm.c (MM0 @0x14000000
  +0x100/104/108, MM1 +0x1a0/1a4/1a8, SMI gates DUMMY) + header
  mediatek,mt6781-clk.h (vendor IDs), mtk-mmsys mt6781 data ->
  clk-mt6781-mm. DT disp/smi/dsi cells reverted to vendor IDs
  (ovl0=2, rdma=3, ovl2l=4, wdma=5, rsz=7, aal=8, ccorr=9, color=10,
  gamma=13, postmask=14, dither=16, smi_common=17, dsi0 eng=19,
  digital=24, mutex=0, dsc=12). clk-mt6785-top top_mm patched to
  real MT6781 disp_sel mux (CK_CFG_10 0xe0 bits16-19, upd1 bit11,
  vendor parents; index8=clk26m placeholder - NEVER select mmpll
  via framework: enabling mmpll chain hangs/panics boot (332b),
  cause unknown; mmpll HW is already ON from LK anyway).
  In mtk_dsi_poweron disp_sel is poked to clk26m (sel=0) - safe.
- FRAMEWORK mmpll enable = boot hang/loop (332b/c). Avoid.
  Manual/userspace mmpll pokes also wedged device once (peek).
- DSI LINK: lane-swap + vendor PLL seq in phy-mtk-mipi-dsi-mt8183
  DISABLED (usb346) - they broke cmdq fetch for word1. With them
  off (mainline lane_con/PLL): LP and HS long packets of tx_len<=4
  COMPLETE; tx_len>=5 STALL (engine BUSY stuck, CMDQ_STATE=8,
  WORD_COUNTER stops ~35us in; no CMD_DONE, no error bits).
  Only ONE init entry is tx_len>4: i=6 cmd 0x3b len5 (tx_len=6).
  Everything else <=3. Ruled out for len5 stall: clocks (26M and
  560M both stall), TIMECON LK vs computed, full-word vs RMW vs
  byte writes, write order, stop+delay, BTA bit, config 0x23,
  shadow FORCE_COMMIT, CMDQ_SIZE_SEL, extra MM gates
  (APB_BUS/DISP_26M), FIFO-pop read theory, HS vs LP.
- VM-cmd path: during prepare frames don't run (no RDMA) -> no
  VFP injection (~600ms timeout). With BIST pattern (340/341)
  VFP_STR bit sets (timing runs) but VM_DONE still never arrives.
  Fallback to cmdq implemented (fleur_vm_broken) so boots complete.
- usb357: push_table DEFERS tx_len>4 writes (records cmd) and
  continues; prepare now COMPLETES. Enable retries deferred cmd
  (VM and cmdq both still fail -62/-110). Screen BLACK after
  boot (vblank timeouts; video frames not running despite enable).
  Panel logic powered, init received (shorts+len3/4 long OK).
- Standing config: slot a = usb357 (boots to adb ~2min, fbcon on,
  HS panel, clk-mt6781-mm, disp_sel=26M poke, swap OFF, LK
  TIMECONs hardcoded, lenprobe REMOVED, prestart dump removed,
  RXDATA dump in dump_state kept, stage_submit still caches
  initramfs file pointer - boot writes lost).
- NEXT: (1) why no video frames/vblank at enable (OVL/RDMA/DSI
 Rogs, TE/frame IRQ); (2) len5 fetch stall (word2) - try HS with
  vendor lane_con only (isolate swap vs lane_con vs PLL);
  (3) 0x3b via VM once frames run; (4) clean diag code.

## Dec-16 (late) addendum: panel init completes; video frames crawl

- usb357+: push_table DEFERS tx_len>4 writes (only i=6 0x3b len5
  in whole table; tx_len<=4 all complete since usb346 lane-swap/
  vendor-PLL DISABLED in phy-mtk-mipi-dsi-mt8183 - mainline
  lane_con/PLL works). Prepare COMPLETES. Enable retries 0x3b:
  VM (600ms, frames via BIST don't produce VM_DONE) and cmdq
  (~1s) both fail. Screen black.
- Video: MODE_VIDEO flag was missing (fixed usb365) so engine
  stayed cmd mode. Now burst video runs (MODE=3, timing cycles,
  VFP_STR set) but DSI input starves: INPDBG line counter crawls
  (~476 lines/s with LK routes=NULL, reached line640 then froze;
  mt6785 routes = frozen at line1). OVL/RDMA IRQs never fire.
- Fixes landed: clk-mt6781-mm + vendor DT cells, disp_sel mux
  patched in clk-mt6785-top (parents vendor; idx8=clk26m
  placeholder - framework mmpll enable HANGS boot, avoid; HW
  mmpll already on from LK at sel8), disp_sel poke REMOVED
  (369: 26MHz poke made frames slower than 1s vblank window),
  mutex no_clk=false for mt6781 (real gate MM0 bit0),
  shadow_register=true (layer config synchronous; was deferred
  to vblank IRQ = deadlock), GMC=LK 0x03ff03ff hardcode,
  RDMA INTSTA clear at start (no effect), LK TIMECON hardcode.
- LK routing (mmsys 0xfxx at probe): f04=0x09 (OVL_2L->RDMA0 +
  bit3), f08=0 (OVL0 out disabled), f44=0, f74=0, f8c=0.
  LK scans via OVL_2L0 (rctrl en=1 there; OVL0 rctrl=0).
  mt6785 routes applied: f04=1, f08=0 (OVL0->RDMA0 never
  connected because path is OVL0->OVL_2L0 via WCG f34).
- NEXT: (1) correct MT6781 MMSYS routing for OVL0->OVL_2L0->RDMA0
  (dump full LK routing 0xf00-0xfff, compare WCG regs f34/f38/
  fc8/fcc/fd0; write MT6781-specific route table); (2) why input
  freezes at line640 with LK routes (OVL_2L LK layer vs our
  OVL0 layer config interference?); (3) len5 cmdq fetch stall
  (word2) - maybe same routing/clock domain issue in DSI CMDQ
  SRAM fetch; (4) clean diag (LKREG/LKOVL/PIPE363/ovlcfg dumps,
  lenprobe gone, prestart gone, RXDATA dump, disp_sel comments).
- Standing: slot a = usb376 (boots adb ~2min, fbcon retries
  vblank forever, screen black), slot b = TWRP. Diag-heavy tree.

## Dec-16 (late-2) addendum: prepare completes via excursion+defer

- VIDEO flag discovery (usb365): panel must set MIPI_DSI_MODE_VIDEO
  or mtk_dsi_set_mode always picks CMD mode -> no frames ever.
- BUSY latch: after i=0, DSI BUSY (INTSTA bit31) stays set in cmd
  mode (LK input residue / engine state), wait_for_idle times out
  every packet and reset_engine breaks TX -> i=1+ stall. Appeared
  between usb382 (pass) and usb386 (fail) and is DEVICE-STATE
  dependent (382 image reflashed also fails now); LK logo still
  clean. Workaround (usb403): one-time video excursion in
  mtk_dsi_poweron (set_mode+start 10ms, switch_to_cmd_mode) drains
  INTSTA 0x5790 -> 0x00000000 in ~17ms; prepare then flows.
  Per-packet excursion (402) too slow -> watchdog loop. Wait_recover
  (396 phy cycle, 397 no-reset) did not fix.
- push_table: per-cmd retry x3 (394) + defer-on-fail (400, any len,
  cap 4) + enable retry (357). usb403 boot: prepare completes with
  i=6 (0x3b len5) and i=522 (0x44 len2) deferred; enable retries
  of both still fail (~1s each). Screen BLACK (frames stall).
- Video frames: DSI burst mode runs (MODE=3, VFP/VACT cycling,
  INPDBG line counter advances) but OVL producer stalls/crawls:
  line640 freeze (0x028001cf identical across boots/configs) or
  ~476-900 lines/s crawl (371/382). RDMA FIFO_UNDERFLOW +
  EOF_ABNORMAL; OVL ABNORMAL_SOF. Suspects: SMI larb0/1 clock
  (vendor DUMMY gates - poking MM0 bits 11/17/22/24 no help,
  regressed i=1), IOMMU translation at FB+0x2A0000, GMC.
  GMC LK value 0x03ff03ff hardcoded (374). Routing: LK uses
  OVL_2L0->RDMA0 (f04=0x09); we use full path with f34 poke
  (OVL0->OVL_2L0 WCG). Direct path (380) and 2L-primary (383)
  also freeze at 640. mt6785 routes are WRONG (freeze line1).
- PHY: swap OFF + mainline lane_con + mainline PLL is best-known
  (346 state). Swap ON breaks transfers at i=1 (384/385/395)
  despite SEL values matching vendor exactly; vendor PLL seq
  (382) made HS i=1 marginal-fail later (386). CK_CKMODE clear
  removal (385) irrelevant (swap func not called when off).
- Standing: slot a = usb403 (boots adb, prepare completes via
  excursion+defer, screen black, fbcon retry loop), slot b=TWRP.
  Tree diag-heavy (LKREG/LKOVL/PIPE363/ovlcfg/route dumps,
  retries, excursion). FS verified clean 59367 files (e2fsck -y
  in TWRP after user approval; no repairs needed).
- NEXT (fresh session recommended): (1) SMI larb0/1 real clock
  enables via clk-mt6781-mm dummy->real gates test (carefully,
  one at a time - pokes regressed i=1); (2) IOMMU fault counters
  for OVL DMA at FB+2.76MB; (3) len>=5 cmdq fetch (word2) -
  may share SMI/clock root with (1); (4) clean diag code.

## Dec-16 (late-3) addendum: IOMMU binds (late); frames still stall

- IOMMU saga: m4u never probed (compatible iommu_v0 unmatched +
  clocks on unbound syson/scpsys). Fixes: DT clocks repointed to
  infracfg (404), of_match "mediatek,iommu_v0" -> mt6785_data_mm
  clone (405), DT larbs trimmed to <0x79 0x78> (406, parse failed
  on unbound cam/vdec larbs), probe_device skip for unregistered
  larbs (408). Now binds - but only at ~53s: larb0 binds 11.57
  (after m4u attempt 11.54), deferred rescan never re-fires until
  53s despite device_link (412) and explicit
  driver_deferred_probe_trigger() in larb probe (414).
  fbdev GEM allocated ~53.80 just before m4u binds 53.81 ->
  stale bypass mapping -> level0 translation fault at first
  post-bind modeset. Fresh modetest buffers map fine but frames
  still never complete (OVL IRQ=0). 411 (probe early regardless
  of larb drivers) hung boot - cause unknown (hw_init?).
- i=1 regression: appeared between usb382 (pass) and usb386
  (fail), persists across images/poweroff/FS repair. LK logo
  clean every boot. BUSY latch workaround = poweron video
  excursion (403, works). Suspect panel/PMIC state from swap-on
  HS experiments (384/385). LP and HS both affected now.
- len>=5 cmdq fetch stall unchanged (0x3b deferred; 0x44 sporadic).
- Video: OVL producer stalls/crawls (line640 freeze or ~500-900
  lines/s) in all configs (OVL0/2L/direct/full, routes LK/mt6785,
  GMC LK/formula, IOMMU on/off). RDMA FIFO_UNDERFLOW/EOF_ABNORMAL,
  OVL ABNORMAL_SOF. Remaining suspects: SMI larb HW clocks
  (dummy gates), IOMMU plat_data mismatch (mt6785 vs MT6781 v0),
  GMC_SETTING2/FIFO_CTRL LK values vs ours.
- Standing: slot a = usb415 (boots adb ~2min, prepare completes
  via excursion+defer, IOMMU bound at 53s, screen black, fbcon
  retry loop), slot b = TWRP. Tree diag-heavy.
- NEXT: (1) force m4u probe before fbdev GEM (retry workqueue in
  parse defer path, or initcall ordering); fix stale GEM mapping
  (recreate fbdev after bind); (2) verify MT6781 IOMMU plat_data
  vs vendor mtk_iommu_v2 (mt6xxx_v0) - port v2 driver? or find
  correct flags/remap; (3) OVL DMA rate (SMI larb clocks as real
  gates one-by-one via framework, not pokes); (4) len5 fetch;
  (5) clean diag code.

## Dec-16 (late-4) addendum: IOMMU binds late; early bind hangs

- m4u (14016000) never probed before: compatible "mediatek,iommu_v0"
  unmatched in mainline + DT clocks on unbound syson/scpsys nodes.
  Fixes: DT clocks -> infracfg (404), of_match iommu_v0 ->
  mt6785_data_mm (405), DT larbs trimmed to disp larb0/1 (406),
  probe_device skip for unregistered larbs (408). Binds at ~53s
  (deferred rescan doesn't re-fire after larb0 binds ~11.5s despite
  device_link + explicit trigger (412/414) + retry kthread (418)).
  fbdev GEM allocated ~11ms before bind -> stale bypass mapping ->
  level0 translation fault, frames freeze at line1 (worse than
  bypass crawl to line640).
- Early probe (411: ignore missing larb drivers) HANGS boot
  (watchdog loop): hw_init at ~0.3s touches bank regs whose
  disp-iommu-ck gate (MM0 bit24, dummy) is off -> bus stall.
  Same hang with kthread-triggered early bind (419).
- usb420: iommu_v0 match REMOVED again (back to bypass, best
  known: prepare completes via excursion+defer, frames crawl/
  freeze at line640, screen black). Tree keeps: clk-mt6781-mm,
  mutex clk on, shadow_register, GMC LK, TIMECON LK, disp_sel
  sel8 (mmpll_ck HW on), swap OFF + mainline lane_con + mainline
  PLL, full path, LK routes + f34 poke, excursion at poweron,
  defer-any push_table (cap4) + retries, LP+VIDEO panel flags,
  RDMA INTSTA clear, diag dumps (LKREG/LKOVL/PIPE367/ROUTE367).
- NEXT: (1) m4u clocks to real gates (disp-iommu-ck = clk-mt6781-mm
  cell23 made REAL gate (not dummy), power = infracfg) then early
  bind may be safe (hw_init clocks on); bind before fbdev GEM;
  (2) verify GEM dma_addr translation with bound iommu (fresh
  buffer via modetest = no fault, still no frames -> producer
  rate is separate (SMI larb clocks?); (3) len5 fetch; (4) cleanup.
- Standing: slot a = usb420 (boots adb, headless, black screen),
  slot b = TWRP. FS clean.

## Dec-16 (late-5) addendum: IOMMU early-bind hangs; back to bypass

- usb421/422: real SMI_IOMMU gate (clk-mt6781-mm MM0 bit24) + DT
  disp-iommu-ck -> mm cell23 + iommu_v0 match + parse-no-defer +
  stop LK producers at probe entry. BOTH hang boot (watchdog ->
  LK recovery/fastboot): early iommu probe/register path stalls
  (bus_iommu_probe walk or hw_init on unclocked bank regs at
  ~0.3-11s). 411 (same idea, dummy clocks) also hung.
- Deferred-rescan trigger experiments (412 link, 414 explicit
  trigger call in larb probe, 417 delayed-work retry, 418
  kthread poll+trigger) all fail to re-fire m4u probe after
  larb0 binds ~11.5s; next attempt only at ~53s (binds then,
  10ms after fbdev GEM alloc -> stale bypass mapping -> FSC).
- usb420 restored as standing: iommu_v0 match REMOVED (m4u never
  probes, DMA bypass), boots adb reliably, prepare completes
  via excursion+defer, frames crawl/freeze at line640, black.
- NETCONSOLE=y in config; for next session set up ECM static IP
  + netconsole target (configfs) BEFORE testing early-iommu
  builds, to capture early-boot hang logs (dmesg otherwise lost).
- NEXT: (1) netconsole capture of early-probe hang; fix hang
  (likely hw_init/reg access before disp clocks on - gate the
  relevant clock in probe before any reg write, or defer hw_init
  to com_bind which already happens at attach); (2) then IOMMU
  bound before GEM alloc -> frames via translation; (3) OVL DMA
  rate (SMI larb clocks real gates one-by-one); (4) len5 fetch;
  (5) cleanup diag.

## Dec-16 (late-6) addendum: usb437 fixes — CORRECTED: display was NEVER working

> CORRECTION (2026-12-17): the "DISPLAY WORKS / TEXT VISIBLE" conclusion below
> was a misinterpretation of host-side register evidence. The screen was never
> lit on usb437 or any later boot. There was no working boot to reproduce.
> The real root cause was found on 2026-12-17 (usb447, see last addendum):
> the MT6781 MMSYS routing registers are not the MT6785 ones, so the DRM path
> (OVL_2L0 -> RDMA0 -> DSI0) was never connected in hardware (RDMA0 was still
> routed to COLOR0 and DSI0 was fed from DSC_WRAP0), the MT6781 mutex module
> bit table was wrong, and the panel was initialized with the command-mode
> 0xBB=0x10 instead of video-mode 0xBB=0x03.

Root causes found & fixed this session (all verified on hw):
1. usb429: SMI larb probe PM oops (set_autosuspend_delay called
   resume before drvdata set) -> set_active-before-enable order;
   larb held active (get_noresume). Larb was suspended in bypass.
2. usb431: usb398 LK-producer stop pokes at DSI poweron wrote
   OVL_2L EN=0 AFTER ovl_start (fbdev modeset ~12s) and flush
   never re-starts -> EN stayed 0 forever. Pokes REMOVED.
3. usb432: GMC hardcode only matched mt6781-disp-ovl, not -2l:
   OVL_2L got formula 0x01000100 instead of LK 0x03ff03ff. Fixed.
4. usb434: usb399 disp_sel poke wrote 0xf0000 to CK_CFG_10_CLR
   (0xe8, mistaken for SET 0xe4) -> disp_sel=0 clk26m at every
   poweron, throttling fetch (~73 lines/s). REMOVED; LK sel8
   (mmpll) persists. (mm0sta bit CLEAR = gate enabled, mainline
   setclr convention - gates were fine all along.)
5. usb437: stopped LK's OVL0 (EN=0, SRC_CON=0) at DSI poweron. This
   removed one competing producer, but did NOT connect the pipeline:
   OVL_2L still never completed a frame (FME_CPL never set) and the
   screen stayed black. The "IRQs fire ~60Hz / TEXT VISIBLE" claim
   was wrong.

Standing at the time: slot a = usb437 (black screen, pipeline
never connected: OVL IRQ=0, RDMA FIFO full, DSI underrun,
0x3b/0x44 deferred at enable), slot b=TWRP.

NEXT: (1) weston/Plasma on card2 (network on for pacman);
*(display part done — see Dec-18 addendum at the end of this file)*
(2) strip diag (PIPE367/ROUTE367/DSI2/OVL2 dumps, ovl_start/
ovlcfg prints, LKOVL) carefully, re-verify each build;
(3) backlight via disp_pwm; (4) len5 0x3b via VM cmd at enable;
(5) IOMMU early-bind (still deferred ~53s, bypass OK for now);
(6) HW I2C root cause (bitbang works).

## Dec-16 (late-7) addendum: usb437 "first boot worked" was false

> CORRECTION (2026-12-17): usb437 never displayed anything. There was
> no good boot and no "first boot" that worked; the session log
> misread host-side register activity as a visible picture.

- usb437 and usb438-446 ALL deadlocked from the start: OVL IRQ=0,
  RDMA0 FIFO full (0x3fff), DSI underrun, INPDBG frozen. Tested &
  ruled out at the time: larb/RDMA/OVL runtime-PM holds (usb440
  set_active = dead datapath; usb443 get_sync form also dead),
  poweron module resets (438), post-config EN toggle (439),
  RDMA soft reset (441), mutex RST pulse + INTSTA clears (442),
  prestart resets in output_dsi_enable (444/445), OVL0 stop,
  PITCH_MSB bit20, DSI start toggle, PLL EN toggle (peek).
- usb446 tree = 437 + get_sync PM holds only (438-445 reverted).
- Battery hypothesis ruled out 2026-12-17: gauge OCV 4.405 V, 99 %,
  current ~0 uA, still deadlocked - not a power/brownout issue.
- peek (/dev/mem) proved FRESH for MMIO (matches kernel dumps:
  INTSTA/INPDBG/dbg24c/gates) - usable for live register pokes.
- The real cause was the MMSYS routing map (see next addendum).

## Dec-17 addendum: display pipeline actually connected (usb447)

Root cause of the years-long deadlock found with live MMSYS register
mapping via peek on usb446:

### 1. MT6781 MMSYS routing map is NOT MT6785's
MT6785 offsets 0xf44/0xf74/0xf8c/0xfc8.. are unwritable (read 0) on
MT6781. MT6781 uses the MT8186-class DISP map:
  f04 MMSYS_OVL_CON (OVL0_2L_GO_BLEND = BIT(2), GO_BG = BIT(3))
  f0c RDMA0_SOUT_SEL (0=DSI0, 1=COLOR0)
  f14 OVL0_2L_MOUT_EN (BIT0 -> RDMA0)
  f18 OVL0_MOUT_EN
  f1c RSZ0_MOUT_EN
  f20 DITHER0_MOUT_EN (BIT2 -> DSC_WRAP0)
  f24 RSZ0_SEL_IN
  f28 RDMA0_SEL_IN (0=OVL0, 1=RSZ0, 2=OVL0_2L)
  f30 DSI0_SEL_IN (0=RDMA0, 1=DITHER0, 2=DSC_WRAP0)
  f34 WDMA0_SEL_IN (NOT WCG - old f34 poke was wrong, removed)
  f38 DSC_WRAP0_MOUT_EN
LK left the full chain connected: OVL0->RDMA0->COLOR0..DITHER0->
DSC_WRAP0->DSI0 (f18=1, f28=0, f0c=1, f20=4, f38=2, f30=2).
DRM's path is the direct OVL_2L0->RDMA0->DSI0. The kernel never
reprogammed routing (routes=NULL), so RDMA0 was sending into COLOR0
while DSI0 listened to the idle DSC block: RDMA FIFO filled, OVL2
never finished a frame, DSI starved -> permanent deadlock.

Fix: new drivers/soc/mediatek/mt6781-mmsys.h + mt6781_mmsys_driver_data
routes = mmsys_mt6781_routing_table, which sets f14 bit0, f28=2,
f04=OVL0_2L_GO_BLEND (mask 0xC), clears f18/f1c/f20/f38, sets f0c=0
(RDMA0->DSI0) and f30=0 (DSI0 from RDMA0). Bogus f34 poke removed.

### 2. MT6781 mutex module bit table was MT8183's
MT6781: OVL0_2L=BIT(1), RDMA0=BIT(2), DSI0=BIT(14), ... (MT8183 used
RDMA0=0, OVL0_2L=10). Added mt6781_mutex_mod and a dsi_mod flag so
DSI0's module bit is also set/cleared in add/remove_comp.

### 3. Panel init table was the command-mode one
Stock LCM init_setting (CMD mode) vs init_setting2 (VDO mode) differ
only in 0xBB: 0x10 vs 0x03. We force MIPI_DSI_MODE_VIDEO, so 0xBB
must be 0x03 (video mode). Fixed in panel-novatek-nt35695.c.

### usb447 result (flashed boot_a, kernel #489)
- MMSYS: f04=0x4, f38=0, f0c=0, f30=0, f28=2, f14=1.
- OVL2 INTSTA bit1 (FME_CPL) now sets; OVL2 IRQ 625 in 3 min;
  RDMA FIFO drains (0x533, no longer 0x3fff); DSI INTSTA lost
  BUFFER_UNDERRUN (bit12) and INP_UNFINISH (bit14); INPDBG line
  counter advances continuously; ZERO flip_done / vblank timeouts;
  fb0 (1080x1920) registered at 21.1 s.
- Still deferred: 0x3b (len 5, cmdq word2 fetch stall) and 0x44
  (len 2) at panel prepare; retried at enable and still -62.
- Mutex MOD0 still holds LK's leftover bits (0x167b7) because
  add_comp only ORs bits; harmless so far (frames run), should be
  cleared on take-over eventually.

Standing: slot a = usb447, slot b = TWRP.

## Dec-18 addendum: DISPLAY WORKS — panel is DSC-only (usb460)

**SCREEN SHOWS A REAL IMAGE** (confirmed by user on hardware). Final root
cause of the "panel lights up but shows static/snow" state: the fleur panel
is a **DSC-only part**. The mainline DDP path had no DSC encoder at all and
the panel driver had DSC switched off, so the panel received raw RGB it
cannot decode. The static/snow was the panel lit and powered but failing to
decode an uncompressed stream.

### 1. The panel is not an NT35695

Stock DTBO panel compatible `dsi_panel_k7s_38_0c_0a_video` maps to the
vendor driver
`drivers/gpu/drm/panel/dsi_panel_k7s_38_0c_0a_video.c`, a different IC
(not the NT35695 LCM our table came from):
- unlock `0xF1 0x5A..` / lock `0xF1 0xA5..` pairs, page offsets via `0xB0`
- DSC enable `0x9D 0x01` followed by an 89-byte `0x9E` picture parameter set
- `0xB2` dimming, `0x53 0x30`, msleep(140), `0x29` display on
- vendor `ext_params`: `output_mode = MTK_PANEL_DSC_SINGLE_PORT`,
  `dsc_params.enable = 1`, ver 17, slice_mode 1, dsc_cfg 34,
  bit_per_channel 8, bit_per_pixel 128 (8 bpp), pic 1080x2400,
  slice 540x40, chunk 540, xmit_delay 512, dec_delay 526, scale 32,
  inc_interval 989, dec_interval 7, line_bpg 12, nfl_bpg 631,
  slice_bpg 651, initial_offset 6144, final_offset 4336,
  rc_model_size 8192
- timings MODE0: HACT 1080, HFP 184, HSA 80, HBP 130, VACT 2400,
  VFP 1236, VSA 2, VBP 10, clock 322629 kHz, DATA_RATE 1100 Mbps/lane
- mode_flags VIDEO | VIDEO_BURST | LPM | EOT | CLOCK_NON_CONTINUOUS

The old init table here was `nt35695_fhd_dsi_cmd_truly_rt5081`, which never
initialised this panel (that is why the screen stayed black for so long).
Even the ESD read `0x0A -> 0x9D` was correct all along: the panel's own ESD
table expects `cmd 0x0A -> 0x9D`.

### 2. LK register dump = known-good DSC state

The loader (LK) leaves the whole chain up and the DSC block programmed:
- routing: `OVL0_2L -> RDMA0 -> COLOR0 -> CCORR0 -> AAL0 -> GAMMA0 ->
  POSTMASK0 -> DITHER0 -> DSC_WRAP0 -> DSI0`
  (0xF0C=1, 0xF20=4, 0xF30=2, 0xF38=2)
- DSI `MODE_CTRL` 0x14 = 3 (burst video), `TXRX_CTRL` 0x18 = 0x0001003c
- DSI `PSCTRL` 0x1C = 0x2c050438: PS_WC 1080, **PS_SEL 5** (DSC),
  CUSTOM_HEADER 0xB
- DSI `SIZE_CON` 0x38 = 0x09600168: width 360 (= ps_wc/3), height 2400
- HSA_WC 0x50=236, HBP_WC 0x54=620, HFP_WC 0x58=540
- PHY timcons 0x0c11090b / 0x1637102c / 0x0e320103 / 0x0016120b
- DSC_WRAP0 @0x14012000: CON=0x00014001 (DSC_EN|UFOE_SEL),
  PIC_W=0x01670438, PIC_H=0x095f095f, SLICE_W=0x00b3021c,
  CHUNK_SIZE=0x21c, CFG=0x22, OBUF=0x800002c2, PPS0..PPS19 at 0x80..0xCC

Mainline gaps that caused the failure:
- `mtk_dsc_config()` was bypass-only (`DSC_BYPASS | DSC_UFOE_SEL | DUAL`)
- `mt6781_mtk_ddp_main[]` was {OVL_2L0, RDMA0, DSI0} — no DSC in the path
- `mtk_ddp_comp_dt_ids` lacked `mediatek,mt6781-disp-dsc` and
  `mediatek,mt6781-disp-postmask`
- `mtk_dsi_ps_control()` only knew PS_SEL 3 (RGB888) and computed
  `ps_wc = hactive*3`; `DSI_PS_SEL` was GENMASK(17,16) (2 bits)
- the panel driver had `0x9D 0x00` (DSC off), no 0x9E PPS, and the old
  169.05 MHz / 40-10-20 uncompressed timing
- the DSI data rate was pixelclock*bpp/lanes (would be ~1.9 Gbps/lane,
  wrong: DSC link runs at a fixed 1100 Mbps/lane)

### 3. Code changes (all in drivers/)

**drivers/soc/mediatek/mt6781-mmsys.h** — route table now the full chain:
- OVL_2L0 -> RDMA0 (0xF14 BIT0, 0xF28=2, 0xF04 OVL0_2L_GO_BLEND)
- OVL0/RSZ0 cleared (0xF18=0, 0xF1C=0, 0xF04 OVL0 mask cleared)
- RDMA0 -> COLOR0 (0xF0C=1)
- DITHER0 -> DSC0 (0xF20=4)
- DSC0 -> DSI0 (0xF38=2, 0xF30=2)
(verified against vendor mtk_ddp_mout_en_MT6781 / sel_in_MT6781 /
sout_sel_MT6781 in drivers/gpu/drm/mediatek/mtk_drm_ddp.c)

**drivers/gpu/drm/mediatek/mtk_drm_drv.c**
- `mt6781_mtk_ddp_main[]` = OVL_2L0, RDMA0, COLOR0, CCORR, AAL0, GAMMA,
  POSTMASK0, DITHER0, DSC0, DSI0
- added `mediatek,mt6781-disp-dsc` and `mediatek,mt6781-disp-postmask` to
  `mtk_ddp_comp_dt_ids`

**drivers/gpu/drm/mediatek/mtk_ddp_comp.c** — real DSC programming ported
from vendor `mtk_disp_dsc.c` / `mtk_dsc_config()`:
- new defines: DSC_PIC_W/H, SLICE_W/H, CHUNK_SIZE, BUF_SIZE, MODE, CFG,
  PAD, DBG_CON, OBUF, SHADOW, DSC_OBUF_FHD 0x800002c2, EMPTY_FLAG_SEL
- file-scope `struct drm_dsc_config mtk_dsc_params` + export
  `mtk_ddp_comp_dsc_set_params()` — DSI hands over the panel's DSC config
  at attach (the DDP `.config()` callback only passes w/h/bpc)
- `mtk_dsc_config()`: writes CON (UFOE_SEL, no bypass), PIC_W/H, SLICE_W/H,
  CHUNK_SIZE, PAD, BUF_SIZE, MODE (slice mode + init_delay_height capped at
  15 lines), CFG 0x22, SHADOW 0x20, PPS0..PPS19 (PPS6 literal 0x20000c03
  written last, as the vendor does)
- `mtk_dsc_start()`: sets DSC_EN, EMPTY_FLAG_SEL 0x4000, OBUF 0x800002c2

**drivers/gpu/drm/mediatek/mtk_dsi.c**
- `DSI_PS_SEL` widened GENMASK(17,16) -> GENMASK(18,16); PS_WC widened to
  GENMASK(14,0); added `DSI_PS_SEL_DSC = 5` and
  `DSI_CUSTOM_HEADER GENMASK(31,26) = 0xB`
- `mtk_dsi_ps_control()` gained the DSC branch: chunk =
  slice_width*bpp/8/16; ps_wc = align3(chunk), doubled when slice_count==2
  -> 1080; SIZE_CON width = ps_wc/3 = 360
- new `mtk_dsi_config_vdo_timing_dsc()`: 3 bytes/px, no phy-cycle
  subtraction (vendor does the same):
  HSA_WC = hsa*3-4 = 236, HBP_WC = (hbp+hsa)*3-10 = 620,
  HFP_WC = hfp*3-12 = 540
- `mtk_dsi_poweron()`: DSC link rate is the fixed 1100 Mbps/lane, not
  pixelclock*bpp/lanes
- `mtk_dsi_bridge_mode_valid()` returns MODE_OK when DSC
- `dsi->dsc = device->dsc` in host_attach; `mtk_ddp_comp_dsc_set_params()`
  called there
- `struct mtk_dsi` gained `struct drm_dsc_config *dsc`

**drivers/gpu/drm/panel/panel-novatek-nt35695.c**
- init table: `0x9D 0x01` + 89-byte `0x9E` PPS (was `0x9D 0x00`)
- mode: clock 322629 kHz, hfp 184 / hsa 80 / hbp 130, vfp 1236 / vsa 2 /
  vbp 10 (was 169.05 MHz / 40-10-20)
- fills `ctx->dsc` (drm_dsc_config, 1.1, slice 540x40 count 2, 8 bpp<<4=128,
  xmit 512, dec 526, scale 32, inc 989, dec 7, bpg 12/631/651,
  init 6144, final 4336, rc_model 8192, flatness 3/12, edge 6,
  quant limits 11/11, tgt 3/3) and sets `dsi->dsc = &ctx->dsc`

(earlier in the same arc: `mtk6781-mmsys.h` route table + mt6781 mutex
module bits + `dsi_mod` flag were already in place from usb447.)

### usb460 result — VERIFIED ON HARDWARE
- User confirmed: screen shows a real image; the kernel console (fbcon)
  log is readable over it, so the DSC round-trip is bit-accurate (garbled
  or colour-rotated glyphs would prove a DSC mismatch).
- Live registers read back byte-for-byte the LK dump:
  0xF0C=1, 0xF20=4, 0xF30=2, 0xF38=2;
  0x1401301C=0x2c050438, 0x14013038=0x09600168,
  0x14013050=0xEC, 0x14013054=0x26C, 0x14013058=0x21C;
  0x14012000=0x00014001, 0x14012018=0x01670438,
  0x14012020=0x00b3021c, 0x14012028=0x0000021c,
  0x14012034=0x22, 0x14012070=0x800002c2
- Panel ESD read 0x0A -> 0x9D confirms the panel is alive and in DSC mode.
- fb0 handover: simpledrm logo at 0.37 s -> mediatek-drm binds 12.7 s ->
  `Console: switching to colour frame buffer device 135x150` ->
  `mediatek-drm: fb0: mediatekdrmfb frame buffer device` (1080x2400).
- Image: `/mnt/project/fleur/boot-usb460.img` (flashed to boot_a).

### Full register reference
`docs/fleur-display-dsc.md` has every register with its decode: MMSYS routing
(0xF04..0xF38), DSI (PSCTRL/SIZE_CON/WC/PHY timcons), DSC_WRAP0
(CON/PIC/SLICE/CHUNK/MODE/CFG/OBUF/SHADOW and PPS0..PPS19), the porch formula,
the panel DSC sequence, and a symptom -> cause table.

### Notes / follow-ups
- `mtk_dsc_config()` reads a file-scope `mtk_dsc_params` set once at DSI
  attach. Fine for this single-panel SoC; multi-DSI would need it per-comp.
- PQ blocks keep their own config(); only routing changed. Live CFG regs:
  ccorr 0x301, aal 0x400127, gamma 0x101, postmask 0x147, dither 0x80000103.
- Console over the panel kept on purpose (useful debug channel).
- Next: Plasma Mobile on the working display.

## Reproducing the working display build (usb460)

### Build
```sh
cd /mnt/project/fleur/kernel/mt6785-linux
PATH=/mnt/project/fleur/work/llvm-bin:$PATH \
  make LLVM=1 ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- -j$(nproc) Image
```

### Pack
```sh
cd /mnt/project/fleur && ./work/pack-usb-test.sh <tag>
# -> boot-<tag>.img (64 MiB, AVB hash footer, NONE algorithm)
```
`pack-usb-test.sh` uses `work/stock-musb13-sfb.dtb` (the stock-derived DTB),
**not** `mt6781-xiaomi-fleur.dtb` — the mainline DTS has never booted on
hardware. Kernel header: base 0x40000000, kernel 0x80000, ramdisk 0x7c80000,
dtb/tags 0xbc80000, v2, page 2048, os 12.0.0/2024-12, cmdline
`bootopt=64S3,32N2,64N2 buildvariant=user`.

### Flash
```sh
cd /mnt/project/fleur
./work/reboot-to-bootloader.sh            # NOT adb reboot bootloader
sudo -S fastboot flash boot_a boot-<tag>.img <<< "0"
sudo -S fastboot reboot <<< "0"
```
Device boots ~90-120 s after flashing; poll `adb devices`. Test kernels always
go to **slot a** (slot b has an unrelated Android-boot failure; TWRP lives
there).

### Inspect live registers
```sh
adb push /tmp/peek /tmp/peek && adb shell 'chmod +x /tmp/peek'
adb shell '/tmp/peek 0x1401301c 1'        # read 1 word at DSI PSCTRL
adb shell '/tmp/peek 0x14013000 4 0x1c'   # 4 words starting at +0x1c
adb shell '/tmp/peek w 0x14000f0c 1'      # write
```
`/dev/mem` mmap works for register accesses; large counts fail with
"mmap: Operation not permitted".

### Rebuild the DTB (only if the DTS changes)
```sh
make LLVM=1 ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- \
  arch/arm64/boot/dts/mediatek/mt6781-xiaomi-fleur.dtb
```
Note the packed image does **not** use this DTB; it uses the stock-derived one.

## Current standing (2026-12-18)
- slot a = **usb460**, display fully working (image + fbcon over the panel)
- slot b = TWRP
- Kernel: 7.3.4-mt6781-...-dirty, LLVM build, DRM_MEDIATEK=y,
  DRM_PANEL_NOVATEK_NT35695=y
- Console deliberately left on tty0 (kernel log renders over the panel;
  proves DSC is bit-accurate). `loglevel=7`, `panic=10`.
- Working artifacts: `/mnt/project/fleur/boot-usb460.img`
- Next: Plasma Mobile on the working display.

## Dec-21 addendum: touch, power key, 8 CPUs, valid perf (usb461-469b)

### Touch FT3518/FT3418 works (usb461-465)
`drivers/input/touchscreen/focaltech-ft3418.c` on bitbang `i2c-0` @ `0x38`
(`event1`, `ft3418_ts`, EINT 15 edge IRQ / irq 30). The vendor source is in
`/tmp/ft_*` (from `Youffx/kernel_xiaomi_rosemary` `ft3418_i2c`).

Fixes applied:
- Lift frame `4a f8 0a f8 00 00` -> UP with x=y=0x0af8; UP is now handled
  before the range check (killed 86 spurious warnings).
- Match table / reset / frame read fixes (usb462-463).
- KWin/libinput confirms events reach the compositor (`event1 - ft3418_ts:
  client bug: event processing lagging behind by 23ms`).

Bus-wedge gotcha: unbinding mid-transaction leaves SDA/SCL low. MTK paris
`mtk_gpio_set_config()` only implements `PIN_CONFIG_INPUT_DEBOUNCE`, so
open-drain emulation fails and 9-clock recovery does not work. **Only a
reboot recovers** — never `echo unbind` the touch driver on a live panel.

### Plasma Mobile boots on the panel (usb465)
`/tmp/plasma-go.sh` (on host, must be re-pushed: `/tmp` is tmpfs) must:
`eval $(dbus-launch --sh-syntax)`, export `DBUS_SESSION_BUS_ADDRESS`, write
`/tmp/plasma-env`, set `XDG_RUNTIME_DIR=/run/user/0`, `HOME=/root`, write
`powerdevilrc` with `DimDisplayIdleTimeoutSec=0` /
`TurnOffDisplayIdleTimeoutSec=0` / `AutoSuspendAction=0` /
`PowerButtonAction=0`, then `setsid startplasmamobile > /tmp/plasma.log 2>&1 &`.
Without the `dbus-launch` eval, `startplasmacomposer` fails with
"Could not start D-Bus".

### Power key works (usb467) — real PMIC INT is EINT 144
- Real PMIC INT wiring is **EINT 144**, which on MT6781 is the EINT-only pin
  **GPIO202**. GPIO144 is I2C0 SCL (touch bitbang) and has
  `MTK_EINT_FUNCTION(NO_EINT_SUPPORT)`; GPIO202 has `MTK_EINT_FUNCTION(0,144)`
  (`drivers/pinctrl/mediatek/pinctrl-mtk-mt6781.h`).
- The earlier "PMIC INT = GPIO 49" was an artifact of `irq 64 mt-eint 49
  mt6397-rtc` (mfd-core passed raw hwirq 64 with `domain == NULL`; virq 64
  happened to be mt-eint pin 49).
- `work/stock.dts` carries on `main_pmic`:
  `interrupts = <0x90 0x04 0x90 0x00>`; vendor `mt6781.dts` agrees (`<144>`).
- Working DT:
  ```
  main_pmic: mt6358-pmic {
      interrupt-parent = <&pio>;
      interrupts = <0x90 0x04>;
      ...
      pmic_keys: keys {              /* DIRECT child of mt6358-pmic */
          compatible = "mediatek,mt6358-keys";
          power { linux,keycodes = <0x74>; wakeup-source; };
      };
  };
  ```
  `keys` must be a direct child, or mfd-core logs
  `mt6358-keys: Failed to locate of_node [id: -1]`. Child `interrupts` is not
  needed (mfd maps `mt6358_keys_resources[]`: PWRKEY=48, HOMEKEY=49,
  PWRKEY_R=50, HOMEKEY_R=51).
- Verified: `/proc/interrupts` shows `mt-eint 144 Level mt6358-irq`,
  `mt6358-irq 48/50 mtk-pmic-keys`; `input0` = `mtk-pmic-keys`,
  `input1` = `ft3418_ts`. `evread` captured `KEY type=1 code=116 value=1/0`
  (KEY_POWER).
- `mt6358-sound: Failed to locate of_node [id: -1]` is harmless (no sound
  child node).

### Plasma slowness: TWO root causes fixed (usb468)
1. **Only 1 of 8 CPUs online.** `psci: no cpu_on method, not booting CPU1`
   ... `SMP: Total of 1 processors activated.` Cause: `work/stock-musb13.dts`
   had **no `psci` node at all** (`grep psci` only matched
   `entry-method = "arm,psci"` inside idle-states — not the node). Fix: add
   at top level next to `gic`:
   ```
   psci { compatible = "arm,psci-1.0"; method = "smc"; };
   ```
   After fix: `PSCIv1.1 detected`, `smp: Brought up 1 node, 8 CPUs`,
   `/sys/devices/system/cpu/online` = `0-7`. plasmashell ~70 s (was 3+ min),
   "main thread was hanging" spam -> 3 lines.
   NOTE: this contradicts the old Dec-08 finding that a PSCI node crashes the
   secure world — kernel 7.3.4/firmware combination accepts it now.
2. **Console printk flood from our own bring-up instrumentation.** `dmesg` had
   47,782 lines; 44 `dev_info`/`pr_info` calls in `panfrost/*.c` and
   `drivers/ufs/core/ufshcd.c` hit fbcon on 1 core. Converted to
   `dev_dbg`/`pr_debug`. `CONFIG_DYNAMIC_DEBUG=y`, re-enable with
   `echo 'file panfrost* +p' > /sys/kernel/debug/dynamic_debug/control`.
   (Reminder: `pr_dbg` does not exist -> must be `pr_debug`.)
   Result: `dmesg | wc -l` 47,782 -> 817.

### usb469b (CURRENT): debug scaffolding gated off, boot 25 s
- `fleur-stage-submit.log` had reached **5.2 MB / 239,980 lines**, with
  `vfs_fsync()` on **every line** (~16 synchronous disk flushes per GPU
  submit).
- New `bool fleur_debug_log` module param (`panfrost.fleur_debug_log=1`, or
  `/sys/module/panfrost/parameters/fleur_debug_log`), default 0.
- `fleur_stage_pan()`, `fleur_stage_submit()`, `fleur_sram_m()`,
  `fleur_sram_w_dev()`, `fleur_stage_write()` all return immediately when off;
  `vfs_fsync()` removed; `schedule_delayed_work(&fleur_stuck_work, 2*HZ)`
  (previously armed on every GEM free) gated on `fleur_debug_log`.
- Remaining hot-path `dev_info`/`pr_info` converted to `dev_dbg`:
  `drm_gem_shmem_helper.c`, `drm_gem.c`, `drm_file.c`, `drm_ioctl.c`,
  `panfrost_job.c` (AFFINITY/HW_SUBMIT/HW_SUBMIT STARTED),
  `panfrost_device.c` (clock rate), `panfrost_devfreq.c` (resume timing).
- Result: `dmesg | wc -l` = 808, `FLDBG` = 2, stage logs frozen, boot 45 -> 25 s.
- Kept on purpose (boot-only): `panfrost_gpu.c` feature dump,
  `panfrost_drv.c` "runtime suspend forbidden", timeout/STUCK dumps in
  `panfrost_job.c`, `panfrost_gem_shrinker.c` "Purging N bytes".

### GPU perf: still pinned at 300 MHz — see next section
`/sys/devices/system/cpu/cpu0/cpufreq` still absent despite
`CONFIG_ARM_MEDIATEK_CPUFREQ=y` (separate issue, same OPP class).

## Dec-21 addendum 2: GPU clock / MT6781 topckgen bug (usb469 bootloop root-caused)

### Symptom and measurement
GPU runs at **300 MHz** while `mfgpll_div_table`
(`drivers/clk/mediatek/clk-mt6785-apmixed.c:93`) supports **950 MHz**:
`/sys/kernel/debug/clk/{mfg_bg3d,top_mfg,mfgpll}/clk_rate` = `299999955`,
`/sys/class/devfreq` absent. Chain: no `operating-points-v2` on
`mali@13000000` -> `devm_pm_opp_of_add_table()` `-ENODEV` ->
`panfrost_devfreq_init()` returns 0 with `devfreq == NULL` -> nothing ever
calls `clk_set_rate()`.

### usb469: adding an OPP table -> BOOTLOOP (reverted)
Added `operating-points-v2 = <&gpu_opp_table>` + 300/450/550/650/750/850/950
MHz OPPs (no `opp-microvolt`: no `mali-supply` on the node, so
`devm_pm_opp_set_regulators()` returns -ENODEV and OPP only drives
`clk_set_rate()`). Device bootlooped to fastboot; pstore empty, no
ramconsole text. `boot-usb469.img` is broken.

Bisect: usb469b (debug cleanup only, unmodified usb468 DTS) boots in 25 s ->
the OPP table was the trigger.

### ROOT CAUSE: `clk-mt6785-top.c` uses the MT6785 topckgen map on MT6781
Verified against vendor `work/vendor-fleur/drivers/clk/mediatek/clk-mt6781.c`:

| | our `clk-mt6785-top.c` | vendor MT6781 |
|---|---|---|
| `CK_CFG_0` base | `0x20` (`CLK_TOP_CFG_0`) | **`0x40`** |
| MFG mux reg | `0x20+0x10*3` = `0x50` | **`0x40`** bits 16-17 |
| MFG update bit (`0x004`) | bit **14** | bit **2** |
| `mfg_parents[]` | clk26m, mfgpll, univpll_d3, mainpll_d5 | clk26m, mfgpll_ck, mainpll_d3, mainpll_d5 |

Live `/dev/mem` read confirms: `0x10000040 = 0x01010001` (mfg_sel=1=mfgpll),
while `0x10000050` (where we write) = `0x01010101` = vendor `CK_CFG_1`
(CAMTG1..4). So the first-ever `clk_set_rate()` fired
`clk_mt6785_reg_mfg_mux_notifier()` (`clk-mt6785-top.c:591`), which on
PRE_RATE_CHANGE reparents to `bypass_index = 3` by writing **camera timing
muxes** and latching **MSDC30_1**'s update bit — never touching the MFG mux.
The topckgen CFG_UPDATE write on the wrong mux hangs the SoC.

Vendor MT6781 update-bit map for `0x004` (first 32): 0=AXI 1=SCP 2=MFG
3=CAMTG 4-9=CAMTG1..6 10=UART 11=SPI 12=MSDC50_0_HCLK 13=MSDC50_0
14=MSDC30_1 15=AUDIO ... (so our bit 14 = MSDC30_1 indeed).

There is **no MFG mux notifier in vendor MT6781** at all.

### Also note: `top_mfg` currently selected to mfgpll (mfg_sel=1), MFGPLL
`MFGPLL_CON1 = 0x031713b1` -> pcw 0x1713b1, postdiv 8 (300 MHz).

### Fix plan (NOT yet implemented — user asked to stop and document first)
Two independent options, in order of safety:
1. **Reprogram the PLL only, no mux write.** The mux is already on mfgpll
   from the bootloader. Use `clk_set_rate()` on the `mfgpll` PLL (or
   write MFGPLL_CON0/CON1 directly) to 950 MHz; do not let the notifier
   run (i.e. don't use the top_mfg mux path). Validate at runtime before
   flashing; a wrong PLL value must not be able to bootloop.
2. **Correct the MT6781 topckgen map**: either add an
   `mediatek,mt6781-topckgen` compatible/data set with CK_CFG_0=0x40,
   stride 0x10 with per-mux update bits above (vendor `clk-mt6781.c` is
   the ground truth), `mfg_parents = clk26m, mfgpll_ck, mainpll_d3,
   mainpll_d5`, and **drop** `clk_mt6785_reg_mfg_mux_notifier` for MT6781;
   or guard the existing table per-SoC. Then re-add the OPP table for DVFS.
3. Once the clock moves: re-add `gpu_opp_table` (300..950 MHz) and confirm
   `/sys/class/devfreq/*/cur_freq` and `clk_rate` change under load.

### Caution notes
- MT6781's MFG clock domain is sensitive: unexpected writes to
  topckgen/mfgcfg stall the fabric (see the `bg3d sta=1` saga, the
  `JS_COMMAND_NEXT` read stall, `JS_HEAD_NEXT` etc.).
- Panfrost runtime suspend is **forbidden** on MT6781
  (`panfrost_drv.c`, usb272); do not enable it.
- `VGPU` = 900 mV enabled, `VSRAM_GPU` = 1000 mV enabled at runtime;
  no GPU thermal zone (only `mt6359_fg` in `/sys/class/thermal`), so
  `devfreq_cooling_em_register()` has nothing to bind.
- Mesa on device: 26.3.1 (repo has 26.3.2). `vulkan-panfrost` (PanVK) is
  NOT installed, only `vulkan-icd-loader` — candidate for Plasma/GL speedup
  after GPU clock is fixed.

### Current standing (2026-12-22)
- slot a = **usb469b** (debug cleanup only; boot 25 s; 8 CPUs; dmesg 808
  lines; FLDBG 2; GPU clock still 300 MHz)
- slot b = TWRP
- Working artifacts: `boot-usb469b.img` (good), `boot-usb468.img` (good),
  `boot-usb469.img` (BROKEN — OPP table vs clock map; do not use)
- Next: implement the MT6781 topckgen fix (or PLL-only rate set), then
  re-add OPP table, then re-test Plasma performance.

## Dec-23 addendum: topckgen fix built (usb471), but GPU blocked earlier — power domain -110

### What was done
- Rebuilt the kernel from the current tree (the 15:33 edit to
  `clk-mt6785-top.c` — MT6781 0x40 mux map, MFG notifier removed — had
  never been compiled; the 01:53 Image still had the notifier).
  Build: `PATH=/usr/lib/llvm-19/bin:$PATH LLVM=1 make ARCH=arm64 LLVM=1 -j8 Image`
  (the `work/llvm-bin` symlinks are dangling; use the real llvm-19 bin dir).
- Packed `boot-usb471.img` (#513, notifier symbol gone, OPP DTB with
  gpu-opp-table 300..950 MHz) and flashed slot a. It boots.
- Also packed `boot-usb472.img` (#513 + pre-OPP DTB) for the bisect.

### Result: the clock fix is NOT the blocker any more — the GPU never probes
- #513: `mtk-power-controller 10006000.syscon:power-controller:
  /syscon@10006000/power-controller/power-domain@0: failed to power on
  domain: -110` at 1.17 s, probe fails, then
  `platform 13000000.mali: deferred probe pending: supplier
  10006000.syscon:power-controller not ready`. No `/dev/dri/card0`, no
  `/sys/class/devfreq`, clk still 300 MHz.
- **Not a regression from us**: reflashing the previously-good
  `boot-usb469b.img` (#511) shows the identical -110 and the identical
  deferred probe. Same with the old DTB (usb472). So the device state
  changed, not the image.
- `mtk-spm-mt6785-kick`: `spm firmware before the kick: -1 (not init /
  refused)` and `SMC 0xc200022a REFUSED, returned -1`. ATF's
  `spm_boot_init: spm finished` appears only in the two oldest boots in
  the expdb log; recent boots load spmfw (`spmfw_a magic 0x58881688`,
  `pcm_suspend_v1.32_20210819`) but ATF never logs the init finishing.
- Verified intact vs stock ROM (md5 match): spmfw_a, gz_a, tee_a, lk_a,
  sspm_a, scp_a. So it is not a corrupted firmware partition.
- expdb shows the recent boots are watchdog/PMIC resets
  (`kedump: last is full pmic reset!`, `wdt_status 0x800`), i.e. warm
  resets, not cold boots. Hypothesis: ATF only runs the SPM init on a
  cold boot, and we have not had one since the state changed.
- Tried a cold boot: set RTC wakealarm +40 s and `poweroff`. The phone
  powered off and did NOT wake on the alarm. **It is now off and needs a
  physical power-button press.** Nothing else was changed on the device.

### Next (when the phone is back)
1. Power it on with the button (cold boot) and re-check:
   `dmesg | grep -E "spm_boot_init|power-controller|mali"`, `/dev/dri`.
   If the power controller probes, the usb471 clock fix can finally be
   measured (`/sys/class/devfreq`, `mfg_bg3d` rate under load).
2. If -110 persists on a cold boot, the power-domain probe is the thing
   to fix: domain@0 (mfg_async) uses the generic `scpsys_ctl_pwrseq_on`
   (no `MTK_SCPD_FLEUR_PWRSEQ`), and the probe treats a failed power-on
   as a fatal probe error, which is what parks panfrost in deferred
   probe. Options: give domain 0 the fleur pwrseq, or make the probe
   tolerate a failed initial power-on (KEEP_DEFAULT_OFF / warn instead
   of fail) so the domain can be powered later by panfrost.

### PanVK / Plasma (analysis, no change made)
- Device: `vulkan-icd-loader 1.4.363.0-1` installed, **no ICD** in
  `/usr/share/vulkan/icd.d/`, no `libvulkan_panfrost`. `vulkan-panfrost
  1:26.3.2-1` is in the repo and not installed (`pacman -Ss`).
- KWin 6.8.4 here has **no Vulkan compositing backend**: `KWIN_COMPOSE`
  accepts only OpenGL and QPainter; `libkwin` has Vulkan helper classes
  (`KWin::VulkanDevice`, `vulkan_buffer.h` etc.) but no
  `ItemRendererVulkan`/`VulkanScene`, and `scene/` ships only
  `itemrenderer_opengl.h`. So installing PanVK does **not** speed up
  KWin's compositing — KWin will still composite with OpenGL (Panfrost
  Gallium) or QPainter.
- Where PanVK would matter: apps that use Vulkan directly (Qt6 RHI
  Vulkan backend, games, some Plasma effects via Qt Quick). Qt6's RHI
  can pick Vulkan if an ICD exists, but that is per-app, not the
  compositor.
- Practical read: PanVK is not the lever for Plasma smoothness. The lever
  is the GPU clock (300 MHz -> up to 950 MHz) plus the 8-CPU/plasma
  fixes already in usb468. Install `vulkan-panfrost` only to test
  Vulkan apps; do not expect a Plasma compositor gain.

### Dec-23 (cont.): panel static on boot — deterministic DSC re-lock (#516/#517)
- User data point on #516 (140 ms settle after 0x29): 3 clean reboots,
  then static on the 4th.  A delay shrinks the race window but does not
  close it: the DSC lock against the video stream is still luck.
- Also disproven this round (and the wrong comments claiming fixes were
  corrected): moving 0x29 from prepare() to enable() is a no-op, because
  drm_atomic_bridge_chain_enable() runs the DSI bridge AFTER the panel
  bridge (log: panel reads at 12.9559, output_dsi_enable at 12.9561);
  and zeroing the fbdev scanout buffer does not change the static.
- Fix in #517 (usb476, built 06:01): nt35695_enable() now re-arms the
  panel from a known state against the LIVE video stream: display off ->
  sleep in -> sleep out -> unlock 0xF1/A5 -> 0x9D on -> re-push the 89-byte
  0x9E PPS -> unlock 0x5A -> 0x29 on -> 140 ms settle.  Every write
  retried 3x.  Logged as "fleur relock dsc done".
- First boot on #517: clean, relock completed at 13.43 s, no write
  failures, flip_done 0.  PPS bytes in the relock MUST stay in sync with
  the 0x9E entry of nt35695_init_cmds[].
- Open item: DCS readback still lies (0x53 and 0x0a both return 0x9d),
  so panel state cannot be verified remotely; visual check only.

## Dec-24: workspace cleanup, checkpoint `usbstatic1`, docs + repo

- Cleaned the lab bench: removed 1,119 superseded `boot-*.img` artifacts
  (kept only the new checkpoint), 469 `work/Image-*.gz` experiment kernels,
  30 `work/expdb*.img` dumps, QEMU/pstore scratch and `.bak` DTS/DTB copies.
  Workspace shrank 55 GB -> 33 GB.
- Promoted the known-good `boot-usb469b.img` (md5 baf26e04c47164510aad5353f2214a4f)
  to **`boot-usbstatic1.img`** (+ `-avb` pre-footer copy). New naming policy:
  `boot-usb<goal><n>.img` while a problem is active; drop the `usb` prefix when
  solved; reuse `usb` for the next goal.
- Exported the kernel changes to `patches/fleur-mainline-bringup.patch`
  (63 modified + 15 new files) and copied config/DTS/DTB into `configs/`.
- Wrote documentation from scratch: `README.md`, `docs/architecture.md`,
  `docs/modules.md`, `docs/deployment.md`, `docs/troubleshooting.md`,
  `docs/README.md`, `.env.example`, `.gitignore`.
- Initialised git at the workspace root and published docs/tooling/patch to
  GitHub (`gh repo create --source=. --push`). Firmware, ROM dumps, the kernel
  tree and device-unique `hwparam.json` are gitignored.

Open items unchanged: DSC static-on-boot (this checkpoint is the baseline),
GPU power-domain -110 / 300 MHz clock, CPU cpufreq, audio/camera/modem.
