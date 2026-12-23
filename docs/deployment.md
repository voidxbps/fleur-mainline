# fleur — Build, Deployment and Checkpoints

End-to-end workflow: host prerequisites → kernel build → pack → flash →
verify → restore → checkpoint policy.

## 1. Host prerequisites

Target host: Debian 13 (x86_64) with an unlocked `fleur` phone connected over
USB.

```sh
# Cross toolchain (LLVM 19)
apt-get install -y clang-19 lld-19 llvm-19 bc bison flex libssl-dev libelf-dev \
                   cpio gzip python3 qemu-system-arm adb fastboot

# Or the local copies saved in the workspace:
#   debs/                host .debs (bc, bison, busybox-static, cpio, dropbear,
#                         flex, libelf-dev, libssl-dev, libusb, lld, mkbootimg)
#   sysroot/usr/bin/     prebuilt mkbootimg, unpack_bootimg, busybox, lld
```

| Requirement | Notes |
|---|---|
| `kernel/mt6785-linux` | mainline fork, branch `fleur` (remote `kalpakprod/mt6785-linux`) |
| `sysroot/usr/bin/mkbootimg` | boot image header v2 builder |
| `tools/avbtool.py` | AVB footer (algorithm NONE) |
| adb / fastboot | `adb` in `/usr/local/bin`, `fastboot` in `/usr/local/bin` |
| Device in slot a | Slot b stays TWRP 3.7.1 |

Environment variables used by scripts (see `.env.example`):
- `DTB` — override DTB for `work/pack-usb-test.sh` (default `work/stock-musb13-sfb.dtb`).
- `PATH` — must include LLVM 19 (`/usr/lib/llvm-19/bin`).
- `SUDO` — used by `fb.sh`/`host-usbnet.sh` (default `sudo -S`, password piped as `0`).

## 2. Linux kernel build

```sh
cd kernel/mt6785-linux

# Use the fleur config (already .config in tree)
cp configs/mt6781-fleur.config .config     # only if you reset it

PATH=/usr/lib/llvm-19/bin:$PATH \
  make LLVM=1 ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- \
       olddefconfig
PATH=/usr/lib/llvm-19/bin:$PATH \
  make LLVM=1 ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- \
       -j$(nproc) Image
```

Output: `arch/arm64/boot/Image` (≈ 13.7 MB gzipped).

> Optional: build the mainline DTS DTB (not used by the current packer):
> ```sh
> make LLVM=1 ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- \
>   arch/arm64/boot/dts/mediatek/mt6781-xiaomi-fleur.dtb
> ```

### Rebuilding from the patch alone

If the kernel tree is lost/re-cloned:

```sh
git clone https://github.com/kalpakprod/mt6785-linux.git -b fleur kernel/mt6785-linux
cd kernel/mt6785-linux
git apply /path/to/patches/fleur-mainline-bringup.patch
```

## 3. Pack the boot image

```sh
cd /mnt/project/fleur
./work/pack-usb-test.sh usbstatic1
# -> boot-usbstatic1.img       (64 MiB, AVB footer)
# -> boot-usbstatic1-avb.img   (13.9 MiB pre-footer)
```

Options:
- `DTB=work/other.dtb ./work/pack-usb-test.sh <tag>` to override the DTB.
- The script always packs from `kernel/mt6785-linux/arch/arm64/boot/Image`.

Manual equivalent (see `build-boot-image.sh` for the legacy variant):

```sh
gzip -c kernel/mt6785-linux/arch/arm64/boot/Image > /tmp/Image-<tag>.gz
sysroot/usr/bin/mkbootimg --kernel /tmp/Image-<tag>.gz \
  --ramdisk work/empty.cpio.gz --dtb work/stock-musb13-sfb.dtb \
  --header_version 2 --pagesize 2048 --base 0x40000000 \
  --kernel_offset 0x80000 --ramdisk_offset 0x7c80000 \
  --dtb_offset 0xbc80000 --tags_offset 0xbc80000 \
  --os_version 12.0.0 --os_patch_level 2024-12 \
  --cmdline "bootopt=64S3,32N2,64N2 buildvariant=user" \
  --output boot-<tag>.img
python3 tools/avbtool.py add_hash_footer --image boot-<tag>.img \
  --partition_size 67108864 --partition_name boot --algorithm NONE
```

