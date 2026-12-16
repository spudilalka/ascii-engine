# Preliminary architecture

The proposed rendering design is subject to experimental verification. The current preview has validated native Wayland window creation, an accelerated GLES context, grayscale atlas sampling, and buffer swaps on one development system. The GPU grid renderer has also been tested against a CPU pixel reference. The flow scene and its preview scheduler have also been verified on the development GPU. The native wallpaper backend presents the same scene renderer through EGL on a layer-shell background surface.

## Preview backend

`src/preview.cpp` owns SDL initialization, the Wayland window, context creation, and event dispatch. SDL handles EGL and window presentation. `src/main.cpp` handles command-line options and calls the preview entry point, which exposes no SDL types. SDL-specific window and input types stay in the preview backend. Both backends supply the current GLES context and framebuffer dimensions to the shared renderer.

The preview requests double-buffered OpenGL ES 3.0 with no depth, stencil, or multisample buffers. It verifies the runtime API and version and rejects known software renderers. The static preview draws initially, then blocks in `SDL_WaitEvent` and draws on window changes or exposure. Each draw uses the framebuffer's current pixel size. Minimized or zero-area windows skip rendering, and an unsupported swap interval is reported as a warning.

## Native wallpaper backend

`src/wayland_wallpaper.cpp` binds named `wl_output` globals at version 4, the compositor, and layer-shell up to the version of the vendored protocol. Each selected output gets a background layer with namespace `ascii-engine`, four anchors, a zero requested size, exclusive zone −1, keyboard interactivity disabled, and a click-through input region by default. A layer commits without a buffer and acknowledges its own configure. Once its logical dimensions are valid, the backend creates a wayland-egl window and EGL surface at logical size × integer scale.

One render thread owns the EGL display and GLES context. The context renders to each ready EGL surface in turn and can stay current without a window when every selected output is absent. Each output owns a `ScenePlayer`, a grid texture and FBO, an independent agent simulation, a callback and a frame deadline. The scene program, parameter uniforms, glyph renderer and atlas are shared. The scene pass updates output-dependent uniforms before each draw. Each agent simulation advances only when its own grid is generated.

A pending frame callback gates only its surface. The main thread renders at most one due frame per output in each pass, then sleeps until the earliest eligible deadline or an event on the Wayland, signal or IPC descriptor. The thread uses `wl_display_prepare_read`, flushes outgoing requests, then reads or cancels the prepared read and dispatches events. The driver can still block inside EGL calls on the shared thread. See the [measurements](benchmarks.md) for observed swap times.

The backend destroys views when their globals are removed or the compositor closes their layers. Zero or overflowing configured dimensions suspend that view until a valid configure or scale arrives. The registry drives reconnection under the same name in explicit mode and attachment to any newly advertised named output in all-outputs mode. A layer that is closed while the connector remains present drops out until the connector is advertised again.

SIGINT and SIGTERM stop the loop through `signalfd`. The IPC server stops before the GLES resources are released. Output destruction detaches the EGL surface if it is current, releases its EGL and Wayland window resources and drops the frame callback and layer. The shared context retains the scene and global controls while there are zero drawables. The Wayland connection outlives the native EGL objects. The input mode determines whether the wallpaper accepts pointer focus. It never binds a keyboard.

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

`FlowScene` owns a replaceable GLSL ES 3.00 scene program, a framebuffer, and a level-zero `GL_R8UI` texture with one byte per cell. The preview destroys scene and renderer resources while the context is current. The scene API accepts complete-cell dimensions and scene time and exposes a borrowed texture view. It has no SDL or compositor dependency.

1. Bind the scene draw framebuffer, set the viewport to columns × rows, disable blending, depth, stencil and scissor tests, and draw one fullscreen triangle. Each fragment writes an unsigned atlas index. Attachment row zero represents the output's top row because the glyph pass fetches the grid using logical top-down coordinates. This shader has no texture samplers.
2. Bind the window framebuffer, set its pixel viewport, and draw a second fullscreen triangle. The existing renderer fetches the borrowed grid and the `GL_R8` atlas and colors coverage and margins. Both passes cover their targets. A drawable with zero complete cells needs only a background clear.

The scene validates dimensions, byte-count bounds and `GL_MAX_TEXTURE_SIZE` before allocating. It checks framebuffer completeness when attaching storage. The integer texture uses nearest filtering and clamp-to-edge sampling. Storage changes only when positive grid dimensions differ from the last allocation, and the framebuffer object survives resizes. The steady-state passes share the texture directly, without CPU grid uploads, readback, or explicit GPU synchronization.

