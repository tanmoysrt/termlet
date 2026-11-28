#!/usr/bin/env bash
# Print target.sh: this folder packed into one script, for curl -fsSL <tiny-kvm>/target.sh | sudo bash.
set -euo pipefail
cd "$(dirname "$0")"
cat <<'HEAD'
#!/usr/bin/env bash
# tiny-kvm: install the serial console bridge on this computer.
set -euo pipefail
[ "$(id -u)" = 0 ] || { echo "Run it with sudo: curl -fsSL <address>/target.sh | sudo bash" >&2; exit 1; }
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
base64 -d <<'PAYLOAD' | tar -xz -C "$dir"
HEAD
tar -cz --owner=0 --group=0 --mtime=@0 console install.sh tiny-kvm-console.service tiny-kvm-getty.service selinux/tiny_kvm.pp | base64 -w 76
cat <<'TAIL'
PAYLOAD
bash "$dir/install.sh"
TAIL
