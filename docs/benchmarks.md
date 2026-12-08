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
