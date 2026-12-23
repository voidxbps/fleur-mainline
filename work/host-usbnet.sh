#!/bin/bash
# Host side of fleur USB ECM networking: find the ECM interface, give it
# 10.42.0.1/24, enable forwarding + NAT out the default interface.
# Re-run after every phone reboot (interface name is MAC-based).
set -u
SUDO="sudo -S"
echo 0 | $SUDO true 2>/dev/null || true

IFACE=$(ip -brief link | awk '$2=="DOWN" || $2=="UP" {print $1}' | grep -E '^enx' | head -1)
if [ -z "$IFACE" ]; then
    echo "ERROR: no enx* ECM interface found (phone gadget ECM up? check lsusb)" >&2
    exit 1
fi
echo "ECM interface: $IFACE"

echo 0 | $SUDO ip addr replace 10.42.0.1/24 dev "$IFACE"
echo 0 | $SUDO ip link set "$IFACE" up
echo 0 | $SUDO sysctl -qw net.ipv4.ip_forward=1

OUT=$(ip route show default | awk '{print $5; exit}')
echo "uplink: $OUT"
echo 0 | $SUDO nft delete table ip nat 2>/dev/null || true
echo 0 | $SUDO nft delete table ip filter 2>/dev/null || true
echo 0 | $SUDO nft add table ip nat
echo 0 | $SUDO nft add chain ip nat postrouting '{ type nat hook postrouting priority 100 ; }'
echo 0 | $SUDO nft add rule ip nat postrouting oifname "$OUT" masquerade
echo 0 | $SUDO nft add table ip filter
echo 0 | $SUDO nft add chain ip filter forward '{ type filter hook forward priority 0 ; policy drop ; }'
echo 0 | $SUDO nft add rule ip filter forward iifname "$IFACE" accept
echo 0 | $SUDO nft add rule ip filter forward oifname "$IFACE" ct state '{ established, related }' accept
echo "OK: $IFACE = 10.42.0.1/24, NAT via $OUT"
