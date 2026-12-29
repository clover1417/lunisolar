# Solar

[Screenshots](#screenshots) · [Recording](#recording) · [Instant replay](#instant-replay) · [Commands](#commands) · [Settings](#settings)

## Screenshots

| Press | What happens |
| --- | --- |
| **Print** | Saved, copied, and a notification |
| **Hold Print** | After 220 ms the frozen screen is yours. Drag, draw, `Enter` |
| **Ctrl+Print** | Drag a region and let go to open it in the editor |
| **Shift+Print** | The active window, where the desktop allows it |
| **Super+Shift+R** | Choose a screen, window or region to record. Press again to stop |
| **Super+Alt+R** | Start with the saved settings and skip the countdown. Press again to stop and save |
| **Super+Alt+G** | Save the instant replay |

Those keys need to be connected once. [Copy the lines for your desktop](../capture/examples/README.md)

On the frozen screen:

| Key | Action |
| --- | --- |
| Drag the inside or an edge | Move or resize the region |
| Hold `Alt` | Ignore window edges and strong contrast while dragging |
| `V`, `P`, `H`, `T` | Select, pen, highlighter, text |
| `A`, `L` | Arrow, plain line. Select either end or both in the tool panel |
| `S`, `R`, `O` | Last shape, rectangle, ellipse |
| `U`, `X`, `D` | Blur, pixelate, black out. Paint over what should disappear |
| `E` | Erase part of a mark, or whole marks |
| `[`, `]` | Smaller or larger brush |
| `K`, `I` | Color, eyedropper |
| `Ctrl+T` | Extract text. Drag over any part of the text, double-click a word or triple-click a line |
| `Ctrl+R` | Switch to screen recording with the current region |
| `Ctrl+,` | Preferences |
| `Ctrl+Z`, `Ctrl+Shift+Z` | Undo, redo |
| `Ctrl+C` | Copy the region without saving a file |
| `Enter`, `Escape` | Save, cancel |

Click a drawing tool to see its settings. Click again to hide them. Solar and Lunar remember the color and size for each tool. **T** adds a label. After **Extract text**, Enter copies your selection or all recognized text. Escape returns to the screenshot.

Click **Search** to open Google Lens in your browser. The click sends only the selected region, including your marks. **Translate** opens Google Translate with the text from the region, in your system language. Links in QR codes are read on your computer when ZBar is installed.

## Recording

Press **Super+Shift+R**, or hold Print and choose **Record**. Select **Screen**, **Window** or **Region**, then press **Record** or Enter. **Record now** or **Ctrl+Enter** skips the countdown for the current selection. At zero delay the two actions share one button. You can drag a region directly on the screen. A region selected on the Screenshot tab carries over. Click its dimensions to enter an exact size. The preview fits beside the panel without changing the recorded size.

The **System audio** and **Microphone** switches control the sound in the recording. Click either label to pick individual apps or a microphone. Clearing the last app turns off system audio. Choose **All applications** to record the whole output again. With the microphone off, the recorder can reserve an audio track without opening the device. The mic button in the live controls opens or releases the input.

Turn on **Camera** to put yourself in the picture. Click the label to choose the device, corner, width and shape, or mirror the view. The outline shows where the camera will go. Press **F11** to hide or bring back the panel without changing the region.

**Recording options** controls the pointer, countdown and region size. Solar starts with your saved microphone, camera, position and width. Turn a device off here to leave it out of the recording.

To start immediately, press **Super+Alt+R** or run `solar record now`. Either skips a pending countdown without changing your saved delay. Use `solar record start` for the configured countdown. During the countdown, press **Enter** to start now or **Esc** to cancel.

Once recording starts, press **Super+Alt+R** or **Super+Shift+R** to stop and save. In a terminal, `solar record now` brings up the controls and `solar stop` stops and saves. Check **Preferences > Shortcuts** for your assigned keys.

Drag the timer to move it. Double-click it or hold **Print** to open **Pause**, microphone and **Stop**. The tray and the **Recording started** notification also open the controls. To collapse them immediately, right-click the elapsed time. On desktops with the Print shortcut or a system tray, right-click the compact timer to hide it.

A thin red outline marks a full-screen recording. Clicks pass through it. Pausing freezes the timer and turns the dot and outline amber. Region mode uses corner marks outside the selection.

Solar places the timer and controls outside the selected region when space permits. A full-screen recording can include the outline, timer, controls and desktop notifications. To keep Solar out of the picture from the start, set `record.controls` to `never` and `capture.notification` to `false` before recording. Keep a stop shortcut or tray available.

The **Recording saved** or **Replay saved** notification opens the file by default. Depending on the desktop, it also offers **Edit**, **Folder** and **More**. Use **More** or `solar record last` for playback, trimming in Lunar, copying the file or moving it to Trash.

### Voice and camera

Open **Solar Voice Recorder** or **Solar Camera** from the application launcher, or use `solar voice` or `solar camera`. These open separate windows. Pick an input and press Record. Voice files default to M4A. Camera can record with or without a microphone. Neither needs a screen selection.

### Quality

By default Solar saves MP4 files in `~/Videos/Solar`. With system audio and a microphone, the first track is the mix and subsequent tracks hold the individual inputs. The [recording worker](../recorder/README.md) supports hardware and software encoders. `--portal` requests the desktop screen-sharing picker. HDR output is unavailable.

## Instant replay

On the Record panel, click **Start instant replay**. Use **Super+Alt+G** or **Save replay** on the same panel to save a clip. The terminal commands are:

```sh
solar record replay on
solar record save
solar record replay off
```

Preferences sets how many seconds to keep and whether to buffer in memory or on disk. A saved clip starts on a keyframe, so its duration can differ a little. A regular recording can share the same source and encoder while replay runs.

## Commands

```sh
solar shot
solar shot --delay 5
solar --region --edit
solar --window
solar color
solar record --screen eDP-1 --fps 60 --sound system --mic default
solar record --region '100,80 960x540' --codec hevc --color 444
solar record --camera-only /dev/video0 --mic default --sound off
solar record --mic-only default
```

One recording runs at a time. From another terminal, `solar record` takes `status`, `pause`, `resume`, `mute`, `unmute`, `save` and `stop`.

`solar shot --help` and `solar record --help` list the rest. The [capture notes](../capture/README.md) explain what each desktop allows.

## Settings

Open **Preferences** from the recording panel, press **Ctrl+,** during selection or run `solar preferences`. Search with **Ctrl+F**. Point to a setting or focus it to see its default. The return arrow resets that setting. Choose **Save** to apply changes.

```sh
solar config list
solar config set capture.on_click edit
solar config set record.microphone default
solar config set record.filename 'meeting %d %B %H-%M'
```

Changes reach the Print keys within a second. A recording that is already running keeps the settings it started with.

| Setting | What you can give it |
| --- | --- |
| `capture.directory`, `capture.filename` | Any folder, and a name with [date fields](https://man7.org/linux/man-pages/man3/strftime.3.html) |
| `capture.on_click` | `open`, `edit`, `reveal`, or the full path of a program |
| `capture.hold_ms` | 50 to 5000. How long a press takes to count as a hold |
| `capture.clipboard`, `capture.notification`, `capture.cursor`, `capture.animation` | `true` or `false` |
| `record.directory`, `record.filename` | The same as for screenshots |
| `record.fps` | 1 to 240, `display`, `content` |
| `record.quality` | `small`, `high`, `best` |
| `record.format`, `record.codec` | `mp4`, `mkv`, `mov`, `webm` and `auto`, `h264`, `hevc`, `av1` |
| `record.encoder` | `auto`, `software` |
| `record.sound`, `record.microphone` | `off`, a named input, `system` or `apps` for computer sound, `default` for the microphone |
| `record.camera` | `off` or a device such as `/dev/video0` |
| `record.camera_box` | Corner (`tl`, `tr`, `bl`, `br`) and width in percent, 10 to 50. Default `br 24`. For an exact position, use fractions `X,Y,WIDTH` |
| `record.camera_shape`, `record.camera_mirror` | `rounded` or `round`, and `true` or `false` |
| `record.controls` | `auto` shows the timer, `always` shows the full controls, `never` hides both. Solar keeps a way to stop if there is no shortcut or tray |
| `record.cursor` | Include the pointer |
| `record.frame` | Show the screen outline or region corners |
| `record.replay_seconds` | 15 to 1800. Sets the buffer duration |
| `record.replay_storage` | `memory`, `disk` |

An option on the command line wins for that one time: `solar record --fps 120 --no-cursor`. The settings live in `~/.config/solar/solar.toml` if you would rather write them yourself. [More about the files](build.md#settings)

## GNOME on Wayland

Run `solar --setup` once. GNOME asks for permission and saves a full test picture. Solar prints where it went. GNOME may keep a full-screen copy even when you cancel a region afterwards. [What was tested](portal.md)
