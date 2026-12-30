# Changelog

## 0.1.1

- Reading japanese, chinese and korean text from pictures now works with the reader your package manager installs. On arch that's `llama-cpp`. [How to set it up](text/README.md#mixed-script-images)
- A broken message from another program could cut the recorder off from the desktop. That was a bug in zbus, a library it uses, and it's updated.

## 0.1.0

**Solar**

- One Print key: tap it to save the whole screen, hold it to freeze the screen and draw on it.
- Record a screen, window, region, camera or voice, with pause, a microphone and the camera in a corner.
- Replay keeps the last half minute for when you forgot to press record.
- Copy the text or open the QR code in what you captured.

**Lunar**

- Pictures, video and audio in one window, and in the terminal with `lunar tui`.
- Draw, blur, black out, crop and resize. Drawings can be moved and changed later.
- Cut a piece out of a video by dragging the two ends of the timeline.
- Read text from pictures in Vietnamese, English, Greek and Cyrillic, on your own computer.

Each app works alone, and with both installed they open each other's files.

There are packages for debian, ubuntu, fedora, opensuse and arch, on x86_64 and ARM64. Anywhere else, unpack the archive and run it.

Some desktops need a permission or their own shortcut first. [Which ones were tested](docs/desktop-matrix.md)
