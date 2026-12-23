#!/bin/sh
# Add CDC-ECM ethernet function to the existing ADB gadget and rebind.
# Designed to survive adb disconnecting during the unbind step.
exec >/tmp/usb-ecm-setup.log 2>&1
set -x
G=/sys/kernel/config/usb_gadget/g1
UDC=musb-hdrc.1.auto
sleep 1
echo "" > $G/UDC
sleep 1
mkdir -p $G/functions/ecm.usb0
ln -sf functions/ecm.usb0 $G/configs/c.1
echo $UDC > $G/UDC
sleep 1
ip link set usb0 up 2>/dev/null || ip link set eth0 up 2>/dev/null || true
ip addr add 10.42.0.2/24 dev usb0 2>/dev/null || ip addr add 10.42.0.2/24 dev eth0 2>/dev/null || true
ip route add default via 10.42.0.1 2>/dev/null || true
echo done
ip -brief link