The field combines a vertical sine wave with horizontal and diagonal phase distortions. Cell centers are expressed in physical glyph pixels and normalized by the shorter grid extent on both axes. `scale` controls spatial frequency. The time uniform is active seconds multiplied by `speed`, wrapped at the common period of 20 scene seconds. At initialization, the CPU sorts the wave palette (` .:-=+*#%@`) by measured coverage, resolves each of 64 intensity bins to the nearest density, and uploads the atlas indices in one unsigned uniform array. Bin zero always selects space. The shader rounds the normalized field to the nearest bin.

## Scene packages and program lifetime

The CPU package library uses the installed toml++ parser and searches a configured root on startup or F6. It produces metadata, typed defaults and a deterministic ID index independently of SDL and GLES. The preview owns navigation and trigger state. FlowScene owns the persistent grid texture and framebuffer plus the active program, current values and cached uniform locations. The engine supplies the shader ABI, a fullscreen vertex shader, density mapping and the final glyph pass. Packages supply field functions, defaults and an interaction profile. See [Scene authoring](scene-authoring.md).

Switching and F5 stage fresh metadata, expanded GLSL, a linked program, and validated uniform values before replacing the active objects. A failed load leaves the current scene available for rendering and retry, including after a failed rescan or package removal. Manual actions may allocate and block for compilation. A running frame performs no package I/O, compilation or parameter-name lookup. Switching resets parameters and pointer disturbances and retains the active clock. Reload keeps compatible values; changing the effective interaction profile clears its disturbances. Earlier interaction-level TOML sketches below describe future custom bindings.

## Stateful scenes

A package can opt into the built-in `swarm-v1` simulation. It supplies independently moving agents and an interpolated sample of their positions, headings, phases, size variation and speed. The CPU simulation has no SDL, Wayland or GLES dependency. A stateless package uses the existing shader interface and allocates no agent state.

The engine keeps up to 24 agents and a 64-event queue. Initialization uses the manifest seed and stratified spawn positions. Each active step copies neighboring positions, combines autonomous steering, look-ahead boundary avoidance and separation, and optionally aligns with nearby headings. It limits angular velocity and eases speed toward the requested pace. At each render it interpolates the two most recent simulation states. The active clock advances in 1/60-second steps, at most eight per frame. After a long stall, the oldest elapsed step budget is discarded.

The world is 1.6 × 1 units with a top-left origin and downward Y. It fits centered in the complete-cell pixel grid with one isotropic scale. Resizing changes the projection, so the agents retain their world positions and proportions. The shader receives two vec4 records per active agent. Candidate linking checks the conservative fragment uniform budget against the GLES implementation. Only active records are uploaded. Both kinds of package keep the two-pass renderer.

Recent motion produces a decaying local repulsion. A stationary pointer contributes no sustained avoidance. A left press gives a bounded set of nearby agents spaced targets around the click. A right press cancels attraction for affected agents and gives them a temporary heading away from the disturbance and a gradual speed boost. Panic takes priority over attraction and attraction over pointer movement. Boundary and separation steering contribute throughout. Hold and release retain the existing ripple bindings and do not initiate agent steering. The existing movement and click flags gate both ripples and agent events.

Switching away releases agent state. Selecting a package begins from the declared seed, while reload keeps the agents if the scene ID, capability and seed match. An incompatible seed starts a new instance. A failed candidate leaves both program and agents live. Count edits keep the surviving indices, with inactive slots kept for possible reactivation. Pausing keeps the last submitted active time and discards pending input. The renderer only redraws on demand while paused. These operations reuse the existing texture, FBO and atlas.

## Runtime control

RuntimeControl owns the scene catalog, current display settings and pointer configuration used by both the keyboard and IPC. FlowScene remains the owner of the active shader and parameter uniforms. SDL user events wake the preview. A semaphore eventfd wakes the wallpaper loop. Both deliver one IPC request at a time on the GLES thread. One socket worker converts newline-delimited JSON into bounded queued work and sends the completed response. State responses describe one render-thread snapshot. While idle, the worker sleeps in poll and paused SDL waits for events. See the [IPC protocol](ipc-protocol.md).

The development scene and shared shader roots still point into the source tree. Future installation should place bundled resources at a stable data path and provide XDG discovery for user scene libraries while preserving explicit overrides.

## ASCII Studio and font replacement

The optional Studio target uses Qt Widgets for controls and QLocalSocket for asynchronous IPC. The engine owns the only renderer and has no Qt dependency. Studio keeps one request in flight, coalesces unsent edits, refreshes after mutations, and reconnects on transport loss. The parameter panel comes from scene metadata. Scene-scoped mutations carry the active ID and revision, so late requests cannot write a parameter on a different scene. Idle connected Studio sends no requests.

