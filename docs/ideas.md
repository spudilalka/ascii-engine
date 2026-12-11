# Ideas

These are candidates for experiments. The [roadmap](roadmap.md) tracks scheduled milestones.

- Character rain with trails and configurable density.
- Particle swarms following the procedural flow field.
- Dithered photo and pixel-art conversions with palette presets.
- Spectrum bars and audio-driven patterns.
- Local color changes driven by pointer pressure or velocity.
- Crossfades and wipes between scenes.
- Shared palettes and glyph presets, with per-output overrides.
- Automatic frame-rate reduction for static scenes or quiet periods.

## Future inputs and effects

- Static image and video sources, with hardware-accelerated video decoding as an option.
- Real-time luminance-based ASCII conversion, edge-aware character mapping, and preservation of original image colors.
- Configurable preprocessing, composable ASCII grid effects, dithering, and glitch effects.
- Unicode and Braille glyph sets.
- Cached ASCII animation sequences.
- Numerical water simulation with persistent feedback textures, GPU particles and physically displaced ASCII glyphs.
- Image reveal effects, animated gravity wells, fluid-like cursor trails, and composable interactions on image and video sources.
- A separate live wallpaper editor and shareable scene presets.

These ideas are unimplemented. [Grainrad](https://grainrad.com/) and [ASCII Magic](https://www.ascii-magic.com/) are functional and visual references for future experiments.

## Future scene concepts and tools

**Koi Pond** would keep a bounded school of ASCII fish with independent headings, animated bodies and tails. Subtle cursor ripples and fading trails would persist as fish avoid a moving pointer. Left click would attract the nearest fish; a stronger right-click disturbance would scatter nearby fish. Fish would gradually return to autonomous swimming, with optional shoaling. Expose fish count, swimming speed and interaction strength as controls.

The current field receives time and pointer history but cannot retain an individual fish's position between frames. A small bounded CPU simulation could supply fish transforms to the grid shader. Future GPU feedback textures could retain denser state. A restricted behavior API could later express scene-specific rules after the data model and resource budgets are established. These are design options for later milestones.

Other original scene concepts include Fireflies, an interactive creature, a miniature solar system, a black hole, a rainy city, procedural terrain and image disintegration.

**ASCII Studio** is a planned application in a separate process. Its library would select scenes and generate live controls from manifest types, labels, ranges and steps. It would edit input bindings, palettes, fonts and glyph sets, display a live preview and performance statistics, save presets, and edit and reload shaders. Future IPC would address a running preview or wallpaper. The renderer remains independent of Qt and other GUI frameworks.


### Koi Pond preparation (TASK-009)

Start with a bounded CPU simulation selected by a package capability. Keep deterministic fish positions, velocities and headings in renderer-owned scene state. Advance a fixed-step clock with a bounded catch-up budget and pause it with the scene. Use time-based steering for autonomous movement, pointer avoidance and click attraction. Preserve the existing trigger bindings and impulses. Emit a compact fish transform array for the first GPU pass so the package can shade animated bodies and tails, the cursor trail and water in a single grid render. Add typed controls for fish count, speed and interaction strength, and define switch/reload migration rules for compatible simulation versions.

A data-driven built-in simulation can expose tuning and choose behaviors through the manifest while keeping ownership and limits predictable. GPU feedback would require persistent textures, extra passes, resize and reload migration, and a separate timing discussion. Restricted scripting would add a runtime, determinism requirements, error isolation and a resource budget. Start with one bounded built-in simulation and evaluate those extensions after its workload and authoring needs are known. The stateless GLSL field used today cannot retain fish positions or velocities between frames.
