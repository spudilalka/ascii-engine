# Authoring a scene (schema 1)

Create a subdirectory of the scene library. Each package needs a UTF-8 `scene.toml` and a GLSL field function. For example, save these two files in `scenes/breath/`.

**scene.toml**

```toml
schema = 1
id = "breath"
name = "Breath"
description = "Traveling light bands"
shader = "scene.frag"
interaction = "none"

[[parameters]]
id = "frequency"
label = "Frequency"
type = "float"
default = 3.0
min = 0.25
max = 12.0
step = 0.25
```

**scene.frag**

```glsl
float scene(vec2 pixel) {
    float x = pixel.x / (gridSize.x * cellPixels.x);
    return 0.5 + 0.5 * cos(6.2831853 * (param_frequency * x - 0.05 * t));
}
```

Start with `ascii-engine --scene-preview --scene breath --font PATH`. In an existing preview, press F6 then Page Up/Down to reach Breath. Change the formula and press F5. The compiler prints diagnostics and a numbered source-file map if compilation fails. Correct the source and press F5 again. These operations need no C++ changes or process restart.

## Manifest

The required top-level fields are schema (integer 1), id, name, description, shader, interaction and parameters. For a scene without controls use `parameters = []` at the top level. Scene IDs also accept hyphens in addition to the parameter ID alphabet `[a-z][a-z0-9_]{0,47}`. Adjacent separators are excluded. Interaction selects an engine trigger profile: `none`, `flow` (vortex), or `water` (radial repulsion). Flow and Water enable the existing motion/press/hold/release bindings. When launching by ID, an explicit --interaction profile overrides the manifest profile. Without --scene, legacy --interaction selects Water or Flow. The fragment function decides how to apply the uniforms. Arbitrary bindings and simulations remain future extensions.

Optional `scale` (0.125–8, default 1) is multiplied by the CLI spatial scale. Optional `preview = "cover.png"` and `assets = ["asset.dat"]` are checked local file references for library metadata. The current renderer does not decode these assets.

Up to 32 parameters can appear in manifest order. Each requires id, label, type and default. An optional description supplies help text. A bool uses TOML true/false and has no numeric fields. An int uses signed 32-bit integers. A float accepts finite TOML floats or integers representable in GLES float range. Numeric min, max and positive step are optional. Bounds default to the type range, and step defaults to 1 for int and 0.1 for float. The default must lie within bounds. Each current value has the declared type; edits are clamped at bounds. Tab selects the next control (the first starts selected), minus/equal steps or toggles it, and Home restores all defaults. Updates affect uniforms and any declared simulation bindings. A change triggers an on-demand redraw when paused.

## GLSL ES 3.00 interface

Define `float scene(vec2 pixel)`. This is the sole required entry point. The engine supplies version, precision, declarations, main and the unsigned grid output. Source files contain GLSL functions and optional quoted includes. Return a finite intensity; the wrapper clamps it to [0,1], rounds to one of 64 levels and writes the corresponding measured glyph index. Zero selects space. The function runs once per complete cell. Its argument is the center measured in physical pixels from the grid's top-left, excluding outer margins.

| Built-in uniform | Type | Meaning |
| --- | --- | --- |
| gridSize, cellPixels | vec2 each | Columns/rows and physical cell width/height |
| scale | float | Manifest scale times preview spatial scale |
| activeTime | float | Unwrapped active seconds, frozen while paused or suspended |
| t | float | Active seconds times animation speed modulo 20. Use periodic functions for a seamless wrap |
| cursor | vec4 | Smoothed position in grid pixels, radius in pixels, signed effective gain (negative for vortex) |
| count, impulses | int, vec4[16] | Active count and records of center xy, age in unwrapped active seconds, signed attenuated amplitude (negative selects shock) |
| waveParams | vec3 | Speed in px/s, wavelength and width in px; meaningful when count is positive |
| lookup | uint[64] | Atlas indices from the engine's coverage-density table |
| lowDensityRamp | vec4 | First two visible lookup levels, as pairs of measured relative ink coverage and lookup coordinate |
| param_ID | bool/int/float | One generated uniform for each parameter definition |

Use any subset of the inputs. Unused uniforms may be optimized out. The wrapper owns glyph selection. The vertex and final atlas shaders are supplied by the engine.

