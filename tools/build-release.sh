#!/usr/bin/env bash
# Native Debian 12 build, one clean workspace for each processor type.
set -euo pipefail
[[ -f /.dockerenv && -r /source/Makefile && -d /work && -x /opt/rust/bin/rustc ]]
# shellcheck source=/dev/null
source /etc/os-release
[[ $ID == debian && $VERSION_ID == 12 ]]
export DEBIAN_FRONTEND=noninteractive
asm=()
case $(uname -m) in
    x86_64) asm=(nasm) ;;
    aarch64) ;;
    *) exit 2 ;;
esac
apt-get update
apt-get install -y --no-install-recommends \
    ca-certificates curl build-essential clang libclang-dev pkg-config cmake ninja-build \
    python3 python3-jinja2 python3-mako python3-setuptools "${asm[@]}" xz-utils bzip2 file patchelf rpm libarchive-tools \
    zlib1g-dev libgif-dev libpng-dev libopenjp2-7-dev libwebp-dev libtiff-dev libopus-dev \
    libxcb1-dev libxcb-shm0-dev libxcb-shape0-dev libxcb-xfixes0-dev libxcb-keysyms1-dev \
    libva-dev libvulkan-dev libdrm-dev libwayland-dev libwayland-bin libpipewire-0.3-dev libpulse-dev \
    libmpv-dev libzbar-dev qt6-base-dev qt6-declarative-dev qt6-shadertools-dev libqt6opengl6-dev qt6-svg-dev
export PATH="/opt/rust/bin:$PATH" CARGO_HOME=/work/cargo CARGO_BUILD_JOBS=2 JOBS=2
export CARGO_PROFILE_RELEASE_CODEGEN_UNITS=2 PYTHONDONTWRITEBYTECODE=1
cd /work
mkdir project
cp -a /source/. project/
cd project
python3 tools/sources.py fetch /work/work /work/downloads
for manifest in Cargo.toml recorder/Cargo.toml text/Cargo.toml; do
    cargo fetch --locked --manifest-path "$manifest" --target "$(uname -m)-unknown-linux-gnu"
done
bash tools/native.sh /work/work
sdk=/work/work/sdk
(
    export FFMPEG_DIR=$sdk PKG_CONFIG_PATH=$sdk/lib/pkgconfig LD_LIBRARY_PATH=$sdk/lib
    make CHECK_DBUS=1
    make stage PREFIX=/usr DESTDIR="$PWD/build/package"
)
python3 tools/sources.py inventory /work/work /work/downloads /work/notices
python3 tools/package.py build/package/usr "$sdk" /work/notices /work/out
mkdir -p "/work/records/$(uname -m)"
cp /work/notices/{inventory.json,inputs.tar} "/work/records/$(uname -m)/"
