# ascii-engine

ascii-engine is a Linux project for a lightweight, GPU-accelerated ASCII wallpaper engine with native Wayland integration. The engine is intended to run independently of a particular desktop shell.

## Current status

Version 0.1.0 opens a resizable Wayland preview using OpenGL ES. With an explicitly selected font, it can display the printable ASCII glyph atlas or draw a static grid of glyph indices in one GPU draw call. The animated flow preview generates a grid of glyph indices on the GPU and renders it through the same glyph renderer. Static previews redraw on window events. The same scenes can run as native Wayland wallpaper across multiple outputs in one process.

### External scene library

List packages without a graphics session or launch a package in the Wayland preview.

```sh
./build/release/ascii-engine --list-scenes
./build/release/ascii-engine --scene-preview --scene water --font /usr/share/fonts/liberation/LiberationMono-Regular.ttf
./build/release/ascii-engine --list-scenes --scene-dir /path/to/my/scenes
```

Page Up/Down switches scenes, F5 reloads the active package, and F6 discovers newly added directories. Tab selects a parameter, minus/equal decreases/increases it, and Home restores parameter defaults. These controls work while paused. The library ships Flow, Water, Orbit and Koi Pond. To create another wallpaper, follow the [scene authoring guide](docs/scene-authoring.md).

## Koi Pond

```sh
./build/release/ascii-engine --scene-preview --scene koi-pond \
  --font /usr/share/fonts/liberation/LiberationMono-Regular.ttf --ipc default
./build/release/ascii-engine --ctl set-parameter fish_count 16
./build/release/ascii-engine --ctl set-parameter shoal true
```

Move the cursor to leave ripples and steer nearby fish away. Left-click to feed a few nearby fish, or right-click to scatter them. Space pauses both the fish and the water. Tab and minus/equal adjust typed parameters. Use `--ctl get-parameters` for live values and limits.

## Local runtime control

```sh
./build/release/ascii-engine --scene-preview --scene flow --font /usr/share/fonts/liberation/LiberationMono-Regular.ttf --ipc default
./build/release/ascii-engine --ctl get-state
./build/release/ascii-engine --ctl set-scene water
./build/release/ascii-engine --ctl set-parameter brightness 0.75
```

Use a second terminal for the client commands. Change the instance with `--ctl --instance NAME`. The client prints JSON and can run without a display session. See the [IPC protocol and command reference](docs/ipc-protocol.md).

## ASCII Studio

Build the optional Qt 6 Widgets and Network client with `-DASCII_ENGINE_BUILD_STUDIO=ON`.
When building tests for Studio, Qt 6 Test is also required. This option defaults to OFF.
The engine builds independently of Qt.

```sh
cmake --preset release -DASCII_ENGINE_BUILD_STUDIO=ON
cmake --build --preset release -j6
./build/release/ascii-engine --scene-preview --scene flow --font /usr/share/fonts/liberation/LiberationMono-Regular.ttf --ipc default
```

In a second terminal run `./build/release/ascii-studio --instance default`. Studio connects to the running preview or wallpaper. Select a scene in the library to switch immediately. Use the Rendering tab for font, color and playback controls, Scene parameters for package-defined controls, and Interaction for trigger and effect settings. The font field completes absolute paths. Confirm a file with Apply or Enter. The engine continues running after closing Studio.

Use Refresh to pick up settings changed by keyboard or CLI. Studio reconnects after a transport interruption and refreshes after its own mutations. Edit shader files externally and view the result in the engine surface. See the [IPC protocol](docs/ipc-protocol.md).

## Native Wayland wallpaper

From the running Wayland session, list the connector names and choose one or more outputs.

```sh
./build/release/ascii-engine --list-outputs
./build/release/ascii-engine --wallpaper --output DP-1 --output HDMI-A-1 --scene water \
  --font /usr/share/fonts/liberation/LiberationMono-Regular.ttf --ipc default
```

Repeat `--output NAME` for specific monitors, or use `--output all` by itself for every named output. When exactly one output is connected, omitting `--output` selects it automatically. The engine rejects duplicate connectors, unknown connectors at startup and a mixture of `all` and explicit names.