Runtime font replacement creates and validates a candidate atlas and glyph renderer. When grid dimensions change, it stages a texture and complete framebuffer before swapping them into service. Wallpaper mode stages grid storage for all drawable outputs before changing any shared font uniforms, then installs the atlas and updates every player's grid geometry. The platform surface, context, scene program and simulation survive. Atlas preparation runs on the context thread, so expensive user-triggered changes can interrupt frame scheduling.

## Scene scheduling

The animated loop uses a monotonic clock and absolute deadlines. It renders one due frame, advances the deadline by whole periods past its start time, and subtracts time spent drawing and swapping from the wait. Missed periods produce no catch-up batch. SDL waits for an event or the deadline rounded up to milliseconds. It handles at most 64 events before checking the clock again. Swap interval 1 remains requested. A blocking swap, the refresh rate, or compositor scheduling can reduce the achieved rate.

Pausing freezes the last submitted time. An expose can draw the cached grid; a change in grid dimensions regenerates it at the frozen time. Resume continues from that sample. Hidden, minimized and zero-area drawables suspend submissions and timed waits. A sub-cell drawable can present its background on demand. The window system must report visibility changes: losing focus or being covered does not reliably signal invisibility on Wayland. The native backend also gates these two GLES passes on its outstanding frame callback. A callback reflects compositor pacing, which can vary independently of visibility.

## Rendering and platform responsibilities

`ScenePlayer` owns one drawable's schedule and redraw state and drives the common scene and glyph passes through `RuntimeControl` and a scene target. Both backends notify their player after each successful buffer submission. Wayland objects, SDL events, drawable geometry, and buffer presentation belong to the platform backend.

Possible scene inputs include elapsed time, pointer coordinates, audio spectrum, a palette, and user-defined parameters. The platform and audio sources should provide these inputs without making scene evaluation depend on Wayland or PipeWire. Test pointer delivery on wallpaper surfaces before relying on it for desktop-wide effects.

## Profiling and power management

The default wallpaper cap is 30 FPS. A lower cap reduces the number of draws and commits. Driver clock states, full desktops and compositing can keep board power above desktop idle. The engine provides manual FPS and pause controls. Window coverage alone gives no dependable visibility signal from compositor frame callbacks. Automatic game detection and per-output suspension would need a trustworthy compositor event or an explicit user policy.

The dual-output path shares the glyph atlas, scene program and EGL context. Independent grid attachments and output buffers still consume device memory. The resource audit uses process PSS and private memory alongside device accounting. Dedicated benchmark binaries and the optional preload probe collect frame and GPU data outside the production rendering path. See the [benchmark tools](../tools/benchmarks/) and [measured results](benchmarks.md).

## Candidate dependencies

| Candidate | Reason and validation |
| --- | --- |
| EGL, OpenGL ES 3.x, GLSL | EGL can create a context for GPU shader passes. Confirm driver capabilities and measure both passes before choosing required GLES features. |
| FreeType | Rasterizes printable ASCII for the current glyph atlas. Measure generation cost and broader font coverage in later benchmarks. |
| Wayland client APIs and wlr-layer-shell | Provide native output handling and background surfaces where the compositor exposes the protocol. Verify support on intended compositors. |
| PipeWire and an FFT implementation | PipeWire can supply audio samples. Compare FFT options for latency, CPU use, and maintenance cost once audio capture works. |
| Unix domain sockets | Provide machine-local IPC through OS facilities. Define request and access rules when external controls are implemented. |

The engine excludes Qt, QML, Electron, GTK, Chromium, and full game engines. Introduce dependencies only when an assigned milestone demonstrates the need.

## Pointer input and analytical water

SDL supplies window-local logical coordinates. Each component is multiplied by framebuffer size / logical size on that axis, then the integer top-left grid margin is subtracted. The grid origin matches the glyph pass. Cell centers use physical glyph width and height. Margin and empty-grid hits have no effect. Existing wave centers retain their physical distance from the top-left grid origin through a resize.

The backend maps SDL events to position, availability and independent button transitions. The interaction state only sees grid pixels and unwrapped active seconds. It handles hover, motion, press, hold and release. One hover binding chooses radial repulsion or tangential vortex; movement and each of the three buttons' press/hold/release slots can choose disabled, ripple or shock. These typed bindings exclude other trigger/effect combinations. Canceling input clears all holds. CPU smoothing for both cursor and influence uses `1-exp(-14*dt)`. The event loop samples input without requesting an extra render per event. Hold deadlines skip missed periods and produce at most one impulse per held button per frame.

