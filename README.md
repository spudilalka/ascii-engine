# ascii-engine

ascii-engine is a Linux project for a lightweight, GPU-accelerated ASCII wallpaper engine with native Wayland integration. The engine is intended to run independently of a particular desktop shell.

## Current status

Version 0.1.0 opens a resizable Wayland preview using OpenGL ES. With an explicitly selected font, it can generate a grayscale atlas for all 95 printable ASCII characters and display it as a GPU texture. The preview redraws on window events. Rendering text or scenes as an ASCII grid and integrating with the desktop wallpaper layer are future milestones.

## Planned features

- Procedural GLSL scenes, ASCII image conversion, and animated scene transitions.
- Mouse-driven and audio-reactive effects.
- Configurable glyph sets, fonts, palettes, and scene parameters with live reloading.
- Multiple monitors, adaptive rendering, and frame-rate limits.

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

## CPU atlas tests

Configure each preset with a local font path and run CTest. The bitmap test needs no font. The font-backed test reports a configuration error if the font path is missing. Both tests run without a display.

```sh
font=/usr/share/fonts/liberation/LiberationMono-Regular.ttf
for mode in debug release; do
  cmake --preset "$mode" -DASCII_ENGINE_TEST_FONT="$font"
  cmake --build --preset "$mode"
  ctest --test-dir "build/$mode" --output-on-failure
done
```

## Verified graphics runtime

Debug and Release both presented a frame on Hyprland 0.56.2 using SDL 3.4.18's `wayland` backend. The NVIDIA GeForce GTX 1660 SUPER provided OpenGL ES 3.2 with driver 615.78.08, GLSL ES 3.20, and swap interval 1. The atlas smoke tests also passed in both builds with Liberation Mono Regular at 24 and 40 pixels. A separate framebuffer readback matched the expected top-down glyph placement and grayscale colors to within one RGB channel value. The interactive atlas submitted no additional Wayland buffers over five idle seconds and redrew after being resized to 240 × 150. Other GPUs, compositors, and output scales remain to be tested.

## Design documents

- [Concept](docs/concept.md)
- [Architecture](docs/architecture.md)
- [Roadmap](docs/roadmap.md)
- [Benchmark methodology](docs/benchmarks.md)
- [Ideas](docs/ideas.md)
