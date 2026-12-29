# Hyprland shortcut verification

The [Lua example](../capture/examples/hyprland.lua) passed **three fresh sessions** on Hyprland 0.57.2 in an isolated Arch Linux environment. Each session saved four screenshots and exported one annotated copy.

| Action | Observed result | Passed |
|---|---|---:|
| Compositor startup | The example started the manual capture service. Hyprland reported four Print bindings and no configuration errors. | 3/3 |
| Tap Print | A 1280x800 PNG, with the fixture still the only application window and no selection layer. | 3/3 |
| Shift+Print | A 1238x758 PNG matching the focused fixture's reported client size. | 3/3 |
| Hold Print | The selection layer appeared while Print was down and remained after release. Dragging saved a 200x100 region. | 3/3 |
| Ctrl+Print, Escape | The selection layer closed without a new file. | 3/3 |
| Ctrl+Print, reverse drag | A 100x60 crop opened in the Lunar editor. | 3/3 |
| Draw, Ctrl+S, Enter | The exported copy retained the dimensions and contained the pen stroke at three sampled positions. The original stayed byte-identical. | 3/3 |

The test verified a known blue pixel in all 12 screenshots. The temporary capture configuration used a 250 ms hold threshold. The first positive layer query arrived 325, 328 and 341 ms after virtual key-down, respectively. These times include command dispatch and polling. They measure when Hyprland reported the layer, without measuring physical display latency.

## How it works

The [test](../capture/tests/hyprland.py) creates a new home, runtime directory and D-Bus session. It starts a virtual KWin output and runs Hyprland on that Wayland socket. The configuration combines the [test display settings](../tests/desktops/hyprland.lua) with the unchanged Lua example. The display settings disable compositor animations for predictable tests.

A private Wayland client checks that the socket belongs to the child Hyprland process before binding its virtual keyboard and pointer interfaces. It sends key events using a US keymap and moves the pointer over the generated fixture. Hyprland executes the commands from the Lua bindings. The test never invokes the capture service or its press and release commands itself.

The compositor logs recorded the same command sequence in all three runs:

```text
solar --serve --shortcuts manual
solar --press
solar --release
solar --press --window
solar --press
solar --release
solar --press --edit
solar --press --edit
```

## Reproduce

Run inside a disposable, network-isolated Linux environment with a GPU render node, no primary DRM or input devices and no existing desktop session. The test needs Hyprland with Lua support, hyprctl, KWin Wayland, wayland-info, dbus-run-session, xkbcli, Python 3, PySide6 and the built Lunar CLI, viewer and capture helper with Wayland and LayerShellQt support.

```sh
python3 -B capture/tests/hyprland.py --bin build/bin
```

The script prints SHA-256 hashes on startup and a JSON result on success. The three runs used the same binaries and configuration:

| File | SHA-256 prefix |
|---|---|
| capture/examples/hyprland.lua | `993620251904` |
| lunar | `bed15a012b41` |
| solar-capture | `225d93dfbbf3` |
| lunar-gui | `f50dab043b6d` |

This covers nested Wayland input, native capture and editing. The test disables notifications and clipboard copying. [Separate tests](../capture/README.md#notification-and-clipboard-soak-test) cover those paths. Physical keyboards, competing desktop shortcuts, login-session policies and legacy Hyprland configuration are outside this test.

## Combined Print, Mako and Wayland clipboard test

The [combined workflow](../capture/tests/hyprland_notify.py) passed **20/20 fresh sessions** on Hyprland 0.57.2 with Mako 1.11.0. Ten used Lunar's defaults. Ten set only `on_click = "edit"` under `[capture]`. Each session ran the Lua example in a new compositor with a private D-Bus, Mako and the native Wayland GUI on a virtual 1280x800 output.

| Check | Result |
|---|---|
| Tap Print | 20/20 saved a full PNG in the default `~/Pictures/Screenshots` directory and raised a notification. Hyprland reported no new application window or selection layer before the click. |
| Left-click the notification | 10/10 opened the named screenshot in the viewer. With `on_click = "edit"`, 10/10 opened it in the editor. Each click produced exactly one new window. |
| Hold Print and drag | 20/20 saved a 200x100 crop. The notification expired without opening an application. |
| Ctrl+Print and reverse drag | 20/20 saved a 100x60 crop and opened it in the editor without a click. |
| Native clipboard | The `image/png` bytes from `wl-paste` matched all 60 saved files, both on capture and after the GUI closed or the notification expired. |
| Drag and export | All 10 viewer copies matched the source pixels. All 30 editor copies contained a pen mark. The original screenshots stayed byte-identical. |

The test checks Hyprland's event stream and client list, verifies each notification's filename and default action, then clicks the center of the Mako surface with a virtual pointer. It checks the active native window's title and uses `grim` to sample three fixture pixels inside it. The export check distinguishes panning from drawing rather than relying on a window title to identify edit mode.

The isolated homes received the same Mako settings via standard input. A 340 px notification width and 10 px margins yielded a 360x78 layer, clicked at (1100, 39). Mako's default timeout was 6000 ms. [Lunar requests 5000 ms](../capture/delivery.cpp) per screenshot. The unattended notices disappeared between 4939 and 4952 ms after the test read them from Mako, including polling time.

The runs used `lunar` `714e6a0f4801`, `solar-capture` `225d93dfbbf3` and `lunar-gui` `c39694335a44`. The original shortcut-only mode also passed once with these binaries, separately from the three earlier sessions.

Run each of the following in a fresh disposable environment as described above, with Mako, makoctl, dbus-send, wl-clipboard and grim available. Feed a test Mako configuration over stdin or omit `--mako-stdin` to use Mako defaults.

```sh
python3 -B capture/tests/hyprland.py --bin build/bin --notification open --mako-stdin < test-mako.conf
python3 -B capture/tests/hyprland.py --bin build/bin --notification edit --mako-stdin < test-mako.conf
```