Motion needs both the distance and interval thresholds since the last emission. Its gain is 0.36, compared with 1.25 on press, 0.72 on hold and 0.8 on release. The ordered array stores up to 16 impulses. Expiration removes records aged three seconds; overflow evicts the oldest surviving record. The last displayed state is checkpointed for pause and suspension. Events received during pause do not queue disturbances. Restoring starts with cleared holds. Base speed and phase wrapping affect only the flow pattern.

The scene program receives one vec4 per active impulse with center, age and signed attenuated gain (negative selects shock). Temporal attenuation is shared across cells and computed once per record on the CPU. GPU calculations use physical pixels. In the equations below, `age` is active seconds and `r` is distance to the original center.

```glsl
offset = r - age * speed;                // shock: 1.6 times speed
u = offset / width;                      // shock: 0.55 times width
wave = gain * cos(tau*offset/wavelength) * exp(-u*u); // shock: 1.45 times wavelength
```

Gain includes `exp(-damping*age)` and a smoothstep fade over the final 0.65 s. Cells beyond 3.5 envelope widths skip the carrier. Signed contributions interfere before compression. Water uses `0.035 + 0.026*flow + 0.15*abs(hover) + 1.45*abs(sum)/(1+abs(sum))`. Interactive Flow adds `0.55*sum/(1+abs(sum))` to the distorted base. The hover displacement is `strength*influence*exp(-dot(delta,delta)/(radius*radius))` times either the radial offset or its 90-degree rotation. Original Flow uses zero influence and zero impulses. Quantization to the existing density lookup is the final step.

The GL_R8UI generation and atlas passes still require two draws. The scene links once and checks fragment uniform capacity conservatively at 89 vectors, within the GLES 3.0 minimum of 224. Active impulses use up to 256 bytes of uniform payload. Preset and trigger switches need no new GPU resources.

### Future configuration sketch

A future loader could populate the same binding slots and parameters. The preview currently uses code defaults and CLI overrides.

```toml
[interaction.hover]
effect = "vortex"
radius = 150
strength = 0.55
[interaction.move]
effect = "ripple"
min_distance = 18
emit_interval = 0.075
[interaction.press.right]
effect = "shockwave"
[interaction.hold.left]
effect = "ripple"
emit_interval = 0.32
[interaction.release.middle]
enabled = true
effect = "ripple"
```

### Wallpaper pointer input

The default `none` mode commits an empty input region on every layer. The `surface` mode enables hit testing on the wallpaper and attaches a pointer to the first pointer-capable Wayland seat. The layer continues to disable keyboard interactivity. Runtime mode changes commit input region state independently of buffer presentation and preserve the EGL context, shaders and simulations.

Wayland enter/leave identifies the output surface. Motion is coalesced between button transitions and before rendering. A button transition flushes any pending motion to preserve its location. Logical coordinates use the same framebuffer and centered-grid conversion as SDL. During an implicit grab, Wayland continues to report events to the original surface. Coordinates outside its usable grid suspend effects, and a release still clears that button's state. Leave clears targeting and held buttons while existing ripples age normally. Pause, seat loss, output removal and mode switches discard pending input and clear button state. [Wayland surface and pointer specification](https://wayland.freedesktop.org/docs/html/apa.html)

Each wallpaper player owns its own Interaction and agent state. RuntimeControl shares the interaction configuration. Both native sources and SDL use ScenePlayer to send mouse movement and button triggers to the existing ripple and agent implementation. Button-driven sources never broadcast to other players.

Hyprland 0.57.2 advertised the ordinary seat, xdg-output and focused relative-pointer support. Its documented IPC event stream supplies no passive global motion or button stream. In the explicit `hyprland` mode one worker queries `j/cursorpos` on the current instance's Unix socket. It limits requests to one every 34 ms, applies a 100 ms request budget, backs off to one second after failures and keeps only the latest changed position. The render thread consumes samples through eventfd. Logical output origin and size come from xdg-output and may be negative. The worker sleeps with tracking disabled, including pause, absent drawables or disabled hover and motion. Existing Wayland compositor disconnection tears down the process. A failed cursor socket clears the position without changing the input region, and the worker retries the same instance path. [Hyprland IPC](https://wiki.hypr.land/ipc/) [hyprctl commands](https://wiki.hypr.land/configuring/core/advanced-configuration/using-hyprctl/)

Global button input would require a compositor-supported passive event protocol or an explicitly installed extension. Hyprland's C++ event hooks are in process and expose version-sensitive internals. A plugin would require ABI compatibility with each installed release, user approval and tests around grabs, lock screens and event delivery. No such integration is used here.
