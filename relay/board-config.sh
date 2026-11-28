#!/bin/bash
# Writes remote_secret.h: the relay address and token that the firmware uses when none are saved
# on the board. The file is gitignored. Run it after `wrangler deploy` and before flashing.
# usage: relay/board-config.sh tiny-kvm-relay.<account>.workers.dev
set -euo pipefail
cd "$(dirname "$0")"
host=${1:?give the relay host, as wrangler deploy prints it}
[ -s .board-token ] || { echo "relay/.board-token is missing"; exit 1; }
umask 077
printf '#pragma once\n#define RELAY_HOST "%s"\n#define RELAY_TOKEN "%s"\n' "$host" "$(tr -d '\n' < .board-token)" > ../remote_secret.h
echo "wrote remote_secret.h for $host"
