# Preliminary architecture

The proposed rendering design is subject to experimental verification. The current preview has validated native Wayland window creation, an accelerated GLES context, grayscale atlas sampling, and buffer swaps on one development system. Later milestones will test ASCII grid rendering, frame pacing, and wallpaper protocol support.

## Preview backend

`src/preview.cpp` owns SDL initialization, the Wayland window, context creation, and event dispatch. SDL handles EGL and window presentation. `src/main.cpp` handles command-line options and calls the preview entry point, which exposes no SDL types. The future renderer can work with a current GLES context and framebuffer dimensions supplied by a platform backend. SDL-specific types and APIs stay in the temporary preview backend so a native layer-shell backend can provide those inputs later.

The preview requests double-buffered OpenGL ES 3.0 with no depth, stencil, or multisample buffers. It verifies the runtime API and version and rejects known software renderers. It draws initially, then blocks in `SDL_WaitEvent` and draws on window changes or exposure. Each draw uses the framebuffer's current pixel size. Minimized or zero-area windows skip rendering, and an unsupported swap interval is reported as a warning.

## Glyph atlas

The FreeType generator in src/font/ depends on neither SDL nor OpenGL. It rasterizes code points 32 through 126 once into 8-bit grayscale coverage, packed into a regular grid of 16 columns and 6 rows. Fixed cells allow direct code-point indexing. Unsupported faces, missing glyphs, invalid sizes, and unsupported bitmap formats produce errors. Space has a valid empty cell and the final unused cell stays transparent.

- The requested font pixel size configures FreeType's rasterization scale.
- The advance is the horizontal pen step taken from the hinted font.
- Every logical cell contains the advance span, the font ascent and descent, and the measured extents of the ASCII glyphs. The shared horizontal pen position allows negative left bearings. The shared baseline positions ink above and below it without clipping.
- Each cell has one transparent pixel on each edge. The stride is the logical cell size plus two pixels per axis. The atlas dimensions are the stride multiplied by the grid dimensions.
- Atlas pixels and cell positions have a top-left origin. For a glyph, the ink begins at the pen position plus its left bearing and at the baseline minus its top bearing.
- Cell metadata stores the code point, logical rectangle origin, and normalized density. The density is the sum of normalized grayscale bytes divided by 255 times the logical cell area. Padding is excluded. The metadata is in code-point order and supports later density sorting.

The generator accounts for the sign and row padding of FreeType's bitmap pitch and normalizes grayscale levels to 0–255. The tests compare every occupied cell with a separately rendered FreeType glyph and exercise signed pitch and padded rows with synthetic bitmaps.

The GLES components in src/render/ upload one GL_R8 texture with unpack alignment 1 and sample its red channel. The first uploaded row is the top of the atlas, so the top of the viewport uses texture coordinate v = 0. Nearest filtering and clamp-to-edge need no mipmaps. The GLSL ES 3.00 program mixes independent foreground and background colors and draws an attribute-free triangle in a centered viewport. It uses the largest fitting integer scale when possible and shrinks to fit smaller framebuffers.

The CPU pixels are released after initialization. The static preview keeps the texture and linked program until exit and destroys them before the SDL-owned context. The two short shaders are embedded because this fixed preview has no runtime shader-loading requirement.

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
| FreeType | Rasterizes printable ASCII for the current glyph atlas. Measure generation cost and broader font coverage in later benchmarks. |
| Wayland client APIs and wlr-layer-shell | Provide native output handling and background surfaces where the compositor exposes the protocol. Verify support on intended compositors. |
| PipeWire and an FFT implementation | PipeWire can supply audio samples. Compare FFT options for latency, CPU use, and maintenance cost once audio capture works. |
| Unix domain sockets | Provide machine-local IPC through OS facilities. Define request and access rules when external controls are implemented. |

The engine excludes Qt, QML, Electron, GTK, Chromium, and full game engines. Introduce dependencies only when an assigned milestone demonstrates the need.
