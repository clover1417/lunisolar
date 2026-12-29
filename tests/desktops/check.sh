#!/usr/bin/env bash
set -euo pipefail
export OMP_THREAD_LIMIT=1 LP_NUM_THREADS=2 PYTHONDONTWRITEBYTECODE=1
if [[ -x /opt/rust-1.89.0/bin/cargo ]]; then
    for manifest in Cargo.toml text/Cargo.toml recorder/Cargo.toml; do
        version=$(python3 -c 'import sys, tomllib; print(tomllib.load(open(sys.argv[1], "rb"))["package"]["rust-version"])' "$manifest")
        test -x "/opt/rust-$version.0/bin/cargo"
        PATH="/opt/rust-$version.0/bin:$PATH" cargo check --locked --all-targets \
            --manifest-path "$manifest" --target-dir build/minimum
    done
fi

make format-check lint
make test CHECK_DBUS=1
make test BUILD=build/lean GUI=0 CAPTURE=0 TEXT=0 TERMINAL=0 EXPORT=0
make check-paths
make stage PREFIX=/usr DESTDIR="$PWD/build/package"
python3 tests/paths.py build/package/usr "$PWD" "$PWD/build"
python3 tests/integration.py build/package/usr/bin 1 1 1 1 1 1

report=build/desktop-results
mkdir -p "$report"
python3 capture/tests/colors.py
python3 tests/timing.py --n 2 --report "$report/timing.json"
python3 tests/image-startup.py --n 1 --report "$report/startup.json"
python3 tests/playback.py --report "$report/playback.json"
python3 tests/exports.py --report "$report/exports.json"
python3 tests/streaming.py
python3 tests/terminal.py --drivers tct kitty sixel
python3 tests/terminal-browser.py
python3 tests/terminal-retry.py
python3 tests/gui-actions.py --out "$report/gui-actions"
dbus-run-session -- python3 tests/interactions.py --out "$report/interactions"
dbus-run-session -- python3 tests/desktop-entry.py --prefix build/package/usr --out "$report/entries"
python3 tests/desktops/run.py --jobs 1 "$@"

if command -v pacman >/dev/null; then
    python3 text/tests/screens.py build/bin/lunar-text
    python3 text/tests/heldout.py build/bin/lunar-text
    python3 capture/tests/x11.py
    python3 capture/tests/pairing.py --bin build/bin
    python3 capture/tests/markup.py --ocr
    python3 capture/tests/notify.py --cycles 5
    python3 capture/tests/notify.py --cycles 5 --sway
    python3 capture/tests/record.py
    dbus-run-session -- bash recorder/tests/private.sh
    make test-camera
    python3 capture/tests/dpi.py
    python3 capture/tests/soak.py --cycles 3
    python3 capture/tests/soak.py --cycles 3 --sway
    python3 capture/tests/multidisplay.py
    python3 tests/display-timing.py --n 2 --report "$report/display-timing.json"
    python3 tests/library.py --n 2 --report "$report/library.json"
    python3 tests/soak.py --report "$report/soak" --once --cycles 4 --interval 1
    ffmpeg -nostdin -v error -f lavfi -i sine=frequency=440:sample_rate=48000 -t 5 -ac 2 build/tone.wav
    python3 tests/formats.py --audio-source build/tone.wav --report "$report/formats.json"
    dbus-run-session -- python3 tests/trim-ui.py --out "$report/trim"
    python3 tests/player-controls.py --out "$report/player-controls"
    if [[ $(uname -m) == x86_64 ]]; then
        bash packaging/arch/build.sh build/package build/packages
    fi
fi
