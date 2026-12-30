# GNOME screenshot consent

With lunar installed, run `solar --setup` once in the gnome session.
Select **Request access**, then **Allow** in gnome's **Allow solar Capture to
Take Screenshots?** dialog. Setup prints the path of the full-screen test
image created by gnome. It makes no extra copy. A subsequent
`solar --backend portal` can reuse the grant in a new process
without opening a setup window.

GNOME checks which application has focus when showing its first permission
dialog. A background launch with no prior grant returned `AccessDenied`.
The focused setup window and installed `org.lunarsolar.Solar.Capture.desktop` entry
let gnome identify the requester. Registering the desktop file after
constructing qt's application object produced a generic prompt for apps
instead of the named one.

**Image retention:** On this gnome version the portal saved a full desktop
image for each authorized request. This included a region selection cancelled
with Escape. The lunar export and the desktop's own file have separate paths.
A cancelled selection produces no lunar export. Setup also prints the
desktop's path so the test image can be located.

## Regression test

[tests/gnome-portal.py](../tests/gnome-portal.py) runs one case per
isolated headless gnome shell. It stages both desktop entries in a fresh
home, starts private D-Bus services, opens a generated red and teal fixture
and uses AT-SPI to verify the focused controls. Mutter provides a virtual
keyboard for the test session. Lunar uses the normal screenshot portal.
The test neither preloads grants nor changes desktop policy.

**25 of 25 sessions passed.** Each case ran five times on gnome shell
and mutter 51.2, xdg-desktop-portal 1.22.2, xdg-desktop-portal-gnome
51.0, qt 6.12.1 and cachyos with arch packages. Every session used
`build/bin/solar-capture` with SHA-256
`225d93dfbbf36ff02b042f430bdb404c004d96d5a3e3382ac5634f6ddfa91257`.

| Case | Action | Portal responses | CLI exit and output |
| --- | --- | --- | --- |
| allow | Approve setup, then capture in a new process | 0, 0 | Setup 0, capture 0. One access prompt. Owner-private 1280x800 PNG contains both fixture colors. |
| deny | Deny in gnome | 2 | Setup 1. No image. |
| escape | Escape in gnome | 2 | Setup 1. No image. |
| region | Approve setup, then Escape in solar Selection | 0, 0 | Setup 0, region 130. No lunar export. |
| cancel | Escape in lunar setup before requesting access | None | Setup 130. No image. |

Mutter logged a `meta_window_set_stack_position_no_sync` assertion in
all five region cases. The selection received focus and Escape cancelled
it each time. The test retries a disappearing accessibility object during
dialog animation within the original 16-second timeout.

The test verifies permission reuse across processes within the same
disposable session. It does not test a logout, reboot, physical Print key
or other portal providers.

## Reproduce the lab run

Run from the project root with the CLI, viewer and capture binaries in
`build/bin` and the matching arch desktop overlay at `../.lunar-lab/desktop`.
That overlay isn't part of this repository. Any folder with the packages below
unpacked into it works in its place.
The command runs one round of the five cases. The test
requires bubblewrap with read-only overlays, the gnome and portal packages
above, AT-SPI, PyGObject, dbus-python, D-Bus tools, pipewire, wayland-info,
FFmpeg and a render node. The command uses an isolated PID namespace,
private temporary filesystems and no external network. No live session bus,
display socket or input device is mounted.

```sh
set -eu
lab="$(realpath ../.lunar-lab/desktop)"
for scenario in allow deny escape region cancel; do
  env -i USER="$(id -un)" PATH=/usr/bin LANG=C.UTF-8 bwrap \
    --unshare-user --unshare-ipc --unshare-pid --unshare-uts --unshare-net \
    --new-session --die-with-parent \
    --overlay-src /usr --overlay-src "$lab/usr" --ro-overlay /usr \
    --overlay-src /etc --overlay-src "$lab/etc" --ro-overlay /etc \
    --symlink usr/lib /lib --symlink usr/lib /lib64 \
    --symlink usr/bin /bin --symlink usr/bin /sbin \
    --dev /dev --dev-bind /dev/dri/renderD128 /dev/dri/renderD128 \
    --ro-bind /sys /sys --proc /proc --tmpfs /tmp --tmpfs /run \
    --ro-bind "$PWD" /src --chdir /tmp \
    timeout 55 python3 -B /src/tests/gnome-portal.py "$scenario"
done
```
