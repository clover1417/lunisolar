# Providers, hooks and custom actions

Define executables in the user-owned TOML configuration. Scripts should have a shebang and executable permissions. The executable path can start with `~/`. The launcher expands that prefix, accepts absolute commands, and passes each item in `args` as an individual argument.

This is a local process interface. Extensions inherit the user's environment and access to files. Review any extension before enabling it. Store API credentials outside the TOML file. Media files cannot define extensions.

## Example

```toml
[extensions.read_image]
command = "/home/me/bin/ocr-service-client"
args = ["--offline-first"]

[extensions.archive]
command = "/home/me/bin/photo-archive"

[providers]
ocr = "read_image"

[hooks]
after_capture = ["archive"]

[bindings]
"Ctrl+Shift+J" = "archive"
```

An extension's fixed arguments come first, followed by the invocation arguments below. Exit 0 means success. Write results to standard output and useful diagnostics to standard error. `lunar run archive -- /path/to/image.png` runs the registered command explicitly. The Modules panel lists enabled actions. Its custom keyboard shortcuts apply while a file is open. Pick unused key combinations.

| Provider key | Invocation and output |
| --- | --- |
| `open`, `edit`, `playback`, `comparison` | Replaces `lunar open`, `edit`, `play` or `compare`, respectively. Receives file arguments and a `LUNAR_SESSION` JSON environment value containing normalized player options, initial UI state, module states and preferences. |
| `streaming` | Receives one URL. Print a single resolved HTTP, HTTPS, RTSP, RTSPS or RTMP URL. Used before GUI launch and by the built-in terminal player. |
| `terminal` | Receives the file arguments of `lunar tui`. Owns terminal rendering and restoration. |
| `ocr` | Receives optional `--json`, `--at SECONDS`, `--page N`, `--region X,Y,W,H` and `--model PATH`, then the input path or `-`. Print UTF-8 text, or the [text JSON schema](../text/README.md) when requested. The GUI can pass a temporary raster of an edited image or video frame. |
| `transcribe` | Receives a media path. Print the transcript. The application supplies no speech model by default. |
| `visual_search` | Receives an image path when the user requests a search. A service client may open its results or print text. |
| `export` | Receives the arguments after `lunar export`. It is responsible for preserving the input and avoiding output collisions. |
| `metadata` | Receives the path. Print a description. |
| `capture` | Receives arguments passed to `solar shot`, including service and press/release flags. |
| `record` | Receives `solar record` arguments, including status and controls. The recording module can be replaced independently of screenshot capture. |
| `color` | Invoked by `solar color` with no media argument. |

Provider selection takes place at command dispatch. GUI-native image tools and the in-window player continue to use their native engines. A replacement for a command owns its entire implementation. Selecting a custom OCR provider bypasses the bundled model. For another compatible Tesseract network, use `LUNAR_OCR_MODEL` or `lunar ocr --model` directly.

The built-in tools support `after_capture`, `after_record`, `after_export`, `on_image_open` and `on_media_open`. Each configured hook receives one path or URL, with `LUNAR_EVENT` set to the event name. The graphical viewer launches a separate dispatcher. Within each event, hooks execute in declaration order. The default configuration registers none.

## Local model layout

The text engine and its model can be packaged separately. The data package owns `share/lunar-text/models/lunar.traineddata`, its notice and license. It can be a shared dependency for Lunar and a Glim build that uses the same network.

```sh
make -C text install-data PREFIX=/usr DESTDIR="$PWD/build/package-data"
make -C text install-bin PREFIX=/usr DESTDIR="$PWD/build/package-engine"
```

The search order and migration example are in [text/README.md](../text/README.md). Sharing an on-disk file does not require a daemon. Each application can reuse its own in-process reader when it needs repeated results.
