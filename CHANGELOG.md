# Changelog

## 0.1.1

- Reading japanese, chinese and korean text from pictures now works with the reader your package manager installs. On arch that's `llama-cpp`. [How to set it up](text/README.md#mixed-script-images)
- A broken message from another program could cut the recorder off from the desktop. That was a bug in zbus, a library it uses, and it's updated.

## 0.1.0

The first version other people can install.

**Solar**

- One Print key: tap it to save the whole screen, hold it to freeze the screen and draw on it.
- Record a screen, window, region, camera or voice, with pause, microphone and your face in the corner.
- Keep the last half minute with replay, and save it after the fun part already happened.
- Copy the text or open the QR code in what you captured.

**Lunar**

- Pictures, video and audio in one window, and in the terminal with `lunar tui`.
- Draw, blur, black out, crop and resize. Ink can be moved and changed later.
- Cut a piece out of a video by dragging the two ends of the timeline.
- Read text from pictures in Vietnamese, English, Greek and Cyrillic, on your own computer.

Each app works alone. Install both and they find each other.

There are packages for Debian, Ubuntu, Fedora, openSUSE and Arch, on x86_64 and ARM64, and an archive you can unpack and run anywhere else.

Some desktops need a permission or their own shortcut first. [Which ones were tested](docs/desktop-matrix.md)
