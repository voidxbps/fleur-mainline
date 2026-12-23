# fleur — Troubleshooting Guide

Field notes from the bring-up journal (`docs/boot-debug-status.md`). Each entry
lists the symptom, the root cause found, and the fix/check.

## 1. Boot / flashing

| Symptom | Cause | Fix |
|---|---|---|
| Reboot loop / fastboot after flashing | broken kernel, DTB or AVB | verify `boot_a` image; re-flash known-good `boot-usbstatic1.img`; keep slot b TWRP |
| Image boots on slot b but not slot a (or vice versa) | slot b has an unrelated Android-boot failure | test kernels only on **slot a** |
| Device boots Android MTP instead of our kernel | flash landed on wrong slot / wrong partition | `fastboot flash boot_a <img>` + `set_active a` |
| Boot hangs before any output | mainline kernel / DTB mismatch, wrong base addresses | compare boot header (base `0x40000000`, offsets `0x80000/0x7c80000/0xbc80000`, header v2, page 2048) |
| Phone stuck in fastboot | previous image unbootable | flash good checkpoint via fastboot |
| Need to reboot to bootloader from Arch | `adb reboot bootloader` is ignored by Arch adbd | use `./work/reboot-to-bootloader.sh` (RESTART2 + watchdog) |
| Phone powered off, won't wake on RTC alarm | RTC wakealarm not armed in firmware path | press power button; cold boot needed after SPM state change |

`bootopt=64S3,32N2,64N2 buildvariant=user` is the required cmdline;
`watchdog.stop_on_reboot=0` only for debug builds.

## 2. Display (DSC panel)

The display pipeline runs `OVL0_2L → RDMA0 → COLOR0 → CCORR0 → AAL0 → GAMMA0 →
POSTMASK0 → DITHER0 → DSC_WRAP0 → DSI0`. The panel
(`dsi_panel_k7s_38_0c_0a_video`) is **DSC-only** and works only if every
register in `docs/fleur-display-dsc.md` matches.

| Symptom | Cause |
|---|---|
| Screen black, no backlight | panel never initialised (wrong LCM table / panel driver not bound) |
| Panel lit, static/snow, fb writes do nothing | DSC off at panel or no DSC encoder in path |
| Static on boot (sometimes after N clean reboots) | DSC lock race against the live video stream → deterministic re-lock in `nt35695_enable()` (display off → sleep in/out → `0xF1` unlock → `0x9D 0x01` → re-push 89-byte `0x9E` PPS → `0x29` → 140 ms) |
| Garbled / shifted / colour-rotated text | DSC encoder/panel PPS mismatch |
| Image but wrong colours | `PS_SEL` or custom header wrong (`PSCTRL=0x2c050438`, PS_SEL=5, header 0xB) |
| Panel lights then goes dark | link rate wrong — must be **fixed 1100 Mbps/lane**, not pixelclock×bpp/lanes |
| RDMA FIFO full / OVL never completes a frame | MMSYS routing wrong (must use MT8186-class offsets `0xF04..0xF38`, not MT6785) |
| DSI BUFFER_UNDERRUN | DSI starved: upstream not producing or `SIZE_CON`/PS_WC wrong (`SIZE_CON=0x09600168`, width field 360) |

Checks:
- `cat /sys/kernel/debug/dri/0/*` and DSI register reads with `peek`
  (`peek 0x1401301c 1`).
- Panel DCS readback is unreliable (`0x0A`/`0x53` both return `0x9D`) →
  verify visually.
- Console is deliberately left on `tty0` so kernel logs render over the panel
  (proves DSC bit accuracy).

## 3. GPU / Panfrost

