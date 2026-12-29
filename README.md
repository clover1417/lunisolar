```text
       .#.     ....                                                    .##########.
    .###.    .@@@@@@@       ##     ##  ## ##  ##  ####  #####       .#=#######===####.
  .####      @@@@@@@@.      ##     ##  ## ### ## ##  ## ##  ##    .##=.###============#.
 .#####      @@@@@@@@       ##     ##  ## ###### ###### #####    .##== ##==..    ..#####.
.#####.       ..@@@.        ##     ##  ## ## ### ##  ## ## ##   .##=== .. .@@@@. .=######.
#######           ..====%.  ######  ####  ##  ## ##  ## ##  ##  ###===   @@@@@@@@ .===####
########      .=====%%%%%%                                      ###===. .@@@@@@@@. .===###
#########. .======%%%%%%%%   #####  ####  ##      ####  #####   ####===. @@@@@@@@   ===###
.=######========%%%%%%%%%.  ##     ##  ## ##     ##  ## ##  ##  .######=. .@@@@. .. ===##.
 .============%%%%%%%%%%.    ####  ##  ## ##     ###### #####    .#####..    ..==## ==##.
  .========%%%%%%%%%%%%.        ## ##  ## ##     ##  ## ## ##     .#============###.=##.
    .%%%%%%%%%%%%%%%%.      #####   ####  ###### ##  ## ##  ##      .####===#######=#.
       .%%%%%%%%%%.                                                    .##########.
```

I have a moon. I have a sun.

Uh!

Lunisolar.

The moon has no light of its own. This was understood in Athens in the fifth century BC, when Anaxagoras taught that whatever the moon shows us was first given to it by the sun. He also taught that the sun was a burning stone, larger than the Peloponnese. For this he was charged with impiety, and he ended his days in exile. People will forgive you for being wrong much sooner than they will forgive you for explaining the light.

In the *Republic*, Plato asks us to picture prisoners who have been chained in a cave since childhood, facing a wall. Shadows pass across it. The prisoners give the shadows names, they hold small contests over which one will come next, and they take them for the world. One prisoner is set free and climbs out into the day, and at first can't bear to look at the sun, which had been the cause of everything there was to see. When the prisoner returns to tell the others, they conclude that the trip has ruined a perfectly good pair of eyes.

You are reading this on a wall.

It has an excellent refresh rate. The shadows on it are your work, your friends, a film stopped on somebody's face, a message you meant to answer. They pass, as shadows do, and very few of them can be called back. We must therefore separate two acts that ordinary language treats as one. The first is to take in what is there before it goes, and this belongs to the sun, by whose light alone a thing can be seen at all. The second is to return to what was taken in, to turn it over, and to understand it. This belongs to the moon, which makes nothing, claims nothing, and gives back at night what the day was too busy to look at.

Neither is complete by itself. Kant wrote that thoughts without content are empty, and intuitions without concepts are blind. In the same way, a viewer with nothing to show is empty, and a screenshot that nobody ever opens is blind.

It follows that **Solar** takes the screenshots and **Lunar** opens them.

![Hold Print, resize the region, highlight the hillside and draw an arrow in Solar](docs/images/print.webp)

