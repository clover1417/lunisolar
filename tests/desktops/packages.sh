#!/usr/bin/env bash
# Only the disposable distribution containers mount these directories.
set -euo pipefail
[[ -f /.dockerenv && -d /results && -d /assets && -d /previous && -f /source/Makefile ]]
# shellcheck source=/dev/null
source /etc/os-release
arch=$(uname -m)
apps=(lunar-media solar)
arch_full=(lunar-playback solar-record lunar-text lunar-ocr-data)
packages=(lunisolar "${apps[@]}" lunar-gui "${arch_full[@]}")
export DEBIAN_FRONTEND=noninteractive
mkdir /repo
cd /repo
case "$ID" in
    debian|ubuntu)
        family=deb
        apt-get update
        apt-get install -y --no-install-recommends dpkg-dev
        echo 'deb [trusted=yes] file:/repo ./' > /etc/apt/sources.list.d/sweethome.list
        ;;
    fedora)
        family=rpm
        dnf -y install createrepo_c
        printf '[sweethome]\nname=Test\nbaseurl=file:///repo\ngpgcheck=0\n' > /etc/yum.repos.d/sweethome.repo
        ;;
    opensuse-tumbleweed)
        family=rpm
        zypper -n refresh
        zypper -n install --no-recommends createrepo_c
        zypper -n addrepo --no-gpgcheck -t rpm-md file:///repo sweethome
        ;;
    arch|archarm|archlinuxarm)
        family=arch
        # Containers often block pacman's download sandbox.
        sed -i '/^\[options\]/a DisableSandbox' /etc/pacman.conf
        pacman -Syu --needed --noconfirm base-devel
        printf '\n[sweethome]\nSigLevel = Never\nServer = file:///repo\n' >> /etc/pacman.conf
        ;;
    *) exit 2 ;;
esac

