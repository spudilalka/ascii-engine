# ascii-engine

ascii-engine is a Linux project for a lightweight, GPU-accelerated ASCII wallpaper engine with native Wayland integration. The engine is intended to run independently of a particular desktop shell.

## Current status

Version 0.1.0 establishes the project foundation. The executable prints its name and version and exits. Rendering, GPU acceleration, and Wayland wallpaper integration are planned.

## Planned features

- Procedural GLSL scenes, ASCII image conversion, and animated scene transitions.
- Mouse-driven and audio-reactive effects.
- Configurable glyph sets, fonts, palettes, and scene parameters with live reloading.
- Multiple monitors, adaptive rendering, and frame-rate limits.

## Technical stack

The build requires a C++23 compiler, CMake 3.25 or newer, and Ninja. The executable uses the C++ standard library.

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

Both executables print `ascii-engine 0.1.0`.

## Design documents

- [Concept](docs/concept.md)
- [Architecture](docs/architecture.md)
- [Roadmap](docs/roadmap.md)
- [Benchmark methodology](docs/benchmarks.md)
- [Ideas](docs/ideas.md)
