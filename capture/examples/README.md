# Desktop shortcuts

These examples are opt-in. The installer leaves your key bindings and login session alone. Use a single shortcut owner. Remove or reassign existing Print, Ctrl+Print and Shift+Print bindings in your desktop settings before enabling conflicting shortcuts. Ensure the desktop can launch `solar` from its PATH.

## hyprland

The [lua configuration](hyprland.lua) uses the current [hyprland bind syntax](https://wiki.hypr.land/configuring/core/binds/). It starts the service once, routes both Print events, and excludes the selection layer from compositor transitions. Merge the bindings in place of existing screenshot commands. If your compositor uses the older `hyprland.conf` format, use the [legacy example](hyprland-legacy.conf) instead.

## sway and i3

The [sway example](sway.conf) routes separate key-down and release events. The [i3 example](i3.conf) starts solar once and lets its X11 listener own Print directly. Avoid binding the same keys to `bindsym` in i3.

For a session already running, start the corresponding service command once. A reload alone may leave startup-only commands pending until the next login.

## kde plasma and gnome

For gnome wayland, install both desktop entries and run `solar --setup` before starting the shortcut service. Granting access creates a full-screen test file. See [gnome screenshot consent](../../docs/portal.md) for permission and file retention behavior.

Start `solar --serve` in the desktop session. The wayland backend requests Print, Ctrl+Print, Shift+Print, Super+Shift+R to choose what to record, Super+Alt+R to record right away, and Super+Alt+G to save the instant replay. Either record key also stops a recording. Accept or change the bindings in the desktop prompt. The service prints the assigned shortcuts. X11 uses direct keyboard grabs. To start it at login, add the [autostart entry](solar-capture.desktop) to the user's XDG autostart directory (usually `~/.config/autostart/`).

For desktops without a GlobalShortcuts portal or with command-only bindings, the following commands can be added to the keyboard shortcuts panel in kde System Settings or [gnome Settings](https://help.gnome.org/gnome-help/keyboard-shortcuts-set.html). Skip the autostart entry in this configuration.

| Shortcut | Command |
|---|---|
| Print | `solar shot` |
| Ctrl+Print | `solar --region --open-editor` |
| Shift+Print | `solar --window` |
| Alt+Print | `solar --region --edit` |
| Super+Shift+R | `solar record choose` |
| Super+Alt+R | `solar record toggle` |
| Super+Alt+G | `solar record save` |

Command-only shortcuts lack a release event, so use Alt+Print for inline editing and Enter to save. Permission prompts and active-window support depend on the installed portal. The kwin direct backend needs the installed Solar Capture application descriptor in addition to any optional autostart entry.