install_version() {
    local dir=$1 version=$2 name release operation=${3:-install}
    case $family in
        deb)
            cp "$dir"/*_{"$(dpkg --print-architecture)",all}.deb .
            dpkg-scanpackages . /dev/null > Packages
            apt-get update
            if [[ $operation == upgrade ]]; then
                apt-get install -y --only-upgrade "${packages[@]}"
            else
                apt -y install "${apps[@]}"
            fi
            ;;
        rpm)
            cp "$dir"/*.{noarch,"$arch"}.rpm .
            createrepo_c --workers 2 .
            if [[ $ID == fedora && $operation == upgrade ]]; then
                dnf --refresh -y upgrade "${packages[@]}"
            elif [[ $ID == fedora ]]; then
                dnf --refresh -y install "${apps[@]}"
            else
                zypper -n refresh -f sweethome
                if [[ $operation == upgrade ]]; then
                    zypper -n update "${packages[@]}"
                else
                    # Only the container image leaves recommended packages out.
                    zypper -n install --recommends "${apps[@]}"
                fi
            fi
            ;;
        arch)
            cp "$dir"/*-{any,"$arch"}.pkg.tar.zst .
            repo-add sweethome.db.tar.gz ./*.pkg.tar.zst
            if [[ $operation == upgrade ]]; then
                pacman -Syu --noconfirm
            else
                pacman -Syu --noconfirm "${arch_full[@]}"
            fi
            ;;
    esac
    for name in "${packages[@]}"; do
        case $family in
            deb)
                release=$(dpkg-query -W -f='${Version}' "$name")
                dpkg-query -L "$name" >> /tmp/installed
                ;;
            rpm)
                release=$(rpm -q --qf '%{VERSION}-%{RELEASE}' "$name")
                rpm -ql "$name" >> /tmp/installed
                ;;
            arch)
                release=$(pacman -Q "$name" | cut -d' ' -f2)
                pacman -Qlq "$name" >> /tmp/installed
                ;;
        esac
        [[ $release == "$version"-* ]] || { echo "$name: unexpected $release"; exit 1; }
    done
    while read -r file; do
        if [[ -f $file || -L $file ]]; then echo "$file"; fi
    done < /tmp/installed >> /tmp/files
    lunar modules list
    solar --help
}

remove_all() {
    case $ID in
        debian|ubuntu) apt-get -y purge "${packages[@]}" ;;
        fedora) dnf -y remove --no-autoremove "${packages[@]}" ;;
        opensuse-tumbleweed) zypper -n remove "${packages[@]}" ;;
        *) pacman -R --noconfirm "${packages[@]}" ;;
    esac
    while read -r file; do
        [[ ! -e $file && ! -L $file ]] || { echo "Left behind: $file"; exit 1; }
    done < /tmp/files
}

version=${1#v}
if [[ -s /previous/version ]]; then
    install_version /previous "$(cat /previous/version)"
    # Replace the index just as the publisher does, even across 0.9 -> 0.10.
    mv /repo /prior
    mkdir /repo
    cd /repo
    install_version /assets "$version" upgrade
    remove_all
elif [[ ! -f /previous/first || $version != 0.1.0 ]]; then
    echo 'Missing predecessor for upgrade test' >&2
    exit 1
fi
install_version /assets "$version"
# Resolve before adding any test tools that could hide a missing runtime dependency.
for f in /usr/bin/{lunar-gui,lunar-text,solar-capture,solar-record} /usr/lib/lunar/*.so; do
    ldd -r "$f" > /tmp/links
    if grep -E 'not found|undefined symbol' /tmp/links; then exit 1; fi
done

targets=(xvfb openbox i3 bspwm fluxbox herbstluftwm sway)
case $ID in
    debian|ubuntu)
        extra=()
        if [[ $VERSION_CODENAME == bookworm ]]; then
            extra+=(xwayland)
            targets+=(weston-x11)
        else
            extra+=(labwc)
            targets+=(labwc weston)
        fi
        targets+=(xfwm4 marco icewm awesome fvwm3 blackbox jwm cage)
        apt-get install -y --no-install-recommends python3 libcairo2 passwd util-linux dbus-x11 libgl1-mesa-dri \
            libglib2.0-bin desktop-file-utils shared-mime-info fonts-dejavu-core xauth xvfb x11-utils \
            x11-xserver-utils xdotool wayland-utils openbox i3-wm bspwm fluxbox herbstluftwm sway \
            xfwm4 marco mate-settings-daemon icewm awesome fvwm3 blackbox jwm cage weston "${extra[@]}"
        ;;
    fedora)
        targets+=(xfwm4 marco icewm labwc)
        dnf -y install python3 cairo shadow-utils util-linux dbus-daemon dejavu-sans-fonts mesa-dri-drivers \
            xorg-x11-server-Xvfb xorg-x11-server-Xwayland xorg-x11-xauth xprop xsetroot xdotool wayland-utils \
            glib2 desktop-file-utils shared-mime-info openbox i3 bspwm fluxbox herbstluftwm sway xfwm4 \
            marco mate-settings-daemon icewm labwc
        ;;
    opensuse-tumbleweed)
        targets+=(labwc cage)
        zypper -n install --no-recommends /usr/bin/python3 libcairo2 shadow util-linux dbus-1-daemon dbus-1-tools \
            dejavu-fonts Mesa-dri Mesa-libEGL1 Mesa-libGL1 xorg-x11-server-Xvfb xauth xkbcomp xkeyboard-config \
            xprop xsetroot xdotool wayland-utils glib2-tools desktop-file-utils shared-mime-info openbox i3 \
            bspwm fluxbox herbstluftwm sway labwc cage
        ;;
    *)
        targets+=(xfwm4 marco icewm awesome fvwm3 blackbox jwm labwc cage weston river-classic)
        pacman -S --needed --noconfirm python pyside6 cairo shadow util-linux dbus mesa ttf-dejavu mako \
            xorg-server-xvfb xorg-xwayland xorg-xauth xorg-xprop xorg-xsetroot xdotool wayland-utils \
            glib2 shared-mime-info desktop-file-utils openbox i3-wm bspwm fluxbox herbstluftwm sway swaybg \
            xfwm4 marco mate-settings-daemon icewm awesome fvwm3 blackbox jwm labwc cage weston river-classic \
            layer-shell-qt pipewire pipewire-pulse wireplumber
        ;;
esac
useradd -m lunar
install -d -m 1777 /tmp/.X11-unix
if [[ ! -s /etc/machine-id ]]; then dbus-uuidgen > /etc/machine-id; fi
cd /home/lunar
trap 'if [[ -d reports ]]; then cp -a reports/. /results/; fi' EXIT
runuser -u lunar -- timeout 25m bash /source/tests/desktops/installed.sh /usr "${targets[@]}"
remove_all
runuser -u lunar -- timeout 8m bash /source/tests/desktops/installed.sh portable xvfb sway