| Symptom | Cause | Fix |
|---|---|---|
| GPU jobs never complete / wedges | EMI MPU region not programmed | `mtk-emimpu-fleur` sets the EMI MPU |
| `power-controller ... failed to power on domain: -110` at ~1.17 s → `mali deferred probe pending` | power-domain `domain@0` generic power sequence; ATF SPM init not completing on warm boots | check after cold boot; give domain 0 the fleur pwrseq or tolerate initial failure (KEEP_DEFAULT_OFF) |
| GPU pinned at 300 MHz | OPP table missing + topckgen bug | OPP table 300–950 MHz + MT6781 topckgen map |
| Bootloop with OPP table (usb469) | MT6785 topckgen map + MFG mux notifier writes camera timing muxes, hangs SoC | fixed in `clk-mt6785-top.c`: `CK_CFG_0=0x40`, MFG update bit 2, notifier removed |
| Panfrost runtime suspend hangs | MT6781 sensitive | runtime suspend is **forbidden** (`panfrost_drv.c`) — do not enable |
| Rendering works but Plasma slow | 300 MHz clock, dmesg flood | clock fix + `CONFIG_DYNAMIC_DEBUG` hot-path logs gated by `fleur_debug_log` |
| Log file growing huge / boot slow | `fleur-stage-submit.log` per-line `vfs_fsync()` | `panfrost.fleur_debug_log=0` (default) disables stage logging |

Device/driver debug: enable with
`echo 'file panfrost* +p' > /sys/kernel/debug/dynamic_debug/control`.

## 4. CPU / power

| Symptom | Cause | Fix |
|---|---|---|
| Only 1 of 8 CPUs online | missing PSCI node in DTS | add `psci { compatible = "arm,psci-1.0"; method = "smc"; };` |
| CPU freq driver absent | separate OPP class issue | open item |
| Power key does nothing | wrong PMIC interrupt | PMIC INT is **EINT 144 = GPIO202** (`interrupts = <0x90 0x04>`); `pmic_keys` must be a direct child of `mt6358-pmic` |
| `mt6358-keys: Failed to locate of_node [id: -1]` | keys not a direct child | fix DT nesting |
| `mt6358-sound: Failed to locate of_node` | harmless (no sound child) | ignore |

## 5. Touch

| Symptom | Cause | Fix |
|---|---|---|
| Touch dead after driver unbind | bitbang I2C bus wedged (SDA/SCL stuck low), MTK paris pinctrl lacks open-drain recovery | **reboot only**; never `echo unbind` on a live panel |
| Spurious warnings | lift frame `4a f8 0a f8 00 00` handled after range check | handle UP before range check (fixed) |
| No events in compositor | EINT 15 / irq 30 misrouted | check `/proc/interrupts`, `input1 = ft3418_ts` |

## 6. Storage / USB / networking

| Symptom | Cause | Fix |
|---|---|---|
| UFS completion stalls | vendor UFS completion issue | `ufshcd.c` fixes in tree |
| ADB disappears during USB reconfiguration | gadget unbind | `usb-ecm-setup.sh` rebinds by itself using `musb-hdrc.1.0.auto` |
| No ECM network interface on host | interface name is MAC-based | `host-usbnet.sh` picks first `enx*`; re-run after reboot |
| ADB over USB fails entirely | gadget config / MUSB | verified working since kernel #108 (`docs/boot-debug-status.md`) |

## 7. Recovery matrix

| State | Action |
|---|---|
| ADB works | `./work/reboot-to-bootloader.sh` → `fastboot flash boot_a boot-usbstatic1.img` |
| TWRP (slot b) | reboot to recovery, flash/restore from backups |
| Fastboot only | flash `boot-usbstatic1.img` to `boot_a`, `set_active a` |
| BootROM / preloader | `mtkclient` + `backup-fleur/` partitions, or `./work/restore-stock.sh` |
| Full stock restore | `rom/fleur_global_images_OS1.0.9.0.TKEMIXM_13.0/images` via `work/restore-stock.sh` |

## 8. Known open issues (as of checkpoint `usbstatic1`)

1. Panel static on boot — DSC lock race; `usbstatic1` is the baseline before a
   deterministic re-lock fix.
2. GPU power-domain `-110` on warm boots after the ATF SPM state changed
   (cold boot required); clock 300 MHz until verified.
3. No CPU cpufreq.
4. Audio (SIA81xx/FS16XX + MT6370 codec), cameras, modem, fingerprint not
   integrated yet.
5. Panel DCS readback unreliable (visual verification only).
