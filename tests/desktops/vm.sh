#!/usr/bin/env bash
# A standard Ubuntu hosted runner is a fresh VM. Run Xorg and Xfce directly on it.
set -euo pipefail
[[ ${GITHUB_ACTIONS:-} == true && -z ${DISPLAY:-} && -z ${WAYLAND_DISPLAY:-} ]]
systemd-detect-virt --vm
mkdir -p build/vm
export HOME="$RUNNER_TEMP/xfce" XDG_RUNTIME_DIR="$RUNNER_TEMP/session"
mkdir -m 700 "$HOME" "$XDG_RUNTIME_DIR"
export DISPLAY=:98 XAUTHORITY="$HOME/.Xauthority" XDG_SESSION_TYPE=x11
export XDG_CURRENT_DESKTOP=XFCE QT_QPA_PLATFORM=xcb LIBGL_ALWAYS_SOFTWARE=1
touch "$XAUTHORITY"
xauth add "$DISPLAY" . "$(mcookie)"
cat > "$HOME/xorg.conf" <<'CONF'
Section "Device"
    Identifier "Virtual monitor"
    Driver "dummy"
    VideoRam 256000
EndSection
Section "Monitor"
    Identifier "Display"
    HorizSync 28-85
    VertRefresh 48-75
    Modeline "1440x900" 106.50 1440 1520 1672 1904 900 903 909 934 -hsync +vsync
EndSection
Section "Screen"
    Identifier "Desktop"
    Device "Virtual monitor"
    Monitor "Display"
    DefaultDepth 24
    SubSection "Display"
        Depth 24
        Modes "1440x900"
    EndSubSection
EndSection
CONF
sudo /usr/lib/xorg/Xorg "$DISPLAY" -noreset -nolisten tcp -auth "$XAUTHORITY" \
    -config "$HOME/xorg.conf" -logfile "$PWD/build/vm/Xorg.log" &
server=$!
trap 'sudo kill "$server" 2>/dev/null || true' EXIT
timeout 30 bash -c 'until xdpyinfo >/dev/null 2>&1; do sleep .2; done'
dbus-run-session -- bash -eu <<'SESSION'
xfce4-session >build/vm/xfce.log 2>&1 &
session=$!
trap 'kill "$session" 2>/dev/null || true' EXIT
timeout 60 bash -c 'until pgrep -x xfwm4 && pgrep -x xfdesktop && pgrep -x xfce4-panel; do sleep 1; done'
SOLAR_TEST_DISPLAY="$DISPLAY" python3 tests/desktops/handoff.py
SESSION
