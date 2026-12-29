#!/usr/bin/env bash
# Exercise the installed programs as an ordinary desktop user with a private session.
set -euo pipefail
[[ -f /.dockerenv && $EUID != 0 ]]
export OMP_THREAD_LIMIT=1 LP_NUM_THREADS=2 PYTHONDONTWRITEBYTECODE=1
prefix=$1
shift
if [[ $prefix == portable ]]; then
    mkdir 'Lunar and Solar'
    timeout 1m python3 -m tarfile -e /assets/*-linux-"$(uname -m)".tar.gz 'Lunar and Solar'
    prefix="$PWD/Lunar and Solar"
    "$prefix/lunar" modules list
    "$prefix/solar" --help
    report=reports/portable
else
    report=reports/installed
fi
bin="$prefix/bin"
mkdir -p "$report"
timeout 3m python3 /source/tests/integration.py "$bin" 1 1 1 1 1 1
timeout 2m python3 /source/text/tests/smoke.py "$bin/lunar-text"
timeout 2m python3 /source/capture/tests/colors.py "$bin/solar-record" --viewer
timeout 2m python3 /source/tests/playback.py --bin "$bin" --report "$report/playback.json"
if [[ $prefix == /usr ]]; then
    timeout 2m dbus-run-session -- python3 /source/tests/desktop-entry.py --prefix /usr --out "$report/entries"
    if command -v pacman >/dev/null; then
        timeout 2m python3 /source/capture/tests/notify.py --bin "$bin" --cycles 3 --sway
        timeout 3m python3 /source/capture/tests/record.py --bin "$bin"
        (cd /source && CHECK_ENCODERS=1 timeout 3m dbus-run-session -- bash recorder/tests/private.sh "$bin")
    fi
fi
timeout 12m python3 /source/tests/desktops/run.py --bin "$bin" --report "$report" --jobs 1 "$@"
