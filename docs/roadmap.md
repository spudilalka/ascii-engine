# Roadmap

1. **Project foundation.** Establish the dependency-free build, Debug and Release presets, version executable, and design documentation.
2. **GPU context and preview window.** Validate EGL and GLES capabilities and present a basic frame in a preview window.
3. **Glyph atlas generation.** Rasterize a configurable glyph set and inspect atlas quality and coverage.
4. **ASCII grid rendering.** Map grid cells to glyphs and verify positioning, colors, and output scaling.
5. **Procedural scene rendering.** Evaluate a reference GLSL scene at grid resolution and render it through the glyph pass.
6. **Mouse interaction.** Add pointer input to the preview and determine what input can reach wallpaper surfaces.
7. **Performance benchmarking.** Establish reproducible CPU, GPU, memory, and frame pacing baselines.
8. **Scene configuration and hot reload.** Define scene settings and preserve the last working scene when a reload fails.
9. **Native Wayland wallpaper integration.** Validate background-layer surfaces and compositor pacing where the protocol is available.
10. **Audio input and FFT.** Capture audio and expose spectrum data to scenes while measuring latency and CPU use.
11. **IPC and external controls.** Add machine-local scene and runtime controls.
12. **Multi-monitor support.** Validate per-output sizing, scaling, timing, and monitor hotplug.
13. **Optional settings application.** Evaluate a separate settings interface once configuration and external controls stabilize.