[Install](#install) · [Solar guide](docs/solar.md) · [Lunar guide](docs/lunar.md) · [Print shortcuts](capture/examples/README.md) · [Make it yours](docs/build.md)

## The less Greek version

I was tired of Gwenview and Satty.

A screenshot should be the easiest thing a computer does. You press the key that has Print written on it, and you get a picture. What I had was one program for drawing on the picture and another program for looking at it afterwards, both of them slow, and between the two of them they still missed half of what I wanted from that one key. You know the feeling. You press it, you wait, and by the time a window shows up, the thing you wanted to show somebody has gone home. The menu closed. The video moved on to a frame where everybody has their eyes shut. So you go back, you open the menu again, you press the key a little faster this time, as if that was the problem.

So I wrote my own. And because I apparently learn nothing, it's also two programs.

In my defense, these two know each other. Solar captures whatever is in front of you: the screen, a window, your camera, your voice. Lunar opens what you already have, plays it and lets you change it. They draw with the same pens, they open each other when it makes sense, and you can still live with only one of them. They're both for Linux, and only for Linux, because doing this properly on every Linux desktop turned out to be plenty.

## Install

It works on x86_64 and ARM64. You add [sweethome](https://github.com/clover1417/sweethome) first, and you only do it once. It's the house all my apps live in, and after that your package manager keeps them updated with everything else.

```sh
curl -fsSL https://raw.githubusercontent.com/clover1417/sweethome/main/setup.sh | sudo bash
```

| System | Install |
| --- | --- |
| Debian 12, Ubuntu 24.04, Mint 22 or newer | `sudo apt install lunar-media solar` |
| Fedora | `sudo dnf install lunar-media solar` |
| openSUSE Tumbleweed | `sudo zypper install lunar-media solar` |
| Arch, CachyOS | `sudo pacman -Syu lunar-playback solar-record lunar-text lunar-ocr-data` |

Nothing you already have gets touched. Your shortcuts and your default apps stay the way they were, so the Print key won't change hands until you say so. When you're ready, copy the lines for [Hyprland, Sway, i3, Plasma or GNOME](capture/examples/README.md).

You may be wondering why the package is called `lunar-media`. It turns out Debian already has a [`lunar`](https://packages.debian.org/stable/lunar). It converts dates to the Chinese calendar, which is a lunisolar calendar, and it tells you which animal your year belongs to. I couldn't have made that up. It was there first and it knows things mine never will, so mine took the longer name. The command is still `lunar`, which means Debian can only keep one of the two installed, and you'll have to choose between your pictures and your animal.

Want just one of my two? Leave the other name out. Add it later and they'll find each other. On Arch every part has a name of its own, so [pick from the list](docs/build.md#packages).

If your distro isn't in the table, or it's a computer where you can't install anything, the [latest release](https://github.com/clover1417/lunar-solar/releases/latest) has a `.tar.gz`. Unpack it and run `./lunar` or `./solar`. It borrows the Qt 6 and mpv your system already has.

## One key

This is the part I wanted from the start, and all of it lives on one key:

| Press | What happens |
| --- | --- |
| **Print** | The screenshot is saved and copied. A notification tells you. No window opens |
| **Hold Print** | The screen freezes. Drag a region, draw on it, press Enter |
| **Ctrl+Print** | Drag a region, let go, and it is already open in the editor |
| **Shift+Print** | Only the window you are using |

Click the notification to open the picture. If you'd rather have that click do something else, you choose [what it does](docs/solar.md#settings).

The freeze is the part people don't expect to care about, and then they do. Everything stops the moment you hold the key. The menu stays open. The video stays on the frame you wanted, with everybody's eyes open. Nothing is running away from you anymore, so you can take your time, get it wrong, and drag the corner again. The edges of your selection snap to nearby windows, and when you want the one pixel right next to the edge, hold **Alt** and they leave you alone.

**Copy**, **Search** and **Extract text** wait in the top corner of the same screen. If there's a QR code with a link inside your region, a button for that link shows up, so you don't have to photograph your own monitor with your phone. And when all you want is a color, `solar color` picks one from anywhere on the screen and copies the hex.

## Recording

![Screen, Window and Region beside the recording preview](docs/images/record.webp)

Press **Super+Shift+R**, choose a screen, a window or a region, and press the same thing again to stop. If you already know what you want, **Super+Alt+R** starts right away with whatever you chose last time. And if you're already looking at a frozen screen, switch to **Record** there and the region you drew comes along with you.

Before it starts you pick the sound and the microphone. To put yourself in the corner, turn on **Camera** and click its name to choose how big you are and where you sit. Then press **Record** and get a countdown, or press **Record now** or **Ctrl+Enter** if countdowns make you nervous. The timer can be dragged out of the way. Double-click it, or hold **Print**, and you get Pause, microphone and Stop. One thing to know: a recording of the full screen can include the outline, the timer and your desktop notifications, so maybe warn your friends. [All the recording controls](docs/solar.md#recording)

There's also **Solar Voice Recorder** (`solar voice`) for when you want to tell yourself something, and **Solar Camera** (`solar camera`) for when you want to look at yourself while doing it.

And then there's the recording you didn't make, because nobody presses record before the funny thing happens. Leave replay running, and when it does happen, save the last half minute after the fact:

```sh
solar record --replay 30
solar record save        # from another terminal
```

Click the desktop notification to open what you saved. **More**, or `solar record last`, gets you playback, trimming, copying and the rest.

## Opening things

![Play a video, take a frame from it, draw an arrow, move it onto the moon, then erase only the middle of a pen stroke in Lunar](docs/images/lunar.webp)

`lunar ~/Pictures` opens a folder. Pictures, video and audio all go in the same window, so you never have to remember which program is the one for which file, and Escape always takes you one step back. Always. I was strict about that one.

Ink stays ink. Most tools let you draw an arrow and then press it into the picture like a flower in a book, and if it points at the wrong person, that's your life now. Here you can come back to any line you drew, move it, scale it, or rub out only the piece that crossed somebody's face, and whatever was under it is still there.

![Changing the size and color of a label on a photo in Lunar](docs/images/editor.webp)

A word about hiding things, because it matters: blur and pixelate can sometimes be read through. They look like a secret, and to the right person with some patience they aren't one. For a password, use **Black out**.

For a video, drag the two ends of the timeline and export. The camera button takes the frame you're looking at and turns it into a picture you can edit. Every export is a new file, and your original is left alone, no matter how confident you were feeling.

## In a terminal

![A video paused in Kitty with a timeline, seek buttons, speed and volume under it](docs/images/terminal.webp)

Did anybody need to watch videos inside a terminal? No. Does it have thumbnails, a timeline you can drag, speed and volume? Yes, of course it does. `lunar tui ~/Videos` is the same idea as the window, without leaving Kitty. `Space` pauses and `?` shows the rest. Other terminals get Sixel or colored blocks, which has a certain charm if you squint.

And for the scripts, or for people who think a mouse is a sign of weakness, everything has a flag:

```sh
lunar play film.mkv --start 1:20 --speed 1.25 --volume 65
lunar play film.mkv --loop 02:00..02:09 --reverse
lunar export film.mkv clip.mp4 --start 12.5 --end 18
lunar ocr receipt.jpg
```

## Better together

With both installed they start finishing each other's sentences. Ctrl+Print opens the picture straight in Lunar, Lunar grows **Capture area** and **Record** buttons, and it stops mattering which of the two commands you type, because either one reaches both apps.

## What leaves your computer

By itself, nothing. Text recognition runs right here, with one model that reads Vietnamese, English, Greek and Cyrillic in the same picture and doesn't stop to ask you which is which.

Two buttons do go outside, and only when you press them. **Search** sends the edited region, picture or current video frame to Google Lens in your browser, and it does that as soon as you click, so look at what's in the picture first. **Translate** opens Google Translate with the text it read. If you don't want either of them, you can [turn them off or put your own script there](docs/extensions.md).

## What they can't do yet

Every philosophy has its limits, and here are ours:

- Solar has no scenes and no live streaming.
- GNOME on Wayland wants [permission first](docs/portal.md), and it may keep its own copy of the full screenshot.
- Some desktops only report that a key was pressed and never that you let go. Solar can't tell a tap from a hold on those, so holding needs [its own shortcut](capture/examples/README.md#kde-plasma-and-gnome) there.
- Chinese, Japanese, Korean and Arabic need the [larger text model](text/README.md#mixed-script-images).
- Playing a long video backward can stutter when its keyframes are far apart. Time was only ever meant to go one way.

## Settings

Press **Ctrl+,** or run `lunar preferences` or `solar preferences`. You can search the settings of every installed app from there, and nothing changes until you choose **Save**. If you've been clicking around and no longer remember what you did, that's what **Cancel** is for.

It all works from the command line too:

```sh
solar config list                            # every setting, what it is now, what it means
solar config set record.microphone default
lunar config set record.fps 120              # Solar's setting, from Lunar's command
```

Each app keeps its own file, so removing one never touches the settings of the other. You can write the files by hand if that's how you like it. Solar notices the change and checks the file before using it, so a typo at midnight can't take your Print key away. [All about settings](docs/build.md#settings)

## Build it yourself

You need Rust 1.89, Qt 6.4, Python 3.9, CMake, Ninja and Make. [Here's the full list](docs/build.md#what-you-need). Then:

```sh
make
make install
```

That puts `lunar` and `solar` in `~/.local/bin`. If you only want one, `make install APPS=solar` or `APPS=lunar` does just that.

And if you'd like to change something and send it back, [CONTRIBUTING.md](CONTRIBUTING.md) walks you through it. This is where everything lives:

| Folder | What's in it |
| --- | --- |
| [src/](src) | Rust: the `lunar` and `solar` commands, settings, export |
| [gui/](gui) | Lunar's window, in Qt Quick and C++ |
| [capture/](capture) | Solar: the frozen screen, the drawing tools, recording |
| [recorder/](recorder) | Rust: gets frames from the compositor to the video encoder |
| [text/](text) | Text recognition, and how the model was trained |
| [docs/](docs) | Guides, and [what was tested on which desktop](docs/desktop-matrix.md) |

None of this starts from zero. It stands on [mpv](https://mpv.io), [FFmpeg](https://ffmpeg.org), [Tesseract](https://github.com/tesseract-ocr/tesseract) and [wl-screenrec](https://github.com/rosalyntg/wl-screenrec), which `recorder/` grew from. The moon has no light of its own either.

## License

[GPL 3 or later](LICENSE). Change what you like, and if you pass your version on, pass on its source too. What `recorder/` took from wl-screenrec stays under [Apache 2.0](recorder/LICENSE), and so does the [text model](text/models/TESSDATA-LICENSE).
