#!/bin/bash
# Reboot the connected fleur device into the bootloader (fastboot mode).
# Works from Arch/ADB, TWRP recovery, or if already in fastboot.
# Arch adbd ignores the adb reboot service, so Arch needs the on-device
# RESTART2 helper; TWRP adbd implements the reboot service directly.
set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
HELPER_HOST="$SCRIPT_DIR/reboot-bootloader"
HELPER_DEV="/usr/local/bin/fleur-reboot-bootloader"
EXPECT_SIZE=$(stat -c%s "$HELPER_HOST" 2>/dev/null || echo 70760)

fb_serial() {
    fastboot devices 2>/dev/null | awk 'NR==1{print $1; exit}'
}

# Print "serial:state" of first adb device in device/recovery state.
adb_find() {
    adb devices 2>/dev/null | awk 'NR>1 && ($2=="device" || $2=="recovery" || $2=="sideload"){print $1":"$2; exit}'
}

wait_fastboot() {
    local tries="${1:-30}" i
    for i in $(seq 1 "$tries"); do
        if [ -n "$(fb_serial)" ]; then
            return 0
        fi
        sleep 1
    done
    return 1
}

# Already in fastboot?
if [ -n "$(fb_serial)" ]; then
    echo "OK: $(fb_serial) already in fastboot"
    exit 0
fi

# Poll for an adb window (device may be boot-looping: windows recur).
echo "waiting for adb device..."
ENTRY=""
for i in $(seq 1 90); do
    ENTRY=$(adb_find)
    [ -n "$ENTRY" ] && break
    if [ -n "$(fb_serial)" ]; then
        echo "OK: $(fb_serial) already in fastboot"
        exit 0
    fi
    sleep 1
done
if [ -z "$ENTRY" ]; then
    echo "ERROR: no adb device found within 90s (check USB cable)" >&2
    exit 1
fi
SERIAL="${ENTRY%%:*}"
STATE="${ENTRY##*:}"
echo "adb device $SERIAL (state=$STATE)"

if [ "$STATE" = "recovery" ] || [ "$STATE" = "sideload" ]; then
    echo "TWRP/recovery: adb reboot bootloader"
    adb -s "$SERIAL" reboot bootloader 2>/dev/null || true
    if wait_fastboot 30; then
        echo "OK: $(fb_serial) is in fastboot (bootloader) mode"
        exit 0
    fi
    echo "ERROR: fastboot did not appear after adb reboot" >&2
    exit 1
fi

# Arch: RESTART2 helper (kernel records bootloader reason in RTC/WDT
# registers, then watchdog-bite reset -> LK enters fastboot).
# Helper lives on tmpfs (/run): works even when rootfs is read-only.
HELPER_DEV="/run/reboot-bootloader"
for attempt in 1 2 3; do
    echo "attempt $attempt: push + run RESTART2 helper..."
    timeout 20 adb -s "$SERIAL" push "$HELPER_HOST" "$HELPER_DEV" >/dev/null 2>&1 || true
    timeout 15 adb -s "$SERIAL" shell "chmod 755 $HELPER_DEV; sync; $HELPER_DEV" >/dev/null 2>&1 || true
    if wait_fastboot 60; then
        echo "OK: $(fb_serial) is in fastboot (bootloader) mode"
        exit 0
    fi
    echo "attempt $attempt: fastboot not seen, waiting for next adb window..."
    ENTRY=""
    for i in $(seq 1 60); do
        ENTRY=$(adb_find)
        [ -n "$ENTRY" ] && break
        if [ -n "$(fb_serial)" ]; then
            echo "OK: $(fb_serial) is in fastboot (bootloader) mode"
            exit 0
        fi
        sleep 1
    done
    [ -n "$ENTRY" ] || break
    SERIAL="${ENTRY%%:*}"
    STATE="${ENTRY##*:}"
    if [ "$STATE" = "recovery" ] || [ "$STATE" = "sideload" ]; then
        echo "recovery window: adb reboot bootloader"
        adb -s "$SERIAL" reboot bootloader 2>/dev/null || true
        if wait_fastboot 30; then
            echo "OK: $(fb_serial) is in fastboot (bootloader) mode"
            exit 0
        fi
        break
    fi
done

echo "ERROR: timed out waiting for fastboot device" >&2
exit 1
