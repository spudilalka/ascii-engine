# Roadmap

1. **Project foundation — complete.** Established the initial build, Debug and Release presets, version reporting, and design documentation.
2. **GPU context and preview window — complete.** Presented a static frame in Debug and Release through SDL3's Wayland backend on NVIDIA OpenGL ES 3.2. Verified resizing, compositor-requested close, and event-driven idle behavior on Hyprland.
3. **Glyph atlas generation — complete.** Rasterized all 95 printable ASCII glyphs and verified cell placement, grayscale coverage, GPU upload, and static atlas presentation.
4. **ASCII grid rendering — complete.** Rendered static mapping and wave grids with one GLES draw call. Verified pixel placement, colors, resizing, CPU texture updates, and borrowed GPU textures.
5. **Procedural scene rendering — complete.** The animated preview generates a density-mapped flow on the GPU, supports capped frame rates and pause/resume, and has integer readback and pacing checks.
6. **Mouse interaction — complete for preview.** Water and Flow combine window-local pointer bindings and analytical impulses. Wallpaper input capabilities and compositor-specific constraints are documented in the architecture.
7. **External scene packages — complete.** Discover TOML packages, switch or reload GLSL transactionally, and update typed parameters live.
8. **Performance and power assessment — TASK-012.** Track reproducible CPU, GPU, power, memory, IPC, and pacing measurements for native wallpapers. Repeat after substantial rendering or compositor changes.
9. **Native Wayland wallpaper integration — complete for one selected output (TASK-011A).** Present shared scenes on a click-through layer-shell background and control them through IPC and Studio. TASK-011B extends output selection and TASK-011C adds opt-in pointer sources.
10. **Audio input and FFT.** Capture audio and expose spectrum data to scenes while measuring latency and CPU use.
11. **IPC and external controls — complete (TASK-008), used by preview and wallpaper.** Enable local, same-user scene and rendering controls, plus typed state snapshots for ASCII Studio.
12. **Multi-output Wayland wallpapers — complete (TASK-011B).** Render selected or all connected outputs in one process with independent frame pacing and shared settings. Independent per-monitor settings and seamless spanning scenes remain future work.
13. **ASCII Studio — complete (TASK-010), used by preview and wallpaper.** The optional Qt Widgets client controls the running engine and builds parameter forms from its metadata. Font changes are transactional.

- **TASK-009 — Stateful scenes and Koi Pond — complete.** The optional bounded CPU agent capability powers a procedural ASCII fish scene. Maintain the stateless GLSL path and collect simulation and rendering baselines.

- **TASK-011C — Interactive native wallpapers.** Existing pointer effects use Wayland input on exposed surfaces or sampled Hyprland cursor position in a click-through mode. Global button events remain future compositor integration.
