# Preliminary architecture

The proposed design is subject to experimental verification. Early milestones should validate graphics context creation, glyph sampling, frame pacing, and Wayland protocol support on representative hardware.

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
