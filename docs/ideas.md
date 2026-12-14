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

**Koi Pond** now uses a seeded CPU school and an external shader for animated bodies and tails. Future versions could add per-species behavior, obstacles and textured pond features.

The existing stateful capability exposes a fixed agent model. Future GPU feedback textures could retain denser state. A restricted behavior API could later express scene-specific rules after the data model and resource budgets are established.

Other original scene concepts include Fireflies, an interactive creature, a miniature solar system, a black hole, a rainy city, procedural terrain and image disintegration.

**ASCII Studio** is a planned application in a separate process. Its library would select scenes and generate live controls from manifest types, labels, ranges and steps. It would edit input bindings, palettes, fonts and glyph sets, display a live preview and performance statistics, save presets, and edit and reload shaders. Future IPC would address a running preview or wallpaper. The renderer remains independent of Qt and other GUI frameworks.


### Stateful scene directions after Koi Pond

Fireflies can declare the same seeded agent capability, choose slower speeds and milder turns, and render each agent as a pulsing point with a soft trail. Phase, variation and speed are already available to the shader. Existing attraction and repulsion work for any package using these agents. Terrain-following motion, custom per-agent state and additional spatial dimensions would need engine work.

Future infrastructure includes transactional font replacement, an installed resource layout with XDG discovery, and versioned reproducible benchmark tools. GPU feedback or restricted scripting would require a dedicated state and scheduling interface.

### Landscapes and desktop experiments

- Infinite procedural ASCII landscapes with height fields, FBM noise, procedural camera movement, and ray marching at grid resolution.
- Sunset Valley with mountains, atmospheric fog, clouds, and future per-cell color.
- Seamless panoramic landscapes spanning multiple outputs.
- Procedural fish with articulated body motion, independently animated fins, depth, lighting, and changing silhouettes.
- Consistent matte-glass desktop styling inspired by the current Kitty transparency and compositor blur.