## 4. Flash

The device must be in fastboot. Use the helper — **never**
`adb reboot bootloader` on Arch (adbd ignores it):

```sh
cd /mnt/project/fleur
./work/reboot-to-bootloader.sh

sudo -S fastboot flash boot_a boot-<tag>.img <<< "0"
sudo -S fastboot set_active a <<< "0"
sudo -S fastboot reboot <<< "0"
```

Or use the bounded wrapper:

```sh
./work/fb.sh flash boot-usbstatic1.img
```

Timing: boot to ADB takes ~25–45 s; first Plasma start can take ~70 s.
`slot b` is TWRP and is never overwritten by test kernels.

### Verify boot

```sh
adb wait-for-device
adb shell 'dmesg | grep -E "Linux version|psci|DRM|panfrost|fleur"'
adb shell 'cat /sys/devices/system/cpu/online'       # expect 0-7
adb shell 'ls /dev/dri'                              # card0
adb shell 'cat /sys/kernel/debug/clk/mfg_bg3d/clk_rate'
```

Boot logs / crash capture:
- `dmesg`
- pstore: `/sys/fs/pstore`
- RAM console: `/proc/last_kmsg`
- expdb partition dump (`backup-fleur/expdb.img`, `work` dumps removed)

## 5. USB networking (optional)

On device (Arch):
```sh
adb push work/usb-ecm-setup.sh /tmp/ && adb shell 'sh /tmp/usb-ecm-setup.sh'
```
On host:
```sh
./work/host-usbnet.sh           # 10.42.0.1/24 + NAT via default uplink
adb shell 'ip addr show usb0'   # phone should be 10.42.0.2/24
```

## 6. Restore stock firmware

Full stock ROM images live in `rom/fleur_global_images_OS1.0.9.0.TKEMIXM_13.0/images`.
Partition backups are in `backup-fleur/`.

```sh
./work/restore-stock.sh    # flashes all partitions, reboots slot a
```

For low-level BootROM recovery use `mtkclient` (`mtk-venv`).

## 7. Checkpoint policy

Checkpoint boot images are named:

```
boot-<state><n>.img          e.g. boot-usbstatic1.img
```

- `usb` marks the **current active problem/experiment**.
- `<state>` is the problem being fixed (`static` = DSC static-on-boot).
- Once the problem is solved, the `usb` prefix is dropped and the name becomes
  the permanent baseline (e.g. `boot-static1.img`), freeing `usb` for the next
  goal (`boot-usb<goal><n>.img`).
- Current checkpoint: **`boot-usbstatic1.img`** = previous known-good
  `boot-usb469b.img` (8 CPUs, quiet boot, 25 s, GPU clock fix pending, power
  domain known issue). MD5 `baf26e04c47164510aad5353f2214a4f`.
- Old experiment images `boot-usb1…usb485` and `work/Image-*.gz` were removed
  during the cleanup; the history lives in `docs/boot-debug-status.md`.

## 8. Publishing this repository

The repository is text-only (no images, no kernel tree). `.gitignore`
excludes firmware, dumps, build outputs, caches, venvs, device-unique data.

```sh
gh auth status
git init
git add .
git status            # verify nothing sensitive / huge is staged
git commit -m "fleur mainline bring-up: docs, tooling, kernel patch"
gh repo create fleur-mainline --source=. --push --private
```

`.env.example` documents the only tunables (DTB override, PATH hints). There
are no secrets required to run the workflow; the device-unique
`backup-fleur/hwparam.json` is ignored.
