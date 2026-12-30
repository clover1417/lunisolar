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

![Hold Print, resize the region, highlight the hillside and draw an arrow in solar](docs/images/print.webp)

</div>

It was Anaxagoras who taught that whatever the moon shows us was first given to it by the sun. The sun itself, he said, was a burning stone larger than the Peloponnese. For this he was charged with impiety. He ended his days in exile. People will forgive you for being wrong much sooner than they will forgive you for explaining the light.

In the *Republic*, Plato asks us to picture prisoners who have been chained in a cave since childhood, facing a wall. Shadows pass across it. To the prisoners this is the world. One of them is set free, climbs out into the day, and at first can't bear to look at the sun, which had been the cause of everything there was to see. What do the others say when the prisoner returns to tell them? That the trip has ruined a perfectly good pair of eyes.

You are reading this on a wall.

It has an excellent refresh rate. Your whole day passes over it, as shadows do, and very little of it can be called back. We must therefore separate two acts that ordinary language treats as one. The first is to take in what is there before it goes. This belongs to the sun, by whose light alone a thing can be seen at all. The second is to return to what was taken in and understand it. This belongs to the moon, which makes nothing of its own but gives back at night what the day was too busy to look at.

Neither is complete by itself. Kant wrote that thoughts without content are empty, intuitions without concepts blind. In the same way a viewer with nothing to show is empty. A screenshot that nobody ever opens is blind.

It follows that **solar** takes the screenshots and **lunar** opens them.

## The less Greek version

I was tired of gwenview and satty.

I had one program for drawing on a screenshot and another one for looking at it afterwards. Both slow. I'd press Print, wait for a window to show up, and by then the menu I wanted to show somebody had closed. So I'd open the menu again and press the key a little faster, as if that was the problem.

So I wrote my own. It also ended up as two programs, which I realise doesn't help my argument.

At least these two know about each other. Solar captures stuff. Lunar opens it, and you can edit it in either one because they share the same drawing tools. If you only need one, install one. Linux only, by the way. Getting this right on every linux desktop was plenty of work already.

## Install

