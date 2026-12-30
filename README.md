<p align="center">
  <img src="assets/lunar.svg" width="200" height="200" alt="Lunar">
  <img src="docs/images/plus.svg" width="96" height="200" alt="plus">
  <img src="assets/solar.svg" width="200" height="200" alt="Solar">
</p>

<h1 align="center">Lunar and Solar</h1>

<div align="center">

I have a moon. I have a sun.<br>
**Uh! Lunisolar.**

I have a screen. I have a Print key.<br>
**Uh! Screenshot.**

Lunisolar. Screenshot.<br>
**Uh! Screen-lunisolar-shot.**

There's a dance that goes with it. Be glad this is a text file.

...The moon has no light of its own. Athens knew this by the fifth century BC.

[Install](#install) · [Solar guide](docs/solar.md) · [Lunar guide](docs/lunar.md) · [Print shortcuts](capture/examples/README.md) · [Make it yours](docs/build.md)

![Hold Print, resize the region, highlight the hillside and draw an arrow in Solar](docs/images/print.webp)

</div>

It was Anaxagoras who taught that whatever the moon shows us was first given to it by the sun. He also taught that the sun was a burning stone, larger than the Peloponnese. For this he was charged with impiety, and he ended his days in exile. People will forgive you for being wrong much sooner than they will forgive you for explaining the light.

In the *Republic*, Plato asks us to picture prisoners who have been chained in a cave since childhood, facing a wall. Shadows pass across it. The prisoners give the shadows names, they hold small contests over which one will come next, and they take them for the world. One prisoner is set free and climbs out into the day, and at first can't bear to look at the sun, which had been the cause of everything there was to see. When the prisoner returns to tell the others, they conclude that the trip has ruined a perfectly good pair of eyes.

You are reading this on a wall.

It has an excellent refresh rate. The shadows on it are your work, your friends, a film stopped on somebody's face, a message you meant to answer. They pass, as shadows do, and very few of them can be called back. We must therefore separate two acts that ordinary language treats as one. The first is to take in what is there before it goes, and this belongs to the sun, by whose light alone a thing can be seen at all. The second is to return to what was taken in, to turn it over, and to understand it. This belongs to the moon, which makes nothing, claims nothing, and gives back at night what the day was too busy to look at.

Neither is complete by itself. Kant wrote that thoughts without content are empty, and intuitions without concepts are blind. In the same way, a viewer with nothing to show is empty, and a screenshot that nobody ever opens is blind.

It follows that **Solar** takes the screenshots and **Lunar** opens them.

## The less Greek version

I was tired of Gwenview and Satty.

I had one program for drawing on a screenshot and another one for looking at it afterwards. Both were slow, and between them they still missed half of what I wanted from one key. The waiting was the worst part. I'd press Print, wait for a window to show up, and by then the menu I wanted to show somebody had closed, or the video had moved on to the next scene. So I'd go back, open the menu again and press the key a little faster, as if that was the problem.

So I wrote my own, and it also ended up as two programs, which I realise doesn't help my argument.

The difference is that these two know about each other. Solar captures the screen, a window, your camera or your voice. Lunar opens what you already have, plays it and lets you edit it. They share the same drawing tools and open each other when it makes sense, and you can install only one of them if that's all you need. Both are for Linux only. Getting this right on every Linux desktop was plenty of work already.

## Install

I haven't published the packages yet, so for the moment it's [make and make install](#build-it-yourself).

They'll be there for x86_64 and ARM64, from [sweethome](https://github.com/clover1417/sweethome), where I publish all my apps. Add it once, and updates arrive with the rest of your system:

```sh
curl -fsSL https://raw.githubusercontent.com/clover1417/sweethome/main/setup.sh | sudo bash
```

| System | Install |
| --- | --- |
| Debian 12, Ubuntu 24.04, Mint 22 or newer | `sudo apt install lunar-media solar` |
| Fedora | `sudo dnf install lunar-media solar` |
| openSUSE Tumbleweed | `sudo zypper install lunar-media solar` |
| Arch, CachyOS | `sudo pacman -Syu lunar-playback solar-record lunar-text lunar-ocr-data` |

Installing doesn't change your shortcuts or your default apps, so the Print key keeps doing what it did before. To give it to Solar, copy the lines for [Hyprland, Sway, i3, Plasma or GNOME](capture/examples/README.md).

The package is called `lunar-media` because Debian already has a [`lunar`](https://packages.debian.org/stable/lunar). That one converts dates to the Chinese calendar, which happens to be a lunisolar calendar, so I can't really complain. The command is still `lunar`, and because of that Debian can only keep one of the two installed.

If you want only one of them, leave the other name out. You can add it later. On Arch every part is a separate package, so [pick from the list](docs/build.md#packages).

For any other distro, the [latest release](https://github.com/clover1417/lunisolar/releases/latest) has a `.tar.gz`. Unpack it and run `./lunar` or `./solar`. It uses the Qt 6 and mpv from your system, so those have to be installed.

## One key

This is the part I wanted from the start:

| Press | What happens |
| --- | --- |
| **Print** | The screenshot is saved and copied. A notification tells you. No window opens |
| **Hold Print** | The screen freezes. Drag a region, draw on it, press Enter |
| **Ctrl+Print** | Drag a region, let go, and it is already open in the editor |
| **Shift+Print** | Only the window you are using |

Click the notification to open the picture, or [change what that click does](docs/solar.md#settings).

The freeze is what fixed the waiting for me. Everything stops the moment you hold the key, so the menu stays open and the video stays on the frame you wanted. You can take your time and drag the corners again if you got them wrong. The edges snap to nearby windows, and holding **Alt** turns that off when you need one exact pixel.

**Copy**, **Search** and **Extract text** are in the top corner of the same screen. If there's a QR code with a link in your region, you also get a button that opens the link. And if all you want is a color, `solar color` picks one from anywhere on the screen and copies the hex.

## Recording

![Screen, Window and Region beside the recording preview](docs/images/record.webp)

Press **Super+Shift+R**, choose a screen, a window or a region, and press the same keys again to stop. **Super+Alt+R** skips the choosing and starts with whatever you used last time. If the screen is already frozen, switch to **Record** there and it keeps the region you drew.

Before it starts you pick the sound and the microphone. To show your camera in a corner, turn on **Camera** and click its name to change the size and position. **Record** starts after a countdown, **Record now** or **Ctrl+Enter** starts right away. You can drag the timer out of the way. Double-click it, or hold **Print**, for Pause, microphone and Stop. A recording of the full screen can include the outline, the timer and your notifications, so turn those off first if somebody else is going to see it. [All the recording controls](docs/solar.md#recording)

There's also **Solar Voice Recorder** (`solar voice`) for sound only, and **Solar Camera** (`solar camera`) for recording your webcam without the screen.

Nobody presses record before the funny thing happens. For that there's replay. Leave it running, and save the last half minute after the fact:

```sh
solar record --replay 30
solar record save        # from another terminal
```

Click the desktop notification to open what you saved. **More**, or `solar record last`, gets you playback, trimming, copying and the rest.

## Opening things

![Play a video, take a frame from it, draw an arrow, move it onto the moon, then erase only the middle of a pen stroke in Lunar](docs/images/lunar.webp)

`lunar ~/Pictures` opens a folder. Pictures, video and audio all open in the same window, and Escape always takes you one step back. I was strict about that one.

In most tools an arrow becomes part of the picture as soon as you've drawn it, and if it points at the wrong thing you start over. Here every line stays separate. You can come back to it, move it, scale it, or erase only the piece that crossed somebody's face, and the picture under it is still there.

![Changing the size and color of a label on a photo in Lunar](docs/images/editor.webp)

Be careful with blur and pixelate. Somebody with enough patience can sometimes read what's under them. For a password, use **Black out**.

For a video, drag the two ends of the timeline and export. The camera button takes the frame you're looking at and turns it into a picture you can edit. Every export is a new file, and the original stays as it was.

## In a terminal

![A video paused in Kitty with a timeline, seek buttons, speed and volume under it](docs/images/terminal.webp)

Nobody asked for a video player inside a terminal, and I made one anyway. It has thumbnails, a timeline you can drag, speed and volume. Run `lunar tui ~/Videos` in Kitty. `Space` pauses and `?` shows the other keys. Terminals without Kitty graphics get Sixel or colored blocks, which look a lot rougher.

For scripts, there are plain commands:

```sh
lunar play film.mkv --start 1:20 --speed 1.25 --volume 65
lunar play film.mkv --loop 02:00..02:09 --reverse
lunar export film.mkv clip.mp4 --start 12.5 --end 18
lunar ocr receipt.jpg
```

## With both installed

Ctrl+Print opens the picture straight in Lunar, Lunar gets **Capture area** and **Record** buttons, and either command, `lunar` or `solar`, reaches both apps.

## Privacy

Nothing leaves your computer by itself. Text recognition runs locally, with one model that reads Vietnamese, English, Greek and Cyrillic in the same picture.

Two buttons do send something, and only when you press them. **Search** sends the edited region, picture or current video frame to Google Lens in your browser, and it does that as soon as you click, so look at what's in the picture first. **Translate** opens Google Translate with the text it read. If you don't want either of them, you can [turn them off or put your own script there](docs/extensions.md).

## Known limits

- Solar has no scenes and no live streaming.
- GNOME on Wayland asks for [permission first](docs/portal.md), and it may keep its own copy of the full screenshot.
- Some desktops only report that a key was pressed and never that you let go. Solar can't tell a tap from a hold on those, so holding needs [its own shortcut](capture/examples/README.md#kde-plasma-and-gnome) there.
- Chinese, Japanese, Korean and Arabic need the [larger text model](text/README.md#mixed-script-images).
- Playing a long video backward can stutter when its keyframes are far apart.

## Settings

Press **Ctrl+,** or run `lunar preferences` or `solar preferences`. The search covers the settings of both apps, and nothing changes until you choose **Save**.

It all works from the command line too:

```sh
solar config list                            # every setting, what it is now, what it means
solar config set record.microphone default
lunar config set record.fps 120              # Solar's setting, from Lunar's command
```

Each app keeps its own file, so removing one doesn't touch the settings of the other. You can also edit the files by hand. Solar checks a changed file before using it, so a typo won't break your Print key. [All about settings](docs/build.md#settings)

## Build it yourself

You need Rust 1.89, Qt 6.4, Python 3.9, CMake, Ninja and Make. [Here's the full list](docs/build.md#what-you-need). Then:

```sh
make
make install
```

That puts `lunar` and `solar` in `~/.local/bin`. If you only want one, `make install APPS=solar` or `APPS=lunar` does just that.

If you want to change something and send it back, start with [CONTRIBUTING.md](CONTRIBUTING.md). The folders:

| Folder | What's in it |
| --- | --- |
| [src/](src) | Rust: the `lunar` and `solar` commands, settings, export |
| [gui/](gui) | Lunar's window, in Qt Quick and C++ |
| [capture/](capture) | Solar: the frozen screen, the drawing tools, recording |
| [recorder/](recorder) | Rust: gets frames from the compositor to the video encoder |
| [text/](text) | Text recognition, and how the model was trained |
| [docs/](docs) | Guides, and [what was tested on which desktop](docs/desktop-matrix.md) |

Most of the hard work underneath is [mpv](https://mpv.io), [FFmpeg](https://ffmpeg.org), [Tesseract](https://github.com/tesseract-ocr/tesseract) and [wl-screenrec](https://github.com/rosalyntg/wl-screenrec), which `recorder/` started from.

## License

[GPL 3 or later](LICENSE). Change what you like, and if you pass your version on, pass on its source too. What `recorder/` took from wl-screenrec stays under [Apache 2.0](recorder/LICENSE), and so does the [text model](text/models/TESSDATA-LICENSE).
