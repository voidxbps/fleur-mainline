#!/bin/bash
# Bounded fastboot/adb helper: never block forever waiting for a device.
set -uo pipefail

fb() { printf '0\n' | timeout 25 sudo -S fastboot "$@" 2>&1; }
adbx() { timeout 15 adb "$@" 2>&1; }

wait_fastboot() {
    for i in $(seq 1 12); do
        if fb devices | grep -q fastboot; then return 0; fi
        sleep 2
    done
    echo "ERROR: no fastboot device after 24s" >&2
    return 1
}

wait_adb() {
    local pattern="${1:-device}"
    for i in $(seq 1 20); do
        if adbx devices | grep -q "$pattern"; then return 0; fi
        sleep 2
    done
    echo "ERROR: no adb ($pattern) after 40s" >&2
    return 1
}

to_bootloader() {
    if wait_adb recovery >/dev/null 2>&1 || wait_adb device >/dev/null 2>&1; then
        adbx reboot bootloader >/dev/null 2>&1
    fi
    wait_fastboot
}

flash_boot_a() {
    local img="$1"
    to_bootloader || return 1
    fb reboot-bootloader >/dev/null 2>&1
    wait_fastboot || return 1
    fb flash boot_a "$img" || return 1
    fb set_active a || return 1
    fb reboot || return 1
    echo "flashed $img to boot_a, rebooting"
}

case "${1:-}" in
    flash) flash_boot_a "$2" ;;
    bootloader) to_bootloader && echo "in fastboot" ;;
    state)
        echo "adb:"; adbx devices | head -3
        echo "fastboot:"; fb devices | tail -2
        ;;
    erase) to_bootloader && fb erase "$2" ;;
    *) echo "usage: $0 flash IMG | bootloader | state | erase PART" ;;
esac