I haven't published the packages yet! For the moment it's [make and make install](#build-it-yourself).

They'll be in [sweethome](https://github.com/clover1417/sweethome), where I put all my apps, for x86_64 and ARM64. Add it once, updates arrive with the rest of your system:

```sh
curl -fsSL https://raw.githubusercontent.com/clover1417/sweethome/main/setup.sh | sudo bash
```

| System | Install |
| --- | --- |
| debian 12, ubuntu 24.04, mint 22 or newer | `sudo apt install lunar-media solar` |
| fedora | `sudo dnf install lunar-media solar` |
| opensuse tumbleweed | `sudo zypper install lunar-media solar` |
| arch, cachyos | `sudo pacman -Syu lunar-playback solar-record lunar-text lunar-ocr-data` |

Installing doesn't touch your shortcuts or default apps, so the Print key keeps doing what it did before. To give it to solar, copy the lines for [hyprland, sway, i3, plasma or gnome](capture/examples/README.md).

Why `lunar-media`? Because debian already has a [`lunar`](https://packages.debian.org/stable/lunar). That one converts dates to the Chinese calendar, which happens to be a lunisolar calendar, so I can't really complain. The command is still `lunar` though, so debian can only keep one of the two installed.

Want only one of them? Leave the other name out, you can add it later. On arch every part is a separate package, so [pick from the list](docs/build.md#packages).

For any other distro, the [latest release](https://github.com/clover1417/lunisolar/releases/latest) has a `.tar.gz`. Unpack it, install qt 6 and mpv from your distro, run `./lunar` or `./solar`.

## One key

This is the part I wanted from the start:

| Press | What happens |
| --- | --- |
| **Print** | The screenshot is saved and copied. A notification tells you. No window opens |
| **Hold Print** | The screen freezes. Drag a region, draw on it, press Enter |
| **Ctrl+Print** | Drag a region, let go, and it is already open in the editor |
| **Shift+Print** | Only the window you are using |

Click the notification to open the picture, or [change what that click does](docs/solar.md#settings).

The freeze is what fixed the waiting for me. Everything stops the moment you hold the key, so the menu stays open while you take your time with the corners. The edges snap to nearby windows. Hold **Alt** if you don't want that.

**Copy**, **Search** and **Extract text** are in the top corner of the same screen. If there's a QR code in your region you get a button for its link too. Only want a color? `solar color` picks one from anywhere on the screen.

## Recording

![Screen, Window and Region beside the recording preview](docs/images/record.webp)

Press **Super+Shift+R**, choose what to record, press the same keys again to stop. **Super+Alt+R** skips the choosing and starts with whatever you used last time. If the screen is already frozen, switch to **Record** there and it keeps the region you drew.

Sound, microphone and camera are all on that panel. **Record** starts after a countdown, **Record now** or **Ctrl+Enter** starts right away. While it's recording, double-click the timer or hold **Print** to pause or stop. A recording of the full screen can include the timer and your notifications, so turn those off first if somebody else is going to see it. [All the recording controls](docs/solar.md#recording)

For sound only there's **Solar Voice Recorder** (`solar voice`). For just the webcam, **Solar Camera** (`solar camera`).

Nobody presses record before the funny thing happens. That's what replay is for. Leave it running, then save the last half minute after the fact:

```sh
solar record --replay 30
solar record save        # from another terminal
```

Click the notification to open what you saved, or run `solar record last`.

## Opening things

![Play a video, take a frame from it, draw an arrow, move it onto the moon, then erase only the middle of a pen stroke in lunar](docs/images/lunar.webp)

`lunar ~/Pictures` opens a folder. Everything in it opens in the same window, and Escape always takes you one step back. I was strict about that one.

In most tools an arrow becomes part of the picture as soon as you've drawn it. Points at the wrong thing? Start over. Here every line stays separate, so you can still move it or erase half of it later. The picture under it is untouched.

![Changing the size and color of a label on a photo in lunar](docs/images/editor.webp)

Be careful with blur and pixelate. Somebody with enough patience can sometimes read what's under them. For a password, use **Black out**.

For a video, drag the two ends of the timeline and export. The camera button turns the frame you're looking at into a picture you can edit. Exports are always new files, the original stays as it was.

## In a terminal

![A video paused in kitty with a timeline, seek buttons, speed and volume under it](docs/images/terminal.webp)

Nobody asked for a video player inside a terminal. I made one anyway. Run `lunar tui ~/Videos` in kitty, `Space` pauses and `?` shows the other keys. It works in other terminals too, just a lot rougher (sixel or colored blocks).

For scripts, there are plain commands:

```sh
lunar play film.mkv --start 1:20 --speed 1.25 --volume 65
lunar play film.mkv --loop 02:00..02:09 --reverse
lunar export film.mkv clip.mp4 --start 12.5 --end 18
lunar ocr receipt.jpg
```

## With both installed

Ctrl+Print opens the picture straight in lunar. Lunar gets **Capture area** and **Record** buttons. You can also type `lunar` or `solar`, whichever comes to mind first, both reach both apps.

## Privacy

Nothing leaves your computer by itself. Text recognition runs locally, with one model that reads Vietnamese, English, Greek and Cyrillic in the same picture.

Two buttons do send something, only when you press them. **Search** sends your picture to google lens the moment you click, so look at what's in it first. **Translate** opens google translate with the text it read. You can [turn them off or put your own script there](docs/extensions.md).

## Known limits

- Solar has no scenes and no live streaming.
- GNOME on wayland asks for [permission first](docs/portal.md). It may keep its own copy of the full screenshot.
- Some desktops only report that a key was pressed, never that you let go. Solar can't tell a tap from a hold there, so holding needs [its own shortcut](capture/examples/README.md#kde-plasma-and-gnome).
- Chinese, Japanese, Korean and Arabic need the [larger text model](text/README.md#mixed-script-images).
- Playing a long video backward can stutter when its keyframes are far apart.

## Settings

Press **Ctrl+,** or run `lunar preferences` or `solar preferences`. Both apps are in the same search. Nothing changes until you choose **Save**.

Or from the command line:

```sh
solar config list                            # every setting, what it is now, what it means
solar config set record.microphone default
lunar config set record.fps 120              # Solar's setting, from Lunar's command
```

Each app keeps its own file, so removing one doesn't touch the other. Edit them by hand if you like. Solar checks a changed file before using it, a typo won't break your Print key. [All about settings](docs/build.md#settings)

## Build it yourself

You need rust 1.89, qt 6.4, python 3.9, cmake, ninja and make. [Here's the full list](docs/build.md#what-you-need). Then:

```sh
make
make install
```

That puts `lunar` and `solar` in `~/.local/bin`. For only one of them it's `make install APPS=solar` (or `APPS=lunar`).

Want to change something and send it back? Start with [CONTRIBUTING.md](CONTRIBUTING.md). The folders:

| Folder | What's in it |
| --- | --- |
| [src/](src) | Rust: the `lunar` and `solar` commands, settings, export |
| [gui/](gui) | Lunar's window, in qt quick and C++ |
| [capture/](capture) | Solar: the frozen screen, the drawing tools, recording |
| [recorder/](recorder) | Rust: gets frames from the compositor to the video encoder |
| [text/](text) | Text recognition, and how the model was trained |
| [docs/](docs) | Guides, and [what was tested on which desktop](docs/desktop-matrix.md) |

Most of the hard work underneath is [mpv](https://mpv.io), [ffmpeg](https://ffmpeg.org), [tesseract](https://github.com/tesseract-ocr/tesseract) and [wl-screenrec](https://github.com/rosalyntg/wl-screenrec), which `recorder/` started from.

## License

[GPL 3 or later](LICENSE). Change what you like. If you pass your version on, its source has to come along. What `recorder/` took from wl-screenrec stays under [Apache 2.0](recorder/LICENSE), same for the [text model](text/models/TESSDATA-LICENSE).
