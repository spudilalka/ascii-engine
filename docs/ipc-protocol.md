# Local runtime control protocol v1

Start a Wayland scene preview or native wallpaper with `--ipc NAME`. Both use the same socket and commands.

```sh
ascii-engine --scene-preview --scene flow --font /usr/share/fonts/liberation/LiberationMono-Regular.ttf --ipc default
ascii-engine --ctl ping
ascii-engine --ctl get-state
ascii-engine --ctl set-scene water
ascii-engine --ctl set-parameter brightness 0.75
ascii-engine --ctl set-interaction move off
ascii-engine --ctl set-interaction preset flow
```

For other instance names, put `--instance NAME` immediately after `--ctl`. The client can run with both display variables unset. It prints a compact JSON response on stdout and returns 0 on success, 1 on rejected commands or local errors. Local errors such as connection failure go to stderr. The client allows five seconds for connecting and exchanging a request.

## Endpoint and ownership

The endpoint is `$XDG_RUNTIME_DIR/ascii-engine/NAME.sock`. Names have 1–32 ASCII letters, digits, underscores or hyphens. The existing absolute runtime directory and the application directory must be owned by the effective UID with mode 0700. The socket uses mode 0600. Both peers check Linux `SO_PEERCRED`. Overlong Unix paths, unsafe directory permissions, and a missing runtime directory result in errors.

Each instance takes an exclusive lock on an owned mode-0600 file `NAME.sock.lock`. These reusable lock files stay in the runtime directory to keep all processes locking the same inode. An existing socket can only be reclaimed under that lock, after an owned-socket check, a connect returning `ECONNREFUSED`, and an inode check immediately before removal. Other entries and ambiguous or live sockets are preserved. Orderly shutdown removes the socket inode created by the server and releases the lock.

## Framing and examples

Use a Unix domain stream. Each message is one compact UTF-8 JSON object terminated by ASCII LF. Escape newlines inside strings. Partial reads and coalesced messages are supported. Responses on a connection follow request order.

```json
{"version":1,"id":"studio-17","command":"set-parameter","args":{"id":"brightness","value":0.75}}
{"version":1,"id":"studio-17","ok":true,"result":{}}
```

```json
{"version":1,"id":"studio-18","command":"set-fps","args":{"value":121}}
{"version":1,"id":"studio-18","ok":false,"error":{"code":"invalid_args","message":"Expected integer FPS in [1, 120]"}}
```

The four request fields are required. IDs are nonempty strings up to 64 bytes. Command names are strings up to 48 bytes. JSON uses a strict JsonCpp parser with duplicate-key rejection and a nesting limit of 32. Send `args: {}` for a command without arguments.

Errors include `invalid_request`, `version`, `too_large`, `busy`, `unavailable`, `invalid_args`, `unknown_command`, `not_found`, `scan_failed`, `scene_failed`, `font_failed`, `stale_scene` and `internal`. When the envelope is invalid the response ID can be null. An oversized request closes the connection after an error. Commands already admitted may execute after a client disconnects. After a timeout, query state before retrying a mutation.

## Commands

| Command | JSON arguments | CLI arguments |
| --- | --- | --- |
| ping, get-version | {} | none |
| get-state, list-scenes, get-scene, get-parameters, get-interaction | {} | none |
| set-scene | id (string) | ID |
| rescan-scenes, reload | {} | none |
| set-parameter | id (string), value (manifest type), optional scene (expected ID) and revision (from sceneRevision) | ID JSON_VALUE |
| reset-parameters | optional scene (expected ID) and revision (from sceneRevision) | none |
| set-fps | value (integer 1–120) | FPS |
| set-speed | value (number 0.01–8) | SPEED |
| set-font | value (absolute engine-visible font path) | PATH |
| set-font-size | value (integer 1–256) | PIXELS |
| set-foreground, set-background | value (six RGB hex digits) | RRGGBB |
| set-interaction | name (string), value (typed as below) | NAME VALUE |
| set-wallpaper-input | value (`none`, `surface` or `hyprland`) | MODE |
| pause, resume | {} | none |

Interaction names `hover`, `move`, `click`, `hold` and `release` take JSON booleans. The CLI also accepts `on` and `off`. `preset` takes `none`, `flow` or `water` and changes interaction for the current package. `set-scene` selects the package and restores its default profile. Numeric settings use the scene preview CLI names without `--`, such as `mouse-strength`, `motion-interval` and `ripple-damping`. They have the same ranges.

