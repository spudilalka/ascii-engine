# ascii-engine

ascii-engine is a Linux project for a lightweight, GPU-accelerated ASCII wallpaper engine with native Wayland integration. The engine is intended to run independently of a particular desktop shell.

## Current status

Version 0.1.0 opens a resizable Wayland preview and clears its framebuffer to a dark neutral color using OpenGL ES. The window redraws when its content needs to be refreshed. ASCII rendering, procedural scenes, and wallpaper integration are planned.

## Planned features

- Procedural GLSL scenes, ASCII image conversion, and animated scene transitions.
- Mouse-driven and audio-reactive effects.
- Configurable glyph sets, fonts, palettes, and scene parameters with live reloading.
- Multiple monitors, adaptive rendering, and frame-rate limits.

## Technical stack

The build requires a C++23 compiler, CMake 3.25 or newer, Ninja, `pkg-config`, SDL3 3.2 or newer with CMake package files, and an OpenGL ES development library with GLES3 headers and a `glesv2` pkg-config module. SDL3 provides the temporary preview backend and manages the context through EGL. The application links SDL3 and GLES directly.

The proposed rendering stack uses EGL and OpenGL ES 3.x with GLSL. FreeType is a candidate for glyph rasterization. Native Wayland client APIs and the wlr-layer-shell protocol are candidates for wallpaper integration. PipeWire and an FFT implementation are planned for audio, with Unix domain sockets proposed for IPC. See [Architecture](docs/architecture.md) for the rationale and validation criteria.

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

## Verified graphics runtime

Debug and Release both presented a frame on Hyprland 0.56.2 using SDL 3.4.18's `wayland` backend. The NVIDIA GeForce GTX 1660 SUPER provided OpenGL ES 3.2 with driver 615.78.08, GLSL ES 3.20, and swap interval 1. In the final smoke runs, the tiled logical window and framebuffer both measured 950 × 1034 at scale 1×. The application rejected Mesa llvmpipe in a separate software rendering test. Other GPUs, compositors, and output scales remain to be tested.

## Design documents

- [Concept](docs/concept.md)
- [Architecture](docs/architecture.md)
- [Roadmap](docs/roadmap.md)
- [Benchmark methodology](docs/benchmarks.md)
- [Ideas](docs/ideas.md)
