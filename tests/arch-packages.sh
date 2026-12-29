#!/usr/bin/env bash
# Run real transactions against an ephemeral package root and a private copy of the local DB.
set -euo pipefail
if (( EUID == 0 )); then
    [[ $# == 3 && $3 == --container && -f /.dockerenv ]] || exit 2
elif (( $# != 2 )); then
    echo 'Run as a regular user: bash tests/arch-packages.sh STAGED_ROOT PACKAGE_DIRECTORY' >&2
    exit 2
fi
staged=$(realpath -e "$1")
packages=$(realpath -e "$2")
test -f "$packages/SHA256SUMS"
test -f "$staged/usr/bin/lunar"
if (( EUID == 0 )); then
    # Docker already provides the disposable filesystem and process namespace.
    cd "$(mktemp -d)"
    runner=(env "installed=/var/lib/pacman/local" "expected=$staged/usr" "archives=$packages")
else
    runner=(bwrap --unshare-user --uid 0 --gid 0 --unshare-ipc --unshare-pid --unshare-net \
    --unshare-uts --new-session --die-with-parent --ro-bind /usr /usr --ro-bind /etc /etc \
    --symlink usr/bin /bin --symlink usr/bin /sbin --symlink usr/lib /lib --symlink usr/lib /lib64 \
    --proc /proc --dev /dev --tmpfs /tmp --tmpfs /run --ro-bind /var/lib/pacman/local /installed \
    --ro-bind "$staged/usr" /expected --ro-bind "$packages" /packages --chdir /tmp)
fi
exec env -i HOME=/tmp/home USER=root PATH=/usr/bin LANG=C.UTF-8 "${runner[@]}" bash -se <<'TEST'
set -euo pipefail
installed=${installed:-/installed}
expected=${expected:-/expected}
archives=${archives:-/packages}
mkdir -p "$HOME" root/var/lib/pacman/local
cp -r "$installed/." root/var/lib/pacman/local/
# The namespace maps only one UID. Local files need no network repository or download user.
cat > pacman.conf <<'CONF'
[options]
Architecture = auto
[sweethome]
SigLevel = Never
CONF
printf 'Server = file://%s/repo\n' "$PWD" >> pacman.conf
mkdir -p cache repo
tx=(pacman --config "$PWD/pacman.conf" --root "$PWD/root" --cachedir "$PWD/cache" --noconfirm)
packages=(lunar-solar lunar-media lunar-gui lunar-playback solar solar-record lunar-text lunar-ocr-data)
for name in "${packages[@]}"; do
    if "${tx[@]}" -Q "$name" >/dev/null 2>&1; then
        echo "Already installed: $name. Run this test before installing Lunar." >&2
        exit 2
    fi
done
(cd "$archives" && sha256sum -c SHA256SUMS)
prefix=$PWD/root/usr
launcher=$prefix/bin/lunar
model=$prefix/share/lunar-text/models/lunar.traineddata
match_stage() {
    diff -qr "$expected" "$prefix"
    diff <(cd "$expected" && find . -type f -printf '%P %m\n' | sort) \
         <(cd "$prefix" && find . -type f -printf '%P %m\n' | sort)
}
cp "$archives"/*.pkg.tar.zst repo/
(cd repo && repo-add sweethome.db.tar.gz ./*.pkg.tar.zst)
full=(lunar-playback solar-record lunar-text lunar-ocr-data)
"${tx[@]}" -Syu "${full[@]}"
match_stage
"${tx[@]}" -Qk "${packages[@]}"
"$launcher" modules list
"$launcher" modules list --json | python3 -c '
import sys, json
states = {m["module"]: m["installed"] for m in json.load(sys.stdin)}
assert all(states[k] for k in ("gui","capture","record","text","playback"))'
if "${tx[@]}" -R lunar-gui > dependency-check 2>&1; then
    echo 'Removed the viewer despite a dependent playback library.' >&2
    exit 1
fi
grep lunar-playback dependency-check
"${tx[@]}" -R lunar-text
"${tx[@]}" -Q lunar-media solar
"${tx[@]}" -R lunar-playback solar solar-record
cmp "$expected"/share/lunar-text/models/lunar.traineddata "$model"
"$launcher" modules list --json | python3 -c '
import sys, json
states = {m["module"]: m["installed"] for m in json.load(sys.stdin)}
assert states["gui"] and all(not states[k] for k in ("capture","record","text","playback"))'
"${tx[@]}" -Syu --needed "${full[@]}"
match_stage
"${tx[@]}" -R lunar-playback lunar-gui lunar-media
"$prefix/bin/solar" --help | grep 'Solar'
test -x "$prefix/bin/solar-capture"
"${tx[@]}" -R solar-record solar lunar-text lunar-solar
cmp "$expected"/share/lunar-text/models/lunar.traineddata "$model"
test ! -e "$launcher"
"${tx[@]}" -R lunar-ocr-data
test ! -e "$model"
test -z "$(find "$prefix" -type f -print -quit)"
echo 'Eight packages passed install, dependency, removal, isolation, reinstall and final cleanup checks.'
TEST
