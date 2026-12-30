<p align="center">
  <img src="assets/lunar.svg" width="200" height="200" alt="lunar">
  <img src="docs/images/plus.svg" width="96" height="200" alt="plus">
  <img src="assets/solar.svg" width="200" height="200" alt="solar">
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

[Install](#install) · [solar guide](docs/solar.md) · [lunar guide](docs/lunar.md) · [Print shortcuts](capture/examples/README.md) · [Make it yours](docs/build.md)

![Hold Print, resize the region, highlight the hillside and draw an arrow in solar](docs/images/print.webp)

</div>

It was Anaxagoras who taught that whatever the moon shows us was first given to it by the sun. The sun itself, he said, was only a burning stone, though larger than the Peloponnese, and for this he was charged with impiety and ended his days in exile. One may learn from it that people will forgive you for being wrong much sooner than they will forgive you for explaining the light.

Later, in the *Republic*, Plato asks us to picture prisoners who have been chained in a cave since childhood, facing a wall, while shadows pass across it. To the prisoners this is simply the world. Then one of them is set free, climbs out into the day, and at first can't bear to look at the sun, which had been the cause of everything there was to see. And what do the others say when the prisoner returns to tell them? That the trip has ruined a perfectly good pair of eyes.

You are reading this on a wall.

It has, admittedly, an excellent refresh rate. And yet your whole day passes over it as shadows do, and very little of it can be called back. We must therefore separate two acts that ordinary language treats as one. The first is to take in what is there before it goes, and this belongs to the sun, by whose light alone a thing can be seen at all. The second is to return to what was taken in, in order to understand it. This belongs to the moon, which makes nothing of its own but gives back at night what the day was too busy to look at.

Now, neither of the two is complete by itself. Kant wrote that thoughts without content are empty, intuitions without concepts blind, and in the same way a viewer with nothing to show is empty, while a screenshot that nobody ever opens is blind.

It follows that **solar** takes the screenshots and **lunar** opens them.

## The less Greek version

I was tired of gwenview and satty.

I had one program for drawing on a screenshot and then another one for looking at it afterwards, and both were slow. I'd press Print and wait for a window to show up, and by the time it did, the menu I wanted to show somebody had already closed. So then I'd open the menu again and press the key a little faster, as if that was the problem.

In the end I wrote my own, and that also turned into two programs, which I realise doesn't help my argument.

At least these two know about each other, though. solar captures stuff and lunar opens it, and you can edit it in either one because they share the same drawing tools. So if you only need one, just install one. It's linux only by the way, because getting this right on every linux desktop was plenty of work already.

## Install

I haven't published the packages yet, so for the moment it's [make and make install](#build-it-yourself).

Once they're out, they'll be in [sweethome](https://github.com/clover1417/sweethome), which is where I put all my apps, for both x86_64 and arm64. One line adds it and installs both apps, and after that the updates arrive with the rest of your system. On debian 12, ubuntu 24.04, mint 22 or anything newer, and on fedora and opensuse tumbleweed, it's this one:

```sh
curl -fsSL https://raw.githubusercontent.com/clover1417/sweethome/main/setup.sh | sudo bash -s lunar-media solar
```

arch and cachyos only install what you name, so there it gets a bit longer:

```sh
curl -fsSL https://raw.githubusercontent.com/clover1417/sweethome/main/setup.sh | sudo bash -s lunar-playback solar-record lunar-text lunar-ocr-data
```

Installing doesn't touch your shortcuts or default apps, so the Print key keeps doing whatever it did before. If you want to give it to solar, copy the lines for [hyprland, sway, i3, plasma or gnome](capture/examples/README.md).

You may wonder why it's called `lunar-media`. Well, debian already has a [`lunar`](https://packages.debian.org/stable/lunar), which converts dates to the Chinese calendar, and that happens to be a lunisolar calendar, so I can't really complain. The command is still `lunar` though, so on debian you can only have one of the two installed.

If you want only one of them, leave the other name out, you can always add it later. On arch every part is its own package, so there you [pick from the list](docs/build.md#packages).

For any other distro, the [latest release](https://github.com/clover1417/lunisolar/releases/latest) has a `.tar.gz`. Unpack it, install qt 6 and mpv from your distro, then run `./lunar` or `./solar`.

## One key

This is the part I wanted from the start:

| Press | What happens |
| --- | --- |
| **Print** | The screenshot is saved and copied. A notification tells you. No window opens |
| **Hold Print** | The screen freezes. Drag a region, draw on it, press Enter |
| **Ctrl+Print** | Drag a region, let go, and it is already open in the editor |
| **Shift+Print** | Only the window you are using |

Click the notification to open the picture, or [change what that click does](docs/solar.md#settings).

The freeze is what finally fixed the waiting for me. Everything stops the moment you hold the key, so the menu stays open and you can take your time with the corners. The edges also snap to nearby windows, unless you hold **Alt**.

While you're there, **Copy**, **Search** and **Extract text** are in the top corner, and if there's a QR code in your region you get a button for its link too. And when you only want a color, `solar color` picks one from anywhere on the screen.

## Recording

![Screen, Window and Region beside the recording preview](docs/images/record.webp)

Press **Super+Shift+R**, choose what to record, and when you're done press the same keys again to stop. If you always record the same thing, **Super+Alt+R** skips the choosing and starts with whatever you used last time. And if the screen is already frozen, you can switch to **Record** right there, so it keeps the region you drew.

Sound, microphone and camera are all on that panel. **Record** gives you a countdown first, while **Record now** or **Ctrl+Enter** starts right away. Once it's recording, double-click the timer or hold **Print** to pause or stop. Just keep in mind that a recording of the full screen can include the timer and your notifications, so if somebody else is going to see it, turn those off first. [All the recording controls](docs/solar.md#recording)

If you only need the sound there's **Solar Voice Recorder** (`solar voice`), and for just the webcam there's **Solar Camera** (`solar camera`).

Of course nobody presses record before the funny thing happens, and that's what replay is for. You leave it running, and then when something happens you save the last half minute after the fact:

```sh
solar record --replay 30
solar record save        # from another terminal
```

Then click the notification to open what you saved, or run `solar record last`.

## Opening things

![Play a video, take a frame from it, draw an arrow, move it onto the moon, then erase only the middle of a pen stroke in lunar](docs/images/lunar.webp)

`lunar ~/Pictures` opens a folder, and from there everything opens in the same window. Escape always takes you one step back, I was strict about that one.

In most tools an arrow becomes part of the picture as soon as you've drawn it, so if it points at the wrong thing you get to start over. Here every line stays separate, which means you can still move it later, or erase half of it, and the picture under it is untouched.

![Changing the size and color of a label on a photo in lunar](docs/images/editor.webp)

Be a bit careful with blur and pixelate though, because somebody with enough patience can sometimes read what's under them. For a password, use **Black out**.

Videos work too. Drag the two ends of the timeline to where you want them and export. And if you only need one frame, the camera button turns the one you're looking at into a picture you can edit. Exports are always new files, so the original stays as it was.

## In a terminal

![A video paused in kitty with a timeline, seek buttons, speed and volume under it](docs/images/terminal.webp)

Nobody asked for a video player inside a terminal, but I made one anyway. Run `lunar tui ~/Videos` in kitty, then `Space` pauses and `?` shows the other keys. It also works in other terminals, it just looks a lot rougher there.

For scripts, there are plain commands:

```sh
lunar play film.mkv --start 1:20 --speed 1.25 --volume 65
lunar play film.mkv --loop 02:00..02:09 --reverse
lunar export film.mkv clip.mp4 --start 12.5 --end 18
lunar ocr receipt.jpg
```

## With both installed

When you have both, Ctrl+Print opens the picture straight in lunar, and lunar gets buttons for **Capture area** and **Record**. It also doesn't matter anymore if you type `lunar` or `solar`, since both names reach both apps.

## Privacy

Nothing leaves your computer by itself. Even the text recognition runs locally, and it can read Vietnamese, English, Greek and Cyrillic in the same picture.

There are two buttons that do send something, but only when you press them. **Search** sends your picture to google lens the moment you click, so look at what's in it first. **Translate** opens google translate with the text it read. If you don't want them, you can [turn them off or put your own script there](docs/extensions.md).

## Known limits

- solar has no scenes and no live streaming.
- gnome on wayland asks for [permission first](docs/portal.md). It may keep its own copy of the full screenshot.
- Some desktops only report that a key was pressed, never that you let go, so solar can't tell a tap from a hold there. Holding needs [its own shortcut](capture/examples/README.md#kde-plasma-and-gnome) on those.
- Chinese, Japanese, Korean and Arabic need the [larger text model](text/README.md#mixed-script-images).
- Playing a long video backward can stutter when its keyframes are far apart.

## Settings

Press **Ctrl+,** or run `lunar preferences` or `solar preferences`. It doesn't matter which app you do it in, because the search finds the settings of both. Nothing changes until you choose **Save**.

You can also do it from the command line:

```sh
solar config list                            # every setting, what it is now, what it means
solar config set record.microphone default
lunar config set record.fps 120              # Solar's setting, from Lunar's command
```

Each app keeps its own file, so if you remove one, the other doesn't notice. You can edit them by hand too. solar checks a changed file before it uses it, so a typo won't break your Print key. [All about settings](docs/build.md#settings)

## Build it yourself

You need rust 1.89, qt 6.4, python 3.9, cmake, ninja and make. [Here's the full list](docs/build.md#what-you-need). Then:

```sh
make
make install
```

That puts `lunar` and `solar` in `~/.local/bin`. If you only want one of them, run `make install APPS=solar` (or `APPS=lunar`).

If you want to change something and send it back, start with [CONTRIBUTING.md](CONTRIBUTING.md). This is where everything is:

| Folder | What's in it |
| --- | --- |
| [src/](src) | rust: the `lunar` and `solar` commands, settings, export |
| [gui/](gui) | lunar's window, in qt quick and C++ |
| [capture/](capture) | solar: the frozen screen, the drawing tools, recording |
| [recorder/](recorder) | rust: gets frames from the compositor to the video encoder |
| [text/](text) | Text recognition, and how the model was trained |
| [docs/](docs) | Guides, and [what was tested on which desktop](docs/desktop-matrix.md) |

Most of the hard work underneath is [mpv](https://mpv.io), [ffmpeg](https://ffmpeg.org), [tesseract](https://github.com/tesseract-ocr/tesseract) and [wl-screenrec](https://github.com/rosalyntg/wl-screenrec), which `recorder/` started from.

## License

[GPL 3 or later](LICENSE), so change what you like. When you pass your version on, its source has to come along. What `recorder/` took from wl-screenrec stays under [Apache 2.0](recorder/LICENSE), same for the [text model](text/models/TESSDATA-LICENSE).
