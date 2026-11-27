#!/usr/bin/env bash
# Install the tiny-kvm serial console on the target: sudo ./install.sh
set -euo pipefail
cd "$(dirname "$0")"

command -v python3 >/dev/null || { echo "python3 is missing" >&2; exit 1; }

# A getty directly on the port would reset the board.
systemctl disable --now serial-getty@ttyUSB0.service 2>/dev/null || true
systemctl stop tiny-kvm-console.service 2>/dev/null || true

install -D -m 755 console /usr/local/lib/tiny-kvm/console
install -m 644 tiny-kvm-console.service tiny-kvm-getty.service /etc/systemd/system/
if command -v selinuxenabled >/dev/null && selinuxenabled; then
  semodule -i selinux/tiny_kvm.pp
fi

systemctl daemon-reload
systemctl enable tiny-kvm-getty.service
systemctl enable --now tiny-kvm-console.service
echo "bridge: $(systemctl is-active tiny-kvm-console.service), login prompt: $(systemctl is-active tiny-kvm-getty.service)"
