#!/bin/bash
# Pack a USB bring-up test boot image using the exact header parameters
# of the verified-good boot-v2clean.img (see unpack_bootimg info):
#   base 0x40000000, offsets 0x80000/0x7c80000/0xbc80000, tags 0xbc80000,
#   header v2, page 2048, os 12.0.0 / 2024-12, no board/product name,
#   stock cmdline bootopt=64S3,32N2,64N2 buildvariant=user
# Kernel carries the embedded initramfs, so the external ramdisk is the
# 50-byte empty cpio (work/empty.cpio.gz), exactly as in v2clean.
set -euo pipefail
cd "$(dirname "$0")/.."
TAG="${1:-usb1}"
KERNEL=kernel/mt6785-linux/arch/arm64/boot/Image
# The DTB in use is the stock-derived one (stock-musb13.dts), NOT the
# mainline mt6781-xiaomi-fleur.dts (which has never booted on hardware).
# DTB env var overrides for special builds (e.g. the ramoops variant,
# which captures a console tail across a hang via pstore).
DTB="${DTB:-work/stock-musb13-sfb.dtb}"
OUT="boot-${TAG}.img"

gzip -c "$KERNEL" > "/tmp/Image-${TAG}.gz"
sysroot/usr/bin/mkbootimg \
    --kernel "/tmp/Image-${TAG}.gz" \
    --ramdisk work/empty.cpio.gz \
    --dtb "$DTB" \
    --header_version 2 \
    --pagesize 2048 \
    --base 0x40000000 \
    --kernel_offset 0x80000 \
    --ramdisk_offset 0x7c80000 \
    --dtb_offset 0xbc80000 \
    --tags_offset 0xbc80000 \
    --os_version 12.0.0 \
    --os_patch_level 2024-12 \
    --cmdline "bootopt=64S3,32N2,64N2 buildvariant=user" \
    --output "${OUT%.img}-avb.img"
cp "${OUT%.img}-avb.img" "$OUT"
python3 tools/avbtool.py add_hash_footer \
    --image "$OUT" \
    --partition_size 67108864 \
    --partition_name boot \
    --algorithm NONE
ls -lh "$OUT" "${OUT%.img}-avb.img"
md5sum "$OUT" "${OUT%.img}-avb.img"