## Optional stateful capability

A package can supply an agent shader without modifying C++. Declare the capability and seed before the parameter array. For example, the shipped Koi Pond package maps its visible `fish_count` control to the engine's count input.

```toml
[simulation]
kind = "swarm-v1"
seed = 237019

[simulation.parameters]
count = "fish_count"

[[parameters]]
id = "fish_count"
label = "Fish count"
type = "int"
default = 8
min = 1
max = 24
step = 1
```

Unbound inputs use the fixed engine defaults. A bound parameter must match the type and fit within the capability range.

| Input | Type | Accepted range | Engine default |
| --- | --- | --- | ---: |
| count | int | 1–24 | 8 |
| speed | float | 0.02–0.28 world units/s | 0.105 |
| turning | float | 0.3–5 radians/s | 2.3 |
| avoid_radius | float | 0.04–0.6 world units | 0.24 |
| avoid_strength | float | 0–4 | 1.2 |
| feed_radius | float | 0.05–1.5 world units | 0.55 |
| feed_duration | float | 0.5–20 simulation seconds | 5 |
| feed_count | int | 1–24 agents per press | 3 |
| shoal | bool | true/false | false |

Stateful entry points have four additional uniforms. `agentCount` is the active count. `agentView.xy` is the pixel-space origin and `agentView.z` is pixels per world unit. Convert a physical cell center using `(pixel - agentView.xy) / agentView.z`. Each `agentPose[i]` contains world position `xy` and forward vector `zw`. Each `agentStyle[i]` contains swim phase in radians, a size factor, a stable variation in [0, 1), and speed in world units/s. Index only the active range.

The Koi Pond package places material, water, silhouettes and wake formulas in its GLSL. The public parameters `fish_size`, `ripple_strength`, `wake_strength` and `water_intensity` affect that shader. The bound parameters affect the CPU model. A Fireflies package could render each pose as a pulsing light and use its phase and variation to modulate brightness. Other steering laws, persistent state fields or simulation dimensions require engine changes.

## Shared effects and file references

Water and Koi Pond include `shared/effects/low-density.glsl` and call `ditherLowDensity(level)` for the water field. A fixed 4 × 4 grid pattern blends the dimmest glyphs and space over neighboring cells. The thresholds follow measured coverage when the atlas changes. Zero still maps to space, and brighter levels use the ordinary density lookup.

Use `#include "shared/effects/pointer.glsl"` for `displace(pixel, hover)`, `"shared/effects/waves.glsl"` for `waveSum(pixel)` (ripple and shockwave), and `"shared/effects/flow.glsl"` for `flowField(pixel)`. See the shipped Water entry for composition. Local quoted includes resolve relative to their containing file; the reserved shared/ prefix selects the engine shader directory. Each include directive occupies its own line. Other preprocessor directives, including version directives, are rejected. Files expand once, cycles are rejected, nesting is limited to 12, and expanded source is limited to 1 MiB. Each input text file is limited to 256 KiB. Absolute references, parent traversal and symbolic-link references inside these roots are rejected.

## Discovery and lifecycle

The development build records source-tree scene and shared shader roots at CMake configuration time. It runs from any current directory while those resources remain available. Supply `--scene-dir PATH` to choose another library; shared effects still use the configured shader root. The list command works without Wayland. Discovery examines immediate package directories in sorted path order and reports invalid manifests. For duplicate IDs the first valid manifest wins. Navigation wraps in ID order. Missing or invalid candidate source is diagnosed when activated.

Switching starts with the new defaults, clears impulses and holds, and keeps the clock and compatible GPU resources. F5 rereads the manifest, entry and transitive includes. It stages and links a candidate before replacing the active program. Values survive by ID when their types and bounds remain compatible. Reload retains pointer state for the same effective profile. F6 updates discovery, leaving the displayed scene running. A changed ID needs F6 and a new selection. The legacy number keys still select original Flow (0), Water (1), or interactive Flow (2).

Use trusted local shaders. Directory checks constrain file references, but do not bound shader execution time, driver compilation cost, or numerical behavior. The shader interface supplies an intensity field with bounded pointer history and optional agent samples. The built-in CPU capability owns persistent simulation state. Asset samplers, custom passes and native extensions remain future work.
