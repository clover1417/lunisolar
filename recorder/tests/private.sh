#!/usr/bin/env bash
# Run under dbus-run-session inside the test container, without host devices.
set -euo pipefail
[[ -z ${DISPLAY:-} && -z ${WAYLAND_DISPLAY:-} && ! -d /dev/snd && ! -e /dev/video0 ]]
export PATH="${1:-$PWD/build/bin}:$PATH"
home=$(mktemp -d)
export HOME="$home" XDG_RUNTIME_DIR="$home" PULSE_SERVER="unix:$home/pulse/native"
export XDG_SESSION_TYPE=x11 SOLAR_PRIVATE_TEST=1
unset PIPEWIRE_REMOTE PULSE_SOURCE PULSE_SINK
children=()
trap 'kill "${children[@]}" 2>/dev/null || true' EXIT
ffmpeg -nostdin -v error -f lavfi -i testsrc2=size=640x360:rate=24 \
    -f lavfi -i sine=frequency=880:sample_rate=48000 -t 5 -ac 2 \
    -c:v ffv1 -threads 2 -c:a pcm_s16le "$home/pattern.mkv"
pipewire &
children+=($!)
timeout 10 bash -c 'until pw-cli info 0 >/dev/null 2>&1; do sleep .1; done'
wireplumber &
children+=($!)
pipewire-pulse &
children+=($!)
timeout 10 bash -c 'until pactl info >/dev/null 2>&1; do sleep .1; done'
pactl load-module module-null-sink sink_name=speakers
pactl load-module module-null-sink media.class=Audio/Source/Virtual sink_name=testmic channel_map=front-left,front-right
timeout 12 bash -c 'until pactl set-default-sink speakers 2>/dev/null; do sleep .2; done'
pactl set-default-source testmic
xvfb-run -a -s '-screen 0 1920x1080x24 -nolisten tcp -extension GLX -noreset' bash -eu <<'SESSION'
mpv --no-config --no-terminal --vo=x11 --ao=pulse --loop-file=inf "$HOME/pattern.mkv" &
player=$!
trap 'kill "$player" 2>/dev/null || true' EXIT
timeout 15 bash -c 'until pw-link -o | grep -q "mpv:output_FR"; do sleep .2; done'
python3 -B recorder/tests/session.py
SESSION
