#!/usr/bin/env bash
# Run after unpacking the checked sources. Only the two workers use this prefix.
set -euo pipefail
cd "${1:?source directory}"
prefix=$PWD/sdk
export PKG_CONFIG_PATH="$prefix/lib/pkgconfig"
export CMAKE_PREFIX_PATH="$prefix"
export LD_LIBRARY_PATH="$prefix/lib"
export CFLAGS="-ffile-prefix-map=$PWD=/vendor"
export CXXFLAGS="$CFLAGS"
export PATH="$prefix/bin:$PATH"

build_cmake() {
    local src=$1
    shift
    cmake -G Ninja -S "$src" -B "$src/out" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON "$@"
    cmake --build "$src/out" -j2
    cmake --install "$src/out"
}

(cd x264 && ./configure --prefix="$prefix" --enable-shared --disable-cli --bit-depth=8 && make -j2 install)
build_cmake x265/source -DENABLE_CLI=OFF
build_cmake svt-av1 -DBUILD_APPS=OFF -DEXCLUDE_HASH=ON -DSVT_AV1_LTO=OFF
make -C openh264 -j2 PREFIX="$prefix" install-shared
build_cmake libjpeg-turbo -DENABLE_STATIC=OFF -DWITH_TURBOJPEG=OFF
build_cmake leptonlib -DBUILD_SHARED_LIBS=ON -DSTRICT_CONF=ON
# This SDK is shared only. Drop the broken static dependencies (CMake names, not .pc names).
sed -i "/^Requires.private:/d" "$prefix/lib/pkgconfig/lept.pc"
build_cmake tesseract -DBUILD_SHARED_LIBS=ON -DBUILD_TRAINING_TOOLS=OFF -DENABLE_NATIVE=OFF \
    -DENABLE_NINJA_POOL=OFF -DDISABLE_ARCHIVE=ON -DDISABLE_CURL=ON -DGRAPHICS_DISABLED=ON

# Provide the compiler for Vulkan filters as well as libplacebo's runtime shaders.
build_cmake glslang -DENABLE_OPT=OFF -DENABLE_HLSL=OFF -DGLSLANG_TESTS=OFF -DENABLE_SPVREMAPPER=OFF
make -C nv-codec-headers PREFIX="$prefix" install
cp -R Vulkan-Headers/include/. "$prefix/include"
cp -R fast_float/include/. "$prefix/include"
export CFLAGS="$CFLAGS -I$prefix/include"
export CXXFLAGS="$CFLAGS"
export LDFLAGS="-L$prefix/lib"
export LIBRARY_PATH="$prefix/lib"
python3 meson/meson.py setup libplacebo/out libplacebo --prefix="$prefix" --libdir=lib --buildtype=release \
    --wrap-mode=nodownload -Ddemos=false -Dauto_features=disabled -Dvulkan=enabled \
    -Dvulkan-registry="$PWD/Vulkan-Headers/registry/vk.xml" -Dglslang=enabled \
    -Dvulkan-sdk="$prefix" -Dprefer_static=true
ninja -C libplacebo/out -j2 install

cd ffmpeg
encoders=(aac libopus libopenh264 libx264 libx265 libsvtav1 {h264,hevc,av1}_{vaapi,nvenc,vulkan})
filters=(scale format crop pad hflip vflip transpose overlay hwupload libplacebo
         scale_vaapi transpose_vaapi overlay_vaapi pad_vaapi transpose_vulkan overlay_vulkan)
inputs=(xcbgrab v4l2)
outputs=(mp4 mov ipod webm matroska)
./configure --prefix=/sdk --disable-static --enable-shared --disable-debug \
    --disable-programs --disable-doc --disable-autodetect --disable-everything --disable-network \
    --enable-gpl --enable-version3 --enable-libx264 --enable-libx265 --enable-libopenh264 \
    --enable-libsvtav1 --enable-libopus --enable-libdrm --enable-libplacebo --enable-vaapi \
    --enable-vulkan --enable-ffnvcodec --enable-nvenc --enable-libxcb --enable-libxcb-shm \
    --enable-libxcb-shape --enable-libxcb-xfixes --enable-protocol=file --enable-demuxer=mov,matroska \
    --enable-decoder=rawvideo,mjpeg --enable-parser=mjpeg,h264,hevc,av1,aac,opus \
    "${encoders[@]/#/--enable-encoder=}" "${filters[@]/#/--enable-filter=}" \
    "${inputs[@]/#/--enable-indev=}" "${outputs[@]/#/--enable-muxer=}"
# configure can return success after silently omitting an encoder or filter.
for feature in "${encoders[@]/%/_encoder}" "${filters[@]/%/_filter}" "${inputs[@]/%/_indev}" \
    "${outputs[@]/%/_muxer}" mov_demuxer matroska_demuxer rawvideo_decoder mjpeg_decoder; do
    grep -Fxq "#define CONFIG_${feature^^} 1" config_components.h ||
        { echo "Missing FFmpeg component: $feature" >&2; exit 1; }
done
make -j2 install DESTDIR="${prefix%/sdk}"
# Keep the build path out of avcodec_configuration() and its siblings.
sed -i "s|=/sdk|=$prefix|g" "$prefix"/lib/pkgconfig/{libav*,libsw*}.pc
