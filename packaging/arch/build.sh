#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Build only from the files in this checkout. No downloads or uploads.
set -euo pipefail
cd "$(dirname "$0")/../.."
out="$PWD/build/arch"
mkdir -p "$out"
version=$(sed -n 's/^pkgver=//p' packaging/arch/PKGBUILD.in)
prefix=fcitx5-typeless-$version
archive="$out/$prefix.tar.gz"
tar --sort=name --mtime=@0 --owner=0 --group=0 --transform="s,^,$prefix/," \
  -czf "$archive" LICENSE CMakeLists.txt src/voice.cpp data/*.conf tests/session.sh tests/integration.py
digest=$(sha256sum < "$archive")
sed "s/@SHA256@/${digest%% *}/" packaging/arch/PKGBUILD.in > "$out/PKGBUILD"
cd "$out"
makepkg --cleanbuild --force
