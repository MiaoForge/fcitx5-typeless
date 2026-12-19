#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d /tmp/voice-test.XXXXXXXX)
trap 'rm -rf -- "$tmp"' EXIT
export HOME="$tmp" XDG_CONFIG_HOME="$tmp/config" XDG_DATA_HOME="$tmp/data"
export XDG_RUNTIME_DIR="$tmp/run" XDG_CACHE_HOME="$tmp/cache"
unset DISPLAY WAYLAND_DISPLAY FCITX_ADDON_DIRS FCITX_CONFIG_DIRS FCITX_DATA_DIRS PYTHONOPTIMIZE
mkdir -p "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME/fcitx5" "$XDG_DATA_HOME/fcitx5/"{addon,inputmethod}
chmod 700 "$XDG_RUNTIME_DIR"
cp "$1" "$tmp/voice.so"
sed "s|^Library=.*|Library=$tmp/voice|" data/TypelessVoiceIME.conf > "$XDG_DATA_HOME/fcitx5/addon/TypelessVoiceIME.conf"
cp data/typeless-voice.conf "$XDG_DATA_HOME/fcitx5/inputmethod/"
cat > "$XDG_CONFIG_HOME/fcitx5/profile" <<'PROFILE'
[Groups/0]
Name=Test
Default Layout=us
DefaultIM=keyboard-de

[Groups/0/Items/0]
Name=keyboard-us

[Groups/0/Items/1]
Name=keyboard-de

[Groups/0/Items/2]
Name=typeless-voice

[GroupOrder]
0=Test
PROFILE
dbus-run-session -- bash -eu -c '
fcitx5 -D -k --disable=all --enable=keyboard,dbus,dbusfrontend,TypelessVoiceIME &
pid=$!
cleanup() {
    fcitx5-remote --check -e || kill "$pid" || true
    wait "$pid" || true
}
trap cleanup EXIT
for i in {1..100}; do
    fcitx5-remote --check && break
    sleep 0.05
done
"$1" tests/integration.py "$2"
' -- "$2" "$3"