The compositor supplies logical dimensions. Each surface uses its own integer scale for the framebuffer. In all-outputs mode, new named outputs join automatically. In explicit mode, the engine waits for a selected connector to return under the same name. The IPC socket stays available when all selected outputs are disconnected. A layer closed by the compositor stays unavailable until the connector is advertised again. Studio displays each output's dimensions and availability. Click Refresh after a display change to request a new snapshot.

From a second terminal, run `./build/release/ascii-studio --instance default` or `./build/release/ascii-engine --ctl get-state`. The wallpaper surface has no keyboard shortcuts. Press Ctrl+C in the wallpaper terminal or send `kill -TERM PID` using the wallpaper process's PID to shut it down.

The default `--wallpaper-input none` leaves the wallpaper click-through. For Water, Flow or Koi Pond, choose one of these modes explicitly.

| Input mode | Pointer effects | Desktop input |
| --- | --- | --- |
| `none` | Ambient scene animation | Click-through |
| `surface` | Motion, hover, and left, right and middle button transitions on exposed wallpaper | Exposed wallpaper receives pointer input. Windows and panels above receive their usual input. |
| `hyprland` | Global position and movement sampled up to 30 Hz while active | Click-through. Mouse button events are unavailable. |

```sh
./build/release/ascii-engine --wallpaper --output all --scene koi-pond --wallpaper-input surface \
  --font /usr/share/fonts/liberation/LiberationMono-Regular.ttf --ipc default
./build/release/ascii-engine --ctl set-wallpaper-input hyprland
./build/release/ascii-engine --ctl get-state
```

The Studio Interaction tab can switch input modes while the engine runs. In surface mode, compositor bindings that depend on clicks reaching the bare desktop may behave differently. For instance, a compositor script that checks for an absence of a pointer-focused surface can see the wallpaper. Physical buttons received by a surface are routed to that output, including releases after a button grab crosses an output boundary. The Hyprland mode uses the instance's Unix IPC socket and xdg-output logical layout. It suspends polling in pause, with no drawables or with hover and movement disabled.

Use `hyprctl layers` to find the `ascii-engine` background layer on each selected output and `hyprctl clients` to inspect regular application windows. To check the visual result, show the desktop on the chosen output and open a window over the wallpaper. If another wallpaper such as `omarchy-background` occupies the same layer, either surface can obscure the other according to compositor stacking. For an unobstructed manual check, temporarily hide or stop the existing wallpaper with its own controls on that output, then restore it when finished.

## Planned features

- Additional procedural GLSL scenes, ASCII image conversion, and animated scene transitions.
- Audio-reactive effects and additional pointer bindings.
- Configurable glyph sets, fonts, palettes, and scene parameters with live reloading.
- Independent per-monitor settings, panoramic scenes, and adaptive rendering.

## Technical stack

The build requires C and C++23 compilers, CMake 3.25 or newer, Ninja, `pkg-config`, SDL3 3.2 or newer with CMake package files, an OpenGL ES development library with GLES3 headers and a `glesv2` pkg-config module, the FreeType development library, toml++ and JsonCpp, with their pkg-config modules. SDL3 manages EGL for the preview. Native wallpaper uses the `wayland-client`, `wayland-egl` and `egl` development modules.

The build also requires `wayland-scanner` and `wayland-protocols` with the installed xdg-shell and xdg-output XMLs. When the local cursor-shape and tablet definitions are available, the surface requests the compositor's default pointer shape. Bindings are generated in the build directory from that local XML and the [pinned layer-shell protocol](protocols/README.md). The build uses local dependencies. Wallpaper mode requires the compositor to advertise `zwlr_layer_shell_v1` and named `wl_output` objects at version 4. See [Architecture](docs/architecture.md) for lifecycle and frame scheduling.

## Build and run

Run these commands from the repository root.

```sh
cmake --preset debug
cmake --build --preset debug
./build/debug/ascii-engine

cmake --preset release
cmake --build --preset release
./build/release/ascii-engine
```

The interactive preview requires an active Wayland session and a hardware OpenGL ES 3.0 or newer context. The requested window size is 960 × 540. The compositor controls the effective logical size, and monitor scaling can change the framebuffer size. Close the window or press Escape to quit.

```sh
./build/debug/ascii-engine --version
./build/debug/ascii-engine --help
timeout 15s ./build/debug/ascii-engine --smoke-test
timeout 15s ./build/release/ascii-engine --smoke-test
```

