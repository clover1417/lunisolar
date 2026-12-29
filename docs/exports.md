# Exporting a clip

`lunar export` leaves the source intact and writes a new file. Choose a destination
that does not already exist. For example, select 12.5 to 18 seconds of a
recording, reverse the selection and play it at twice the original rate:

```sh
lunar export recording.mkv excerpt.mp4 --start 12.5 --end 18 --reverse --speed 2
```

The time arguments refer to the source. Use `--length 5.5` in place of
`--end 18` for the same range. A re-encoded cut includes frames from the first
presentation time at or after the start up to, but excluding, the end. On a
25 fps video, a selection from 1.199 through 2.400 seconds therefore contains
frames 30 to 59 (zero-based). The last frame has a timestamp of 2.360 seconds.
The duration of a constant-rate video export follows its selected frame count,
so a boundary between frames can change the result by a fraction of a frame.

`--speed` retimes the selection. Set `--fps` separately if the destination
requires a specific frame rate. `--copy` skips re-encoding, cuts at available
keyframes and cannot apply filters, reversal or a speed change.

For a large local reversal, Lunar estimates the decoded size and partitions the
selection into lossless temporary files beside the destination. The current
512 MiB estimate per piece guides partitioning. Actual memory use also depends
on the decoder, pixel format and encoder. Allow disk space for both the pieces
and the final encode. Ctrl+C cancels the job and removes its temporary files.

## Regression checks

With the Rust export module built, run the silent suite from the repository
root. It needs Python 3, FFmpeg with FFV1 and ffprobe.

```sh
python3 tests/exports.py --bin build/bin --report build/exports.json
```

To include sample-by-sample checks, pass a local recording with at least 1.725
seconds of nonconstant audio:

```sh
python3 tests/exports.py --bin build/bin --audio-source recording.flac --report build/exports-audio.json
```

Of the 26 silent cases, 25 use color bars that encode a unique frame index. The suite
decodes every output frame and compares the indices, packet timestamps and
duration against the expected selection. It allows 1 ms of Matroska timestamp
rounding. Cases include a 3,601-second, 1 fps clip, three-piece reversal of a
529-frame clip, 30000/1001 fps, explicit frame-rate conversion, fractional
cuts, empty ranges and incompatible flags. Two cases wait for disk-backed
processing before sending SIGINT or creating the destination from another
process. They check cleanup, source preservation and overwrite protection.

The remaining silent case uses 70 frames of 1920x1080 10-bit HLG video.
It exports forward and backward versions at 256x144. The backward export
crosses the temporary-file boundary. The test requires every decoded frame
hash to match its forward counterpart in reverse order and checks the pixel
format, limited range, BT.2020 color space and primaries, and HLG transfer
tag in both outputs.

The ten audio cases use an existing recording converted to 48 kHz mono
signed 16-bit PCM. The same five ranges run against a WAV file and against
the audio muxed with 69 frames of 2240x1260, 40 fps FFV1. The test compares
every output sample with the selected source interval in reverse order.
It also decodes each muxed frame index. Two ranges exercise late seeks:

* The selection from 1.033 to 1.700 seconds must contain 32,016 samples and 26
  video frames.
* The selection from 0.400 to 1.700 seconds must contain 62,400 samples and 52
  video frames. The muxed test waits for two temporary pieces. At the
  current 512 MiB limit they meet at 1.050 seconds in the source.

All media fixtures live in a temporary directory. The JSON report lists
the executable hash, FFmpeg version and individual results.

### Local results, December 25, 2026

All 36 cases passed on each of six x86-64 Linux userspaces using the Rust
executable with SHA-256 prefix `714e6a0f4801`. The [desktop matrix](desktop-matrix.md)
records the build. The FFmpeg versions were 5.1.9 on Debian 12, 6.1.1 on
Ubuntu 24.04, 7.1.6 on Debian 13, 8.0.1 on Ubuntu 26.04, 8.1.4 on Fedora
44 and 9.1 on CachyOS with Arch packages. Each run checked 10,397 output
frame indices, 70 HLG frame pairs and 611,520 PCM samples. The largest
measured video-only presentation time error was 0.5 ms.

The previous executable `74c8d03d8a9c` passed the original 32 cases in all
six userspaces. It failed both new muxed checks on Debian 12 and CachyOS
despite returning the expected sample counts. A separate control decoded
the original muxed fixture with FFmpeg starting at one second. The first
sample matched source index 47,992 on Debian and 47,984 on CachyOS,
instead of 48,000. For local PCM with coarse timestamp units, Lunar now
counts samples from their origin separately from video seeking. The
revised executable matched the selected samples in both tests.

Earlier builds `ef1f7beb0c40` and `97d1327ccb97` passed the original 31
cases. On Arch, the added HLG test caught a regression in `97d1327ccb97`:
the reversed output retained its 10-bit pixel format and limited range but
lost the color space, transfer and primaries tags.

The suite reproduced a duplicate frame at a join in a three-piece reversal,
an extra frame on the exclusive cut boundary and a
16-sample loss on a muxed reversal in the earlier build. The revised build
returned 529 frames, 30 frames and 82,800 samples respectively. These checks
cover constant-rate, lossless fixtures. Variable-rate recordings, codec delay
in compressed audio and arbitrary network streams require separate checks.
