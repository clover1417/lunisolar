# Lunar

Open a file, a folder or a link. Drop files on the window, paste a picture with **Ctrl+V**, or pipe one in:

```sh
lunar ~/Pictures
lunar https://example.org/live.m3u8
lunar open - < screenshot.png
lunar open -- ./file-named-like-a-command
```

[Pictures](#pictures) · [Drawing](#drawing) · [Video and audio](#video-and-audio) · [Terminal](#terminal) · [Commands](#commands) · [Text in pictures](#text-in-pictures)

## Pictures

| Key | Action |
| --- | --- |
| Wheel, `0`, `1` | Zoom at the pointer, fit, actual size |
| `Page Up`, `Page Down` | Previous and next file |
| `B` | Library: thumbnails, Open, Paste, Compare, Slideshow |
| `R` | Rotate |
| `H` or `Space` | Hide or show the controls |
| `F` or `F11` | Fullscreen |
| `I` | File details and path |
| `Ctrl+C`, `Ctrl+S` | Copy the picture, export a new file |
| `Ctrl+T` | Extract text |
| `Ctrl+E` | Edit |
| `Ctrl+O`, `Ctrl+Shift+O` | Open a file, open a folder |
| `Ctrl+,` | Preferences. Use `Ctrl+F` to search. |
| `Ctrl+Shift+,` | Modules and extensions |
| `Escape` | Leave the current tool, panel or fullscreen |

With Solar installed, choose **Record** on the opening screen or under **More actions** while viewing a file. Choose **Record setup** to pick a source or **Record now** to skip the countdown and use the previous selection. Voice recorder and Camera open their own windows.

Viewer changes take effect when you return to Lunar. Playback defaults apply to the next session.

`lunar compare before.png after.png` puts two pictures under one divider you can drag.

Click **Search** to send the edited picture or current video frame to Google Lens in your browser. Searching a video pauses it on that frame.

## Drawing

| Key | Tool |
| --- | --- |
| `V` | Select a mark. Drag to move, drag the handle to scale, `Delete` to remove |
| `P`, `H` | Pen, highlighter |
| `E` | Eraser. Rub out a part, or switch it to whole marks |
| `A`, `L` | Arrow, line. The panel can put an arrowhead at either or both ends |
| `S`, `R`, `O` | Last shape, rectangle, ellipse |
| `T` | Add text |
| `U`, `X`, `D` | Blur, pixelate, black out |
| `G` | Select recognized words |
| `C` | Crop, straighten, rotate and flip. `Enter` applies |
| `J`, `F` | Adjust, filters |
| `[`, `]` | Smaller or larger brush |
| `Ctrl+Z`, `Ctrl+Shift+Z` | Undo, redo |
| Hold `Space` and drag | Move around the picture |

Hover over a tool or tab to it for its name and shortcut. Click the active tool to show or hide its settings. Select an existing mark to change it.

The pen and highlighter remember their own colors and widths in both apps. The highlighter starts in yellow. **Add text** starts at 36 px. Change its size just above the colors.

**Adjust** holds light, color and detail: exposure, contrast, highlights, shadows, temperature, saturation, sharpness, vignette and the rest. Choose a thumbnail in **Photo filters** and drag **Intensity** to control the effect. Both work on the whole picture and stay editable until you export. Hold the compare button to see the original.

**Blur, pixelate and black out** are brushes. Paint over what should disappear.

Select **Extract text**, then drag to select any part of the text, double-click a word or triple-click a line. **Copy** uses the current selection.

Use **Black out** to hide something for good. Blur and pixelation leave patterns that can sometimes be read.

Export writes a separate, flattened picture and leaves out the text fields embedded in the original file.

## Video and audio

| Key | Action |
| --- | --- |
| `Space` | Pause or resume |
| `H` | Hide or show the video controls |
| `Left`, `Right` | Seek |
| `Up`, `Down` | Volume |
| `,`, `.` | One frame back or forward |
| `M` | Mute |
| `Ctrl+E` | Enter or leave Trim |
| `I`, `O` | In Trim, set the start or end at the playhead |
| `Ctrl+S` | Export a copy |

Press **H** or click the crossed-out eye beside the audio tracks to hide the controls. Moving the pointer leaves them hidden. Press **H** or **Escape**, or click the video once, to bring them back without changing playback.

Click the playback rate to change speed. Hover over the speaker to adjust volume. Choose audio and subtitle tracks at the top of the window.

**Trim:** drag the handles to keep the highlighted part. For a precise cut, pause, step with `,` or `.`, then press `I` or `O`. The end marks the first frame to leave out. Press `Space` to preview the loop. Leaving Trim keeps the selection for export. Use **Reset cut** to restore the full timeline.

**Export:** press `Ctrl+S`. Lunar suggests an unused name. Press `Enter` to save, or `Alt+D` to choose another folder.

**One frame:** the camera button opens the current frame in the picture editor.

**Audio:** files up to an hour without cover art get a waveform you can drag along. It appears when FFmpeg has finished reading the file.

FFmpeg can only cut a copied stream at a keyframe. When you need the exact frame, crop, fade or change volume, Lunar encodes the clip again. Long reversed exports need free disk space next to the output while they run. [Every export option](exports.md)

## Terminal

`lunar tui ~/Pictures`

In Kitty the folder opens as thumbnails when the window is at least 56 columns by 13 lines. You need `kitten` and FFmpeg installed for that.

| Key | In a folder | While playing |
| --- | --- | --- |
| `Enter` | Open | |
| Arrows | Move | Seek and volume |
| `/` | Filter by name | |
| `g` | Thumbnails or list | |
| `Backspace` | Parent folder | |
| `Space` or click | | Pause |
| `Tab` or `?` | | Speed, mute, loop, single frames |
| `n`, `N` | | Next, previous |
| `q` | Quit | Back |

You can drag the timeline with the mouse. On a still picture, `+` and `-` zoom, `0` resets and `r` rotates.

Lunar picks Kitty graphics, Sixel or colored blocks for your terminal. Set `LUNAR_TERM_DRIVER` to `kitty`, `sixel` or `tct` if it picks wrong. If the graphics output crashes, Lunar tries again in true color and puts your terminal back as it was.

## Commands

```sh
lunar play film.mkv --start 1:20 --length 15 --speed 1.25 --volume 65
lunar play film.mkv --loop 02:00..02:09 --reverse --fit 1280x720
lunar play film.mkv --subtitle subtitles.srt --fullscreen
lunar play recording.mov --mpv scale=lanczos
lunar play https://example.org/live.m3u8 --bitrate 4000000
lunar info recording.mov --json
lunar export film.mkv clip.mp4 --start 12.5 --end 18 --resize 1280x720 --crf 20
lunar export film.mkv frame.png --start 00:01:23.5
lunar export recording.mov voice.flac --normalize --fade-in 0.3 --fade-out 0.5
lunar export recording.mov crop.mp4 --crop 80,100,640,480 --rotate 90 --mute
```

Write times as seconds, `MM:SS` or `HH:MM:SS`, with a fraction if you want one. A loop is always written from the earlier time to the later one, even in reverse.

`--fit` is the size of the window when it opens. `--resize` is the size of the exported file. `--quality 1080p` asks yt-dlp for that format, and HLS links go by `--bitrate`.

`lunar COMMAND --help` lists the rest.

## Text in pictures

```sh
lunar ocr image.png --region 20,40,500,90
lunar ocr recording.mov --at 4.5
lunar ocr document.pdf --page 2 --json
lunar ocr - < screenshot.png
```

One model reads Latin, Greek and Cyrillic, Vietnamese included. PDFs with real text and subtitle files are read directly, without guessing from pixels. For Chinese, Japanese, Korean and Arabic, install the [larger model](../text/README.md#mixed-script-images). [How the model was made](../text/training/README.md)

`lunar transcribe` needs a speech program of your own. [Add one](extensions.md)

## When a file won't open

Formats depend on the codecs and Qt plugins your distribution ships. Fedora's `noopenh264` package, for example, is a placeholder that can't decode H.264. Replace it with the real `openh264`, or `libopenh264-8` on openSUSE, and those files play.

Encrypted files, live streams that can't seek and videos with keyframes far apart limit seeking and reverse playback.
