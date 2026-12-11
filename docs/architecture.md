# Preliminary architecture

The proposed rendering design is subject to experimental verification. The current preview has validated native Wayland window creation, an accelerated GLES context, grayscale atlas sampling, and buffer swaps on one development system. The GPU grid renderer has also been tested against a CPU pixel reference. The flow scene and its preview scheduler have also been verified on the development GPU. Native wallpaper protocol support remains a future milestone.

## Preview backend

`src/preview.cpp` owns SDL initialization, the Wayland window, context creation, and event dispatch. SDL handles EGL and window presentation. `src/main.cpp` handles command-line options and calls the preview entry point, which exposes no SDL types. The future renderer can work with a current GLES context and framebuffer dimensions supplied by a platform backend. SDL-specific types and APIs stay in the temporary preview backend so a native layer-shell backend can provide those inputs later.

The preview requests double-buffered OpenGL ES 3.0 with no depth, stencil, or multisample buffers. It verifies the runtime API and version and rejects known software renderers. The static preview draws initially, then blocks in `SDL_WaitEvent` and draws on window changes or exposure. Each draw uses the framebuffer's current pixel size. Minimized or zero-area windows skip rendering, and an unsupported swap interval is reported as a warning.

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

## ASCII grid rendering

The static pipeline is a CPU producer, a GL_R8UI grid texture, a GL_R8 glyph atlas, and a fullscreen fragment pass. The atlas and grid use a top-left origin. Each row-major grid byte holds a glyph index from 0 to 94, where index 0 is space and the index for another printable ASCII code point is its code point minus 32. The CPU checks dimensions, byte count and index range before upload. A 0 × 0 grid with no data draws only the background.

The preview computes the complete-cell grid from the framebuffer pixel size and the atlas's logical cell dimensions. The complete cells are centered, with any odd remainder assigned to the right or bottom margin. A larger grid supplied to the renderer exposes its upper-left complete cells. Each cell uses one framebuffer pixel per logical atlas pixel, with no atlas padding between output cells.

GLSL ES 3.00 converts framebuffer coordinates to a top-left origin and rejects pixels outside the grid before texture fetches. It fetches the glyph index with usampler2D and texelFetch, then applies the atlas stride plus one pixel of padding to locate the coverage texel. The coverage mixes the two uniform colors. A nonempty grid uses one fullscreen triangle. Empty or sub-cell framebuffers use a background clear when drawable.

The renderer accepts a span of CPU indices or borrows a compatible level-zero GL_R8UI texture from a caller. A borrowed texture must describe its actual dimensions and use top-down rows. It remains owned by the caller. CPU uploads allocate storage only when the positive dimensions change and use glTexSubImage2D for content. The upload checks the device texture size and restores unpack alignment. The static producer marks the grid for upload only when its complete-cell dimensions change. An empty state retains any allocated grid texture for later reuse. The atlas and GLSL program are reused across changes to the grid and colors.

The mapping producer cycles through all 95 indices in row-major order. The wave evaluates a fixed trigonometric field once per cell. Its coordinates use each cell's physical width and height and a common scale based on the shorter grid side. The field's normalized level maps into the measured density range of the selected palette. The nearest measured density wins, with ties choosing the lower density and then the lower ASCII code point.

## Animated flow pipeline

`FlowScene` owns an embedded GLSL ES 3.00 program, a framebuffer, and a level-zero `GL_R8UI` texture with one byte per cell. The preview destroys scene and renderer resources while the context is current. The scene API accepts complete-cell dimensions and scene time and exposes a borrowed texture view. It has no SDL or compositor dependency.

1. Bind the scene draw framebuffer, set the viewport to columns × rows, disable blending, depth, stencil and scissor tests, and draw one fullscreen triangle. Each fragment writes an unsigned atlas index. Attachment row zero represents the output's top row because the glyph pass fetches the grid using logical top-down coordinates. This shader has no texture samplers.
2. Bind the window framebuffer, set its pixel viewport, and draw a second fullscreen triangle. The existing renderer fetches the borrowed grid and the `GL_R8` atlas and colors coverage and margins. Both passes cover their targets. A drawable with zero complete cells needs only a background clear.

The scene validates dimensions, byte-count bounds and `GL_MAX_TEXTURE_SIZE` before allocating. It checks framebuffer completeness when attaching storage. The integer texture uses nearest filtering and clamp-to-edge sampling. Storage changes only when positive grid dimensions differ from the last allocation, and the framebuffer object survives resizes. The steady-state passes share the texture directly, without CPU grid uploads, readback, or explicit GPU synchronization.

The field combines a vertical sine wave with horizontal and diagonal phase distortions. Cell centers are expressed in physical glyph pixels and normalized by the shorter grid extent on both axes. `scale` controls spatial frequency. The time uniform is active seconds multiplied by `speed`, wrapped at the common period of 20 scene seconds. At initialization, the CPU sorts the wave palette (` .:-=+*#%@`) by measured coverage, resolves each of 64 intensity bins to the nearest density, and uploads the atlas indices in one unsigned uniform array. Bin zero always selects space. The shader rounds the normalized field to the nearest bin.

## Preview scheduling

The animated loop uses a monotonic clock and absolute deadlines. It renders one due frame, advances the deadline by whole periods past its start time, and subtracts time spent drawing and swapping from the wait. Missed periods produce no catch-up batch. SDL waits for an event or the deadline rounded up to milliseconds. It handles at most 64 events before checking the clock again. Swap interval 1 remains requested. A blocking swap, the refresh rate, or compositor scheduling can reduce the achieved rate.

Pausing freezes the last submitted time. An expose can draw the cached grid; a change in grid dimensions regenerates it at the frozen time. Resume continues from that sample. Hidden, minimized and zero-area drawables suspend submissions and timed waits. A sub-cell drawable can present its background on demand. The window system must report visibility changes: losing focus or being covered does not reliably signal invisibility on Wayland. A future native wallpaper backend can supply dimensions, active time and frame callbacks to the same two GLES passes.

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
