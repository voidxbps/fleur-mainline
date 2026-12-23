#!/bin/bash
# Build boot image for fleure with DTB

set -e

KERNEL_DIR=~/project/fleur/kernel/mt6785-linux
OUTPUT=~/project/fleur/boot-fleur-test.img
INITRAMFS=~/project/fleur/initramfs.cpio.gz

# Paths
IMAGE=$KERNEL_DIR/arch/arm64/boot/Image
DTB=$KERNEL_DIR/arch/arm64/boot/dts/mediatek/mt6781-xiaomi-fleur.dtb

echo "Building boot image..."
echo "Kernel: $IMAGE"
echo "DTB: $DTB"
echo "Initramfs: $INITRAMFS"

# Verify files exist
for f in "$IMAGE" "$DTB" "$INITRAMFS"; do
    if [ ! -f "$f" ]; then
        echo "ERROR: Missing file: $f"
        exit 1
    fi
done

# Create boot image with header version 2 (includes DTB)
# Base address 0x40000000 matches stock boot image (MT6781 requirement)
~/project/fleur/sysroot/usr/bin/mkbootimg \
    --kernel "$IMAGE" \
    --ramdisk "$INITRAMFS" \
    --dtb "$DTB" \
    --header_version 2 \
    --pagesize 2048 \
    --base 0x40000000 \
    --kernel_offset 0x80000 \
    --ramdisk_offset 0x7c80000 \
    --dtb_offset 0xbc80000 \
    --tags_offset 0xbc80000 \
    --cmdline "bootopt=64S3,32N2,64N2 console=tty0 console=ttyS0,921600n1 root=/dev/ram rdinit=/init earlycon=uart8250,mmio32,0x11002000,115200n1 clk_ignore_unused pd_ignore_unused panic=10 watchdog.stop_on_reboot=0 loglevel=7 fbcon=font:TER16x32 ramoops.mem_address=0x4d010000 ramoops.mem_size=0xe0000 ramoops.record_size=0x40000 ramoops.console_size=0x40000 ramoops.pmsg_size=0x10000" \
    --board "fleur" \
    --output "$OUTPUT"

echo "Boot image created: $OUTPUT"
ls -lh "$OUTPUT"

# Stock and TWRP boot images carry an AVB footer at the end of the 64 MiB
# boot partition. Produce an unsigned-footer variant for fastboot testing.
AVB_OUTPUT="${OUTPUT%.img}-avb.img"
cp "$OUTPUT" "$AVB_OUTPUT"
python3 ~/project/fleur/tools/avbtool.py add_hash_footer \
    --image "$AVB_OUTPUT" \
    --partition_size 67108864 \
    --partition_name boot \
    --algorithm NONE
echo "AVB boot image created: $AVB_OUTPUT"
ls -lh "$AVB_OUTPUT"