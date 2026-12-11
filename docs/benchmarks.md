# Benchmark methodology

Use Release builds and record the commit, compiler, GPU driver, kernel, compositor, display configuration, scene, glyph atlas, and frame-rate cap. Warm up each case before sampling, repeat runs under comparable conditions, and report the measurement window, sample count, and variation.

| Metric | Method |
| --- | --- |
| CPU usage | Sample process CPU time over wall-clock time and report percentage relative to one logical CPU. |
| GPU frame time | If supported, use asynchronous GPU timer queries for the scene and glyph passes. Read results later and discard invalid or disjoint samples. |
| Resident memory | Record steady-state and peak RSS with OS process counters. |
| GPU memory | Use driver-provided process attribution where available. Report unavailable attribution separately from estimates based on known allocations. |
| Frame pacing | Record frame intervals and, where supported, compositor presentation timing. Report median and tail percentiles plus missed frame deadlines. |
| Idle consumption | Sample CPU, GPU activity, memory, and redraw behavior for a static scene and with the engine paused. |
| Compositor overhead | Compare compositor CPU and GPU activity against the same desktop with the engine stopped. Keep display settings and background workload fixed. |

Vary display resolution and ASCII grid dimensions independently to measure the cost of each rendering pass. Include common cases such as 1080p, 1440p, and 4K where hardware permits. Compare static and animated scenes, capped and uncapped modes, and single and multiple outputs once those modes exist.

Record unsupported metrics alongside results. Full baseline measurements and targets will come from later experiments.

## Static atlas preview observation

A Release atlas preview with Liberation Mono Regular at 24 pixels ran on Hyprland 0.56.2 and an NVIDIA GeForce GTX 1660 SUPER with driver 615.78.08. After one second of settling time, a 5.000-second sample recorded no increase in process user plus system CPU ticks from `/proc/<pid>/stat` (100 ticks per second) and no new buffer attachments to the preview surface in `WAYLAND_DEBUG=client`. Resizing to 240 × 150 triggered six new buffer attachments. This observation covers one static window and a short measurement interval. Initialization time, GPU timing, and process and GPU memory were not measured.

## Static grid preview observation

A Release wave preview with Liberation Mono Regular at 16 pixels ran on Hyprland 0.56.2 and an NVIDIA GeForce GTX 1660 SUPER with driver 615.78.08. A five-second interval without Wayland configure events had no new preview buffer attachments, no texture uploads or allocations, and no increase in process CPU ticks. Buffer attachments came from WAYLAND_DEBUG=client, texture calls from a temporary GLES call tracer, and CPU time from user plus system ticks in /proc/<pid>/stat at 100 ticks per second.

Changing the framebuffer from 353 × 229 to 354 × 230 kept the 32 × 12 grid, submitted three buffers, and made no texture allocations or uploads. Resizing to 499 × 275 changed the grid to 45 × 14, submitted three buffers, and performed one GL_R8UI allocation and one content upload. The atlas was uploaded once during startup. This observation covers one static workload and one compositor. GPU execution time, compositor impact, and memory were not measured.

## Animated flow preview (TASK-005)

Release build, native Wayland on Hyprland, NVIDIA GeForce GTX 1660 SUPER, GLES 3.2 driver 615.78.08, and requested and reported swap interval 1. The test resized the preview to a stable 720 × 475 framebuffer. At 16 px, Liberation Mono Regular produced 11 × 19 px cells, a 65 × 25 integer grid (1,625 bytes), and a 208 × 126 coverage atlas (26,208 bytes). Speed was 0.5 and scale was 1.

| Target FPS | Seconds | Successful swaps | Swaps/s | Process CPU ticks | CPU (% of one core) | Mean CPU-side frame time including swap (ms) |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 15 | 5.0002 | 75 | 15.000 | 1 | 0.20 | 0.121 |
| 30 | 5.0001 | 150 | 29.999 | 3 | 0.60 | 0.097 |
| 60 | 5.0002 | 300 | 59.998 | 6 | 1.20 | 0.086 |

A temporary preload probe counted successful `SDL_GL_SwapWindow` returns, GLES draw calls, texture storage definitions, subimage updates, and framebuffer creations. Frame time spans the first scene framebuffer bind through swap return, using `CLOCK_MONOTONIC`. It excludes waiting for the next deadline and includes driver calls and probe overhead. Process CPU uses user plus system ticks from `/proc/<pid>/stat` at 100 Hz. Each row is one settled five-second interval; a single tick corresponds to about 0.2 percentage points. Successful swaps measure application submissions. Display presentation timestamps and GPU execution times were not measured.

The three intervals recorded 150, 300 and 600 draw calls respectively, with zero texture storage changes, subimage uploads or framebuffer creations. The atlas was uploaded once at startup. While paused at 30 FPS, 3.5002 seconds recorded zero swaps, draws and CPU ticks. Resizing the paused framebuffer to 630 × 410 allocated a 57 × 21 grid and submitted one frame. The final running frame, the resized frame and the first resumed frame all used scene time 3.7501273. Plain, atlas and static grid previews each recorded zero swaps and zero CPU ticks during separate two-second idle samples.

Hiding the SDL window stopped submissions after the transition; showing it restarted them. A minimize request on this Hyprland session left the SDL minimized flag clear and submissions continued. Suspension on a compositor that reports true minimization remains unverified. These samples cover a single GPU, font, output scale and workload.
