#!/usr/bin/env bash
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
eboot="$root/out/ps4/app/eboot.bin"
shadps4=${SHADPS4:-/home/nichlas/shadPS4/build-validation/shadps4}

if [[ ! -f "$eboot" ]]; then
  echo "Missing $eboot. Run \`bash scripts/build-ps4.sh\` first." >&2
  exit 1
fi

if [[ ! -x "$shadps4" ]]; then
  echo "shadPS4 binary not found at: $shadps4" >&2
  exit 1
fi

exec "$shadps4" -g "$eboot" "$@"
