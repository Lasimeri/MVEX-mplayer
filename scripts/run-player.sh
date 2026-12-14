#!/usr/bin/env bash
set -euo pipefail

ROOT="/media/1TB-NVMe/MVEX-mplayer"
PHI_SOCK="/run/user/1000/phictl/control.sock"
KNC_REMOTE="/tmp/mvex-mplayer/mvex-mplayer-knc"

# Ensure the pure 512-bit MVEX KNC daemon is running on Xeon Phi 7120A
if ! phi run sh -c 'pidof mvex-mplayer-knc >/dev/null 2>&1'; then
    phi run mkdir -p /tmp/mvex-mplayer
    phictl put --socket "$PHI_SOCK" "$ROOT/build/mvex-mplayer-knc" "$KNC_REMOTE" --mode 0755
    phi run sh -c "$KNC_REMOTE >/tmp/mvex-mplayer/knc.log 2>&1 </dev/null & sleep 0.4"
fi

cleanup_knc() {
    "$ROOT/ui/target/release/mvex-mplayer-ui" --shutdown-card >/dev/null 2>&1 || true
    sleep 0.3
    phi run sh -c 'p=$(pidof mvex-mplayer-knc 2>/dev/null || true); [ -n "$p" ] && kill -TERM $p 2>/dev/null || true' >/dev/null 2>&1 || true
}
trap cleanup_knc EXIT INT TERM

export WAYLAND_DISPLAY="${WAYLAND_DISPLAY:-wayland-1}"
export DISPLAY="${DISPLAY:-:0}"
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/1000}"

"$ROOT/ui/target/release/mvex-mplayer-ui" "$@"
