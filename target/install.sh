#!/usr/bin/env bash
# Install the termlet serial console on the target: sudo ./install.sh
# The board also serves a one-file copy of this folder: curl -fsSL <termlet>/target.sh | sudo bash
set -euo pipefail
cd "$(dirname "$0")"

command -v python3 >/dev/null || { echo "python3 is missing" >&2; exit 1; }

# A getty directly on the port would reset the board.
systemctl disable --now serial-getty@ttyUSB0.service 2>/dev/null || true
systemctl stop termlet-console.service 2>/dev/null || true

install -D -m 755 console /usr/local/lib/termlet/console
install -m 644 termlet-console.service termlet-getty.service /etc/systemd/system/
if command -v selinuxenabled >/dev/null && selinuxenabled; then
  semodule -i selinux/termlet.pp
fi

# Wake-on-LAN: let the network cards wake this computer. termlet only sends the packet when the
# owner turns it on in the console. Wired also needs Wake on LAN on in the BIOS.
if command -v nmcli >/dev/null; then
  nmcli -t -f NAME,TYPE connection show | while IFS=: read -r name type; do
    case "$type" in
      802-3-ethernet) nmcli connection modify "$name" 802-3-ethernet.wake-on-lan magic || true ;;
      802-11-wireless) nmcli connection modify "$name" 802-11-wireless.wake-on-wlan magic || true ;;
    esac
  done
fi

systemctl daemon-reload
systemctl enable termlet-getty.service
systemctl enable --now termlet-console.service
echo "bridge: $(systemctl is-active termlet-console.service), login prompt: $(systemctl is-active termlet-getty.service)"