## State and ASCII Studio

`get-state` returns one consistent snapshot from the context-owning thread. It includes:

- `scene` and `scenes` with ID, name, description, declared interaction profile, optional simulation kind and optional resolved local thumbnail path.
- `sceneRevision` as an opaque revision string for scoped mutations.
- `parameters` in manifest order with ID, label, description, type, default and current value, plus bounds and step for numbers.
- `foreground`, `background`, `font` (path, requested size, actual cell width and height), `framebuffer` and `grid`.
- `fps`, `speed`, `paused`, `interaction` (effective profile, trigger flags, numeric settings), and `capabilities`.
- `backend` (`sdl-preview` or `wayland-wallpaper`). Wallpaper includes `outputMode` (`explicit` or `all`) and an `outputs` array sorted by connector name. Each entry has `name`, `connected`, `rendering`, `surface` (logical `width`, `height` and integer `bufferScale`), `framebuffer` (pixel `width` and `height`), and `grid` (`columns` and `rows`). `rendering` means the output has a drawable surface and can submit when scheduled. It stays true when paused or waiting for a frame callback.
- An explicitly selected connector remains in `outputs` with `connected: false` while disconnected. All-outputs mode reports current named outputs. For older clients, top-level `output`, `surface`, `framebuffer` and `grid` describe the first connected wallpaper output. With none connected, `output` is null and the dimensions are zero. SDL retains its existing framebuffer and grid fields and an empty `outputs` list.

Wallpaper state includes `wallpaperInput` with `mode`, `available` mode names, `position` and `buttons` capabilities, and `online` for the current seat or cursor source. `capabilities.pointerAvailable` indicates whether the selected mode provides pointer input. `online` may be false while the Hyprland source is idle or its socket is unavailable. The `none` default is click-through and suspends pointer effects. `surface` receives hover, motion and button transitions on the exposed wallpaper. `hyprland` stays click-through and supplies only position and movement. Interaction toggles and parameters remain writable in every mode. SDL preview keeps its window-local pointer behavior. The mode command returns `unavailable` if Hyprland IPC/layout discovery is unsupported and `unknown_command` in SDL preview.

ASCII Studio builds library entries and typed controls from these fields. Interaction `definitions` supplies ID, label, type, default, bounds and step beside the existing `settings` map. The Qt client sends the expected scene ID and revision with parameter edits and resets. The revision changes on switches and successful reloads. The engine rejects stale edits with `stale_scene`. Refresh requests a fresh snapshot after outside changes. The protocol uses request/response without subscriptions. Refresh in Studio to read output changes.

Font replacement stages a CPU atlas, glyph renderer and any dependent grid texture/FBO, then commits the geometry and density table. It preserves the scene program, active time and simulation. A wallpaper request stages any required grid allocations for all outputs and commits one shared atlas after every allocation succeeds. Failures return `invalid_args` or `font_failed` and leave the previous font active. Font preparation can delay the rendering thread. The Studio batches repeated spin-box changes before requesting a new atlas. Source-tree defaults for the packages and shared shaders are still compiled into the development build. An installation layout and XDG resource search order remain future work.

## Scheduling and limits

One worker blocks in `poll` on the listener, clients and a completion descriptor. It admits at most eight clients and four pending commands, with one admitted request per client. A request line is limited to 8 KiB and a reply to 256 KiB. Clients that stop consuming work retain a bounded connection slot. Excess pending work receives a busy response. SDL user events wake the preview for admitted commands. A semaphore eventfd wakes the wallpaper loop even while its frame callback is pending. A failed wake rejects the command. The render thread executes at most one command between deadline checks. The worker handles partial writes and never calls OpenGL. Queue locks are released before executing commands or serializing runtime state.

A paused scene can present an on-demand redraw after a visual change. In wallpaper mode, each redraw waits for the callback of its own surface. Global commands also work with zero drawable outputs. The same scene, parameters and rendering settings apply to every output. Frame rate changes reset the submission deadline without resetting active time, and speed changes pivot at the last submitted sample. Scene switches and reloads may synchronously compile on the graphics thread and delay frames. On a failed candidate the current program remains available. Uniform changes reuse the program, FBO, textures and atlas. The rendering loop leaves IPC socket operations to the worker and waits for command wakeups.
