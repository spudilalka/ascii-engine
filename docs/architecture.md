# Preliminary architecture

The proposed rendering design is subject to experimental verification. The current preview has validated native Wayland window creation, an accelerated GLES context, and buffer swaps on one development system. Later milestones will test glyph sampling, frame pacing, and wallpaper protocol support.

## Preview backend

`src/preview.cpp` owns SDL initialization, the Wayland window, context creation, and event dispatch. SDL handles EGL and window presentation. `src/main.cpp` handles command-line options and calls the preview entry point, which exposes no SDL types. The future renderer can work with a current GLES context and framebuffer dimensions supplied by a platform backend. SDL-specific types and APIs stay in the temporary preview backend so a native layer-shell backend can provide those inputs later.

The preview requests double-buffered OpenGL ES 3.0 with no depth, stencil, or multisample buffers. It verifies the runtime API and version and rejects known software renderers. It draws initially, then blocks in `SDL_WaitEvent` and draws on window changes or exposure. Each draw uses the framebuffer's current pixel size. Minimized or zero-area windows skip rendering, and an unsupported swap interval is reported as a warning.

## Rendering passes

1. Evaluate the scene once per ASCII cell in a low-resolution grid. A cell can describe a glyph or intensity plus its colors. The first experiments should determine the grid representation and texture format.
2. Draw the grid at output resolution by sampling a pre-generated glyph atlas. Reuse the atlas across frames and rebuild it when the font, glyph set, or rasterization size changes.

This places expensive procedural work at grid resolution while preserving sharp glyphs at output resolution. Benchmark both passes separately because display-resolution glyph drawing still incurs fill and bandwidth costs.

## Rendering and platform responsibilities

The compositor-independent renderer should accept output dimensions, cell settings, and scene inputs. Keep Wayland objects, monitor discovery, surface lifecycle, and compositor frame callbacks in the platform backend. A preview window can validate rendering before wallpaper integration. Use frame callbacks and explicit dirty state to avoid unnecessary redraws when the scene is static.

Possible scene inputs include elapsed time, pointer coordinates, audio spectrum, a palette, and user-defined parameters. The platform and audio sources should provide these inputs without making scene evaluation depend on Wayland or PipeWire. Test pointer delivery on wallpaper surfaces before relying on it for desktop-wide effects.

## Candidate dependencies

| Candidate | Reason and validation |
| --- | --- |
| EGL, OpenGL ES 3.x, GLSL | EGL can create a context for GPU shader passes. Confirm driver capabilities and measure both passes before choosing required GLES features. |
| FreeType | Rasterizes user-selected fonts for an atlas. Measure atlas generation cost and check glyph coverage and rendering quality. |
| Wayland client APIs and wlr-layer-shell | Provide native output handling and background surfaces where the compositor exposes the protocol. Verify support on intended compositors. |
| PipeWire and an FFT implementation | PipeWire can supply audio samples. Compare FFT options for latency, CPU use, and maintenance cost once audio capture works. |
| Unix domain sockets | Provide machine-local IPC through OS facilities. Define request and access rules when external controls are implemented. |

The engine excludes Qt, QML, Electron, GTK, Chromium, and full game engines. Introduce dependencies only when an assigned milestone demonstrates the need.
