#!/bin/bash
# Restore stock firmware from ROM using bounded fastboot commands.
set -u
IMG=/home/intrd/project/fleur/rom/fleur_global_images_OS1.0.9.0.TKEMIXM_13.0/images
fb() { printf '0\n' | timeout 300 sudo -S fastboot "$@" 2>&1 | tail -1; }
for p in \
  boot_a boot_b dtbo_a dtbo_b vbmeta_a vbmeta_b vbmeta_system_a vbmeta_system_b \
  vbmeta_vendor_a vbmeta_vendor_b lk_a lk_b gz_a gz_b tee_a tee_b sspm_a sspm_b \
  scp_a scp_b md1img_a md1img_b audio_dsp_a audio_dsp_b pi_img_a pi_img_b \
  spmfw_a spmfw_b logo_a logo_b; do
    part=${p%_*}
    file="$IMG/$part.img"
    [ -f "$file" ] || continue
    echo "flash $p <- $part.img"
    fb flash "$p" "$file"
done
echo "flash super"
fb flash super "$IMG/super.img"
echo "flash preloader"
fb flash preloader_a "$IMG/preloader_fleur.bin"
fb flash preloader_b "$IMG/preloader_fleur.bin"
echo "erase state"
for p in metadata misc userdata cust; do fb erase "$p"; done
echo "restore userdata image"
fb flash userdata "$IMG/userdata.img"
fb flash cust "$IMG/cust.img"
fb set_active a
fb reboot
echo done
