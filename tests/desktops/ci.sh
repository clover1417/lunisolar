#!/usr/bin/env bash
set -euo pipefail

if [[ ! -f /.dockerenv || ! -d /results || ! -x /opt/rust/bin/cargo || ! -f /source/Makefile ]]; then
    echo "Run in the disposable container from .github/workflows/desktops.yml" >&2
    exit 1
fi

# shellcheck source=/dev/null
source /etc/os-release
targets=(xvfb openbox i3 xfwm4 marco bspwm icewm fluxbox herbstluftwm sway)
case "$ID" in
    debian|ubuntu)
        export DEBIAN_FRONTEND=noninteractive
        apt-get update
        extra=()
        if apt-cache show qt6-svg-plugins >/dev/null 2>&1; then
            extra+=(qt6-svg-plugins)
        fi
        if apt-cache show liblayershellqtinterface6 >/dev/null 2>&1; then
            extra+=(liblayershellqtinterface-dev)
        fi
        if [[ $VERSION_CODENAME == bookworm ]]; then
            extra+=(xwayland)
            targets+=(weston-x11)
        else
            extra+=(labwc)
            targets+=(labwc weston)
        fi
        apt-get install -y --no-install-recommends \
            clang libclang-dev libdrm-dev libvulkan-dev libpipewire-0.3-dev libpulse-dev \
            libavcodec-dev libavdevice-dev libavfilter-dev libavformat-dev libavutil-dev \
            libswresample-dev libswscale-dev libzbar-dev wl-clipboard x11-xserver-utils \
            libglib2.0-bin shared-mime-info desktop-file-utils xauth \
            ca-certificates passwd util-linux make g++ cmake ninja-build pkg-config \
            qt6-base-dev qt6-declarative-dev qt6-wayland qt6-svg-dev qt6-shadertools-dev libqt6opengl6-dev \
            qt6-image-formats-plugins mpv libmpv-dev libxcb-keysyms1-dev libxcb-xfixes0-dev libwayland-dev \
            qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-dialogs \
            qml6-module-qtquick-layouts qml6-module-qtquick-window qml6-module-qtquick-templates \
            qml6-module-qtquick-shapes qml6-module-qtqml-workerscript qml6-module-qtqml-models \
            qml6-module-qtcore qml6-module-qt-labs-folderlistmodel \
            libtesseract-dev libleptonica-dev libcairo2 poppler-utils ffmpeg \
            python3 python3-pyqt6 fonts-dejavu-core dbus-x11 libgl1-mesa-dri xvfb x11-utils xdotool wayland-utils \
            xfwm4 marco mate-settings-daemon openbox i3-wm bspwm icewm fluxbox herbstluftwm \
            awesome fvwm3 blackbox jwm sway cage weston "${extra[@]}"
        targets+=(awesome fvwm3 blackbox jwm cage)
        ;;
    arch|archarm|archlinuxarm)
        # Containers often block pacman's download sandbox.
        sed -i '/^\[options\]/a DisableSandbox' /etc/pacman.conf
        pacman -Syu --noconfirm --needed ca-certificates shadow util-linux make gcc cmake ninja \
            base-devel clang libdrm vulkan-headers libpulse pipewire zbar wl-clipboard xorg-xsetroot \
            shared-mime-info desktop-file-utils xorg-xauth pyside6 mako pipewire-pulse wireplumber swaybg xorg-xwayland \
            pkgconf qt6-base qt6-declarative qt6-wayland qt6-svg qt6-shadertools qt6-imageformats mpv \
            libxcb xcb-util-keysyms wayland layer-shell-qt tesseract leptonica cairo poppler ffmpeg \
            python ttf-dejavu ttf-carlito ttf-liberation adwaita-fonts cantarell-fonts noto-fonts \
            dbus mesa xorg-server-xvfb xorg-xprop xdotool wayland-utils \
            xfwm4 marco mate-settings-daemon openbox i3-wm bspwm icewm fluxbox herbstluftwm \
            awesome fvwm3 blackbox jwm sway labwc cage weston river-classic
        targets+=(awesome fvwm3 blackbox jwm labwc cage weston river-classic)
        ;;
    fedora)
        dnf install -y --setopt=install_weak_deps=False ca-certificates shadow-utils util-linux \
            clang clang-devel libdrm-devel vulkan-headers pipewire-devel pulseaudio-libs-devel \
            libavcodec-free-devel libavdevice-free-devel libavfilter-free-devel libavformat-free-devel \
            libavutil-free-devel libswresample-free-devel libswscale-free-devel openh264 \
            zbar-devel wl-clipboard xsetroot shared-mime-info desktop-file-utils xorg-x11-xauth \
            make gcc-c++ cmake ninja-build pkgconf-pkg-config qt6-qtbase-devel qt6-qtdeclarative-devel \
            qt6-qtwayland qt6-qtsvg qt6-qtshadertools-devel mpv mpv-devel libxcb-devel xcb-util-keysyms-devel wayland-devel \
            layer-shell-qt-devel tesseract-devel leptonica-devel cairo poppler-utils ffmpeg-free \
            python3 python3-pyside6 dejavu-sans-fonts dbus-daemon mesa-dri-drivers xorg-x11-server-Xvfb xorg-x11-server-Xwayland xprop \
            xdotool wayland-utils xfwm4 marco mate-settings-daemon openbox i3 bspwm icewm \
            fluxbox herbstluftwm sway labwc
        targets+=(labwc)
        ;;
    opensuse-tumbleweed)
        targets=(xvfb openbox i3 bspwm fluxbox herbstluftwm sway labwc cage)
        zypper --non-interactive refresh
        zypper --non-interactive install --no-recommends \
            ca-certificates shadow util-linux make gcc-c++ cmake ninja pkgconf-pkg-config \
            clang clang-devel libdrm-devel vulkan-devel pipewire-devel libpulse-devel \
            ffmpeg-8 ffmpeg-8-{libavcodec,libavdevice,libavfilter,libavformat,libavutil,libswresample,libswscale}-devel \
            libopenh264-8 libzbar-devel qt6-{widgets,dbus,network,concurrent,opengl,test,quick,quickcontrols2,shadertools,svg}-devel \
            qt6-declarative-tools qt6-declarative-imports qt6-imageformats qt6-wayland qt6-wayland-integration \
            mpv mpv-devel layer-shell-qt6-devel wayland-devel libxcb-devel xcb-util-keysyms-devel \
            tesseract-ocr-devel leptonica-devel libcairo2 poppler-tools /usr/bin/python3 python313-pyside6 dejavu-fonts \
            dbus-1-daemon dbus-1-tools Mesa-dri Mesa-libEGL1 Mesa-libGL1 xorg-x11-server-Xvfb \
            xauth xkbcomp xkeyboard-config xprop xsetroot xdotool wayland-utils wl-clipboard \
            glib2-tools shared-mime-info desktop-file-utils openbox i3 bspwm fluxbox herbstluftwm sway labwc cage
        ;;
    *)
        echo "Unsupported container: $ID" >&2
        exit 1
        ;;
esac

useradd -m lunar
install -d -m 1777 /tmp/.X11-unix
if [[ ! -s /etc/machine-id ]]; then
    dbus-uuidgen > /etc/machine-id
fi
mkdir /work
cp -a /source/. /work/
chown -R lunar /work
cd /work
trap 'if [[ -d build/desktop-results ]]; then cp -R build/desktop-results/. /results/; fi' EXIT
runuser -u lunar -- env PATH="/opt/rust/bin:$PATH" CARGO_BUILD_JOBS=2 JOBS=2 \
    bash tests/desktops/check.sh "${targets[@]}"

if [[ -d build/packages ]]; then
    bash tests/arch-packages.sh build/package build/packages --container
fi