`--version` prints `ascii-engine 0.1.0`. `--version` and `--help` work without a display. `--smoke-test` opens a real preview, reports the graphics configuration, and exits after a successful buffer swap. A missing Wayland connection, an incompatible context, a detected software renderer, or a failed swap returns a nonzero exit code.

## Glyph atlas preview

Set the font path to an installed scalable monospace font with all printable ASCII characters. The commands below use the Liberation Mono file present on the development system.

```sh
font=/usr/share/fonts/liberation/LiberationMono-Regular.ttf
./build/debug/ascii-engine --atlas-preview --font "$font"
timeout 15s ./build/debug/ascii-engine --atlas-smoke-test --font "$font" --font-size 40
```

Both atlas modes default to 24 pixels. The size argument accepts integers from 1 through 256. A font and size must produce a visible grayscale bitmap for every non-space ASCII glyph. Very small sizes can fail this check. Each logical cell is sized from the font metrics and measured glyph extents. The preview shows the whole atlas centered with nearest-neighbor scaling. Downscaling can make fine strokes harder to see.

## ASCII grid preview

```sh
font=/usr/share/fonts/liberation/LiberationMono-Regular.ttf
./build/release/ascii-engine --grid-preview --font "$font" --pattern wave
./build/release/ascii-engine --grid-preview --font "$font" --pattern mapping \
  --font-size 24 --foreground F1A023 --background 132849
timeout 15s ./build/release/ascii-engine --grid-smoke-test --font "$font"
```

Both grid modes accept the same options. The default is the static wave at 16 px, which fits more complete cells in a preview window than the 24 px atlas inspection default. The mapping pattern repeats ASCII 32–126 across row boundaries. The wave selects glyphs by measured density from a small palette. Colors accept six hexadecimal digits without a prefix and default to foreground EBEBEB and background 141414. The grid is centered at native pixel scale and its remaining margins use the background color. A window too small for one complete cell shows just the background.

## Animated flow preview

```sh
font=/usr/share/fonts/liberation/LiberationMono-Regular.ttf
./build/release/ascii-engine --scene-preview --font "$font" --fps 30 --speed 0.5 --scale 1 --foreground EBEBEB --background 141414
timeout 15s ./build/release/ascii-engine --scene-smoke-test --font "$font" --font-size 16 --fps 15
```

Space pauses and resumes the flow. Escape closes the window. Resize while paused to see the same wave phase on a different grid. The GPU evaluates the wave once per complete glyph cell. Foreground and background use six hexadecimal digits. The defaults are `EBEBEB` and `141414`.

| Option | Range | Default | Effect |
| --- | --- | --- | --- |
| `--fps` | Integer 1–120 | 30 | Target submissions per second |
| `--speed` | 0.01–8 | 0.5 | Scene seconds per active second |
| `--scale` | 0.125–8 | 1 | Higher values pack more waves into the viewport |
| `--font-size` | Integer 1–256 | 16 | Rasterization size in pixels, subject to font coverage |

The smoke mode accepts `--font`, `--font-size`, and `--fps` and exits after three successful animated submissions. The GPU correctness test separately checks that the glyph indices change with time.

## Interactive ASCII water

Run from the repository root with a local monospace font. Move inside the grid, click at two different positions and move away. The circular wave packets continue to travel and interfere. Holding the left button emits a train of waves.

```sh
font=/usr/share/fonts/liberation/LiberationMono-Regular.ttf
./build/release/ascii-engine --scene-preview --font "$font" --interaction water
./build/release/ascii-engine --scene-preview --font "$font" --interaction flow
./build/release/ascii-engine --scene-preview --font "$font" --interaction none
```

| Key | Action while running |
| --- | --- |
| 0 / 1 / 2 | Original flow without interaction (default) / Water / interactive Flow |
| H / M / C / B / R | Toggle hover / motion trail / press / periodic hold / release |
| Space / Escape | Freeze or resume the last displayed state / close |

Water adds local repulsion and traveling rings to a dark surface. Flow bends the original field into a vortex. Movement emits small ripples, left press a stronger ripple, right press a faster shockwave. Left hold repeats and optional left release emits a shockwave. Middle is available for in-code bindings. Switching presets clears disturbances and held states. Toggle settings persist across presets. A trigger toggle stops future emissions; existing disturbances complete their lifetimes.

