# ascii-engine

ascii-engine is a Linux project for a lightweight, GPU-accelerated ASCII wallpaper engine with native Wayland integration. The engine is intended to run independently of a particular desktop shell.

## Current status

Version 0.1.0 opens a resizable Wayland preview using OpenGL ES. With an explicitly selected font, it can display the printable ASCII glyph atlas or draw a static grid of glyph indices in one GPU draw call. The animated flow preview generates a grid of glyph indices on the GPU and renders it through the same glyph renderer. Static previews redraw on window events. Native desktop wallpaper integration is a future milestone.

## Planned features

- Additional procedural GLSL scenes, ASCII image conversion, and animated scene transitions.
- Mouse-driven and audio-reactive effects.
- Configurable glyph sets, fonts, palettes, and scene parameters with live reloading.
- Multiple monitors and adaptive rendering.

## Technical stack

The build requires a C++23 compiler, CMake 3.25 or newer, Ninja, `pkg-config`, SDL3 3.2 or newer with CMake package files, an OpenGL ES development library with GLES3 headers and a `glesv2` pkg-config module, and the FreeType development library. SDL3 provides the temporary preview backend and manages the context through EGL. The application links SDL3 and GLES directly and uses FreeType to rasterize the atlas.

The proposed rendering stack uses EGL and OpenGL ES 3.x with GLSL. Native Wayland client APIs and the wlr-layer-shell protocol are candidates for wallpaper integration. PipeWire and an FFT implementation are planned for audio, with Unix domain sockets proposed for IPC. See [Architecture](docs/architecture.md) for the rationale and validation criteria.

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

## Design documents

- [Concept](docs/concept.md)
- [Architecture](docs/architecture.md)
- [Roadmap](docs/roadmap.md)
- [Benchmark methodology](docs/benchmarks.md)
- [Ideas](docs/ideas.md)
