#!/usr/bin/env bash
# Package the already tested files from a full /usr staging installation.
set -euo pipefail
if (( $# != 2 )); then
    echo 'Usage: bash packaging/arch/build.sh STAGED_ROOT NEW_OUTPUT_DIRECTORY' >&2
    exit 2
fi
here=$(cd "$(dirname "$0")" && pwd)
payload=$(realpath -e "$1")
grep -Fxq 'Exec="/usr/bin/solar-capture"' "$payload/usr/share/applications/org.lunarsolar.Solar.Capture.desktop" ||
    { echo 'The staged capture launcher must reference /usr/bin/solar-capture.' >&2; exit 1; }
version=$(python3 -c 'import sys, tomllib
with open(sys.argv[1], "rb") as f:
    print(tomllib.load(f)["package"]["version"])' "$here/../../Cargo.toml")
[[ $version =~ ^[0-9]+[.][0-9]+[.][0-9]+$ ]]
mkdir -- "$2"
cd "$2"
dest=$PWD
mkdir recipe
cd recipe
bsdtar -cf payload.tar -C "$payload" usr
hash=$(sha256sum payload.tar)
sed -e "s/@VERSION@/$version/g" -e "s/@PAYLOAD_SHA256@/${hash%% *}/g" "$here/PKGBUILD.in" > PKGBUILD
PKGDEST="$dest" SRCDEST="$PWD" BUILDDIR="$PWD" PKGEXT=.pkg.tar.zst makepkg --clean --nosign
cd "$dest"
packages=(*.pkg.tar.zst)
[[ ${#packages[@]} == 8 ]]
sha256sum "${packages[@]}" > SHA256SUMS
sha256sum --check SHA256SUMS