Use `--hover`, `--move`, `--click`, `--hold`, or `--release` with `on` or `off`. All except release start enabled. Example: `--interaction water --move off --release on --ripple-wavelength 64 --hold-interval 0.45`.

| Scene-preview option | Default | Range and units |
| --- | ---: | --- |
| `--mouse-radius` | 150 | 1–4000 physical pixels |
| `--mouse-strength` | 0.55 | 0–4 distortion gain |
| `--ripple-speed` | 170 | 1–2000 physical pixels/s |
| `--ripple-strength` | 1 | 0–4 amplitude multiplier |
| `--ripple-wavelength` | 48 | 4–1000 physical pixels |
| `--ripple-width` | 72 | 1–1000 physical pixels, Gaussian envelope |
| `--ripple-damping` | 1 | 0–10 inverse seconds |
| `--motion-distance` | 18 | 1–1000 physical pixels since the last emission |
| `--motion-interval` | 0.075 | 0.01–10 active seconds |
| `--hold-interval` | 0.32 | 0.01–10 active seconds |

Pointer interaction is local to the preview. Distances below a glyph cell can be undersampled. Increase wavelength or reduce font size for smoother rings.

## CPU tests

Configure each preset with a local font path and run CTest. The bitmap test needs no font. The font-backed test reports a configuration error if the font path is missing. Both tests run without a display.

```sh
font=/usr/share/fonts/liberation/LiberationMono-Regular.ttf
for mode in debug release; do
  cmake --preset "$mode" -DASCII_ENGINE_TEST_FONT="$font"
  cmake --build --preset "$mode"
  ctest --test-dir "build/$mode" -L cpu --output-on-failure
done
```

## GPU correctness tests

In a real Wayland session, opt in to the GPU readback test with a local monospace font.

```sh
font=/usr/share/fonts/liberation/LiberationMono-Regular.ttf
cmake --preset release -DASCII_ENGINE_TEST_FONT="$font" -DASCII_ENGINE_GPU_TESTS=ON
cmake --build --preset release
ctest --test-dir build/release -L gpu --verbose
```

The test checks the atlas and grid renderers against CPU expectations in a linear RGBA8 framebuffer. One unit of variation per RGB channel is allowed for rounding and dithering. The grid cases cover an asymmetric fixture, custom colors, odd-sized margins, same-size updates, changed texture dimensions, a viewport smaller than a cell, empty grids, invalid indices, and a borrowed GPU texture. The flow test reads an asymmetric integer grid at two times, compares it with the analytical field and density table, repeats one sample for determinism, and checks the colored output and resized grid. Wayland presentation is verified separately by the smoke modes.

## Verified graphics runtime

Debug and Release both presented a frame on Hyprland 0.56.2 using SDL 3.4.18's `wayland` backend. The NVIDIA GeForce GTX 1660 SUPER provided OpenGL ES 3.2 with driver 615.78.08, GLSL ES 3.20, and swap interval 1. The atlas smoke tests also passed in both builds with Liberation Mono Regular at 24 and 40 pixels. A separate framebuffer readback matched the expected top-down glyph placement and grayscale colors to within one RGB channel value. The interactive atlas submitted no additional Wayland buffers over five idle seconds and redrew after being resized to 240 × 150. Debug and Release also presented the grid's mapping and wave patterns with Liberation Mono at 24 and 16 px. The opt-in atlas and grid pixel comparisons differed by at most one RGB unit. Interactive resizing and five seconds of idle behavior were checked in Release. Other GPUs, compositors, and output scales remain to be tested.

## Performance measurements

The wallpaper default is 30 FPS. Use 15 FPS for less frequent animation or 60 FPS when smoother motion matters. Pause a running instance with `./build/release/ascii-engine --ctl pause` and resume with `--ctl resume`. Use `--ctl set-fps 15` to reduce submission frequency without suspending the scene. Add `--instance NAME` after `--ctl` for a non-default instance.

See the [benchmark tools](tools/benchmarks/) for reproducible tests and the [measurements](docs/benchmarks.md) for local frame pacing, compositor load and GPU power results.

## Design documents

- [Concept](docs/concept.md)
- [Architecture](docs/architecture.md)
- [Roadmap](docs/roadmap.md)
- [Benchmark methodology](docs/benchmarks.md)
- [Ideas](docs/ideas.md)
