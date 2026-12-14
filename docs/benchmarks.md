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

## Full HD pointer effects (TASK-006)

Release, NVIDIA GTX 1660 SUPER, GLES 3.2 driver 615.78.08, SDL Wayland under Hyprland 0.56.2, swap interval 1. Fullscreen framebuffer 1920 × 1080; Liberation Mono Regular at 16 px; physical cell 11 × 19 px; grid 174 × 56 (9,744 bytes); atlas 208 × 126 (26,208 bytes). Speed and effect parameters used their defaults.

The test-only preload probe opened the preview fullscreen, waited for eight Full HD frames, then pushed synthetic SDL events addressed to its own process. The baseline selected the none preset and rendered original Flow. Hover used interactive Flow with a stationary cursor. Ripple-only runs used Water with hover and motion emission disabled. Combined used Water hover, eight ripples and eight shockwaves at distinct positions. The probe checked the active uniform record count, counted successful swap intervals and measured process CPU time between the first and last swaps inside the 0.65–2.65 s sampling window. CPU frame duration covers the scene framebuffer bind through swap return. GPU elapsed time spans both draws before swap, using EXT_disjoint_timer_query with 12 rotating queries, availability checks and disjoint detection. Query retrieval never waits. No test readbacks were made during these runs.

| Target FPS | Effect | Impulses | Swap intervals | Seconds | Submissions/s | Process CPU (% of one core) | CPU frame (ms) | GPU (ms) |
| ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 30 | none | 0 | 59 | 1.966 | 30.01 | 0.6 | 0.111 | 0.123 |
| 30 | hover | 0 | 59 | 1.967 | 30.0 | 0.65 | 0.124 | 0.123 |
| 30 | water | 1 | 59 | 1.967 | 30.0 | 0.65 | 0.124 | 0.123 |
| 30 | water | 4 | 59 | 1.966 | 30.0 | 0.66 | 0.123 | 0.124 |
| 30 | water | 8 | 59 | 1.966 | 30.02 | 0.65 | 0.121 | 0.124 |
| 30 | water | 16 | 59 | 1.967 | 30.0 | 0.62 | 0.116 | 0.126 |
| 30 | combined | 16 | 59 | 1.966 | 30.0 | 0.67 | 0.128 | 0.125 |
| 60 | none | 0 | 120 | 2.0 | 60.01 | 1.12 | 0.091 | 0.123 |
| 60 | hover | 0 | 118 | 1.965 | 60.04 | 1.07 | 0.088 | 0.123 |
| 60 | water | 1 | 120 | 2.0 | 60.01 | 1.15 | 0.096 | 0.123 |
| 60 | water | 4 | 119 | 1.983 | 60.02 | 1.15 | 0.093 | 0.124 |
| 60 | water | 8 | 119 | 1.983 | 60.01 | 1.11 | 0.518 | 0.124 |
| 60 | water | 16 | 119 | 1.983 | 60.02 | 1.15 | 0.089 | 0.124 |
| 60 | combined | 16 | 119 | 1.983 | 60.02 | 1.15 | 0.092 | 0.125 |

Each measured swap interval had two draw calls. Counters recorded zero texture allocations, subimage uploads and framebuffer creations throughout each sample. The GPU means ranged from 0.122 to 0.126 ms across the final and preliminary runs. Short samples include driver and instrumentation overhead. The 60 FPS, eight-ripple case recorded a longer mean CPU frame time than its neighbors while the GPU mean was 0.124 ms. A swap can block on presentation. These observations do not identify a shader bottleneck or measure monitor presentation timestamps.

In a separate 30 FPS run, pausing Water with four live ripples produced zero swaps for 2.6003 seconds, including one synthetic click during the pause. Process CPU time advanced by 0.350 ms (about 0.013% of one core). The first resumed frame kept all four impulses and base phase 0.50019741. Shader readback tests check the age-dependent field separately. A visual sample was captured in a separate run by reading only the preview framebuffer.

## External scenes (TASK-007)

Release on the same GTX 1660 SUPER, NVIDIA 615.78.08, Hyprland Wayland, 1920 × 1080, swap interval 1, Liberation Mono Regular 16 px, 11 × 19 px cells and 174 × 56 grid. The TASK-006 test-only preload probe was adapted for 20-second samples. Flow used hover and zero impulses. Water used hover plus sixteen synthetic impulses (eight ripple, eight shock), refreshed every 2.4 seconds. Counters verified the specified active count throughout each sample. CPU time uses the process clock; frame duration is elapsed host time from the first scene FBO bind through successful swap. Both draws were timed together using deferred EXT_disjoint_timer_query results. The intervals below count successful application submissions, not monitor presentations.

| Scene, target FPS | Swaps / seconds | Swaps/s | CPU % of one core | Host frame mean / p50 / p95 / p99 (ms) | GPU mean (ms) | Submission interval p50 / p95 / p99 (ms) |
| --- | ---: | ---: | ---: | --- | ---: | --- |
| Flow 30 | 600 / 19.999 | 30.002 | 0.795 | 0.108 / 0.101 / 0.165 / 0.208 | 0.586 | 33.256 / 34.201 / 34.328 |
| Flow 60 | 1203 / 20.049 | 60.003 | 1.211 | 0.094 / 0.081 / 0.143 / 0.228 | 0.603 | 16.302 / 17.302 / 17.336 |
| Water 30 | 600 / 20.000 | 30.000 | 0.597 | 0.099 / 0.084 / 0.170 / 0.212 | 0.869 | 33.299 / 34.153 / 34.303 |
| Water 60 | 1202 / 20.033 | 60.000 | 1.186 | 0.094 / 0.082 / 0.152 / 0.227 | 0.544 | 16.311 / 17.318 / 17.350 |

All four runs had two draws per swap and zero new texture allocations, subimage uploads or FBO creations during the sample. GPU means exceed the previous roughly two-second 0.123–0.125 ms hover/combined samples. Both targets were sustained. These runs do not isolate whether the GPU difference comes from the shader or from system conditions; GPU clocks, concurrent desktop workload and power were not controlled. A side-by-side comparison with both binaries under recorded clocks is warranted before claiming performance parity.

In a separate Water run, a pause lasting 2.6001 seconds produced zero swaps and used 1.41 ms of process CPU. A synthetic click during the pause left the four impulses and shader time unchanged on resume. In one preview process, activation from Flow to Water took 0.403 ms, two successful shader edits reloaded in 20.063 and 2.456 ms, and a newly discovered scene activated in 1.999 ms. These are individual host measurements including file reads, expansion, compilation/link and uniform setup. Driver cache state was uncontrolled. One intentional compiler error left the previously rendered uniform background intact, with identical pixel sums before and after the failed reload.

A cross-check with the original TASK-006 probe and its two-second window at 60 FPS measured 0.1228 ms on the GPU for interactive Flow (zero waves) and 0.1250 ms for combined Water (16 waves) on the final Release executable. Both match their short historical means within 0.001 ms. The longer-window discrepancy remains unexplained. A repeat of the live editing workflow after final program validation measured 0.414 ms for the Flow-to-Water switch, 0.165 and 0.174 ms for successful reloads, and 0.118 ms for switching to the newly added scene.

## Local control overhead (TASK-008)

Release on NVIDIA GeForce GTX 1660 SUPER, driver 615.78.08, Hyprland Wayland and GLES 3.2. The preview ran Flow with interaction disabled at 1920 × 1080, Liberation Mono Regular 16 px, and a 174 × 56 grid. The active and inactive IPC configurations used the same executable and had no connected clients. A test-only preload probe timed successful swaps, process CPU time, elapsed host frame time from the scene framebuffer bind through swap, and GPU elapsed time across both draws with nonblocking EXT_disjoint_timer_query. Each sample lasted approximately 20 seconds. GPU clocks and P-states were sampled with nvidia-smi at three points per run.

| Target | IPC | Swaps / second | CPU (% of one core) | Host frame p50 / p95 / p99 (ms) | GPU mean (ms) | Graphics clock samples (MHz) |
| ---: | --- | ---: | ---: | --- | ---: | --- |
| 30 | off | 29.9996 | 0.7097 | 0.1026 / 0.1877 / 0.2715 | 0.488 | 360, 600, 375 |
| 30 | on | 30.0003 | 0.6292 | 0.0908 / 0.1655 / 0.1909 | 0.6396 | 360, 360, 360 |
| 60 | off | 60.0022 | 1.1863 | 0.0816 / 0.1549 / 0.2045 | 0.5489 | 450, 360, 435 |
| 60 | on | 59.9977 | 1.2782 | 1.4726 / 1.8015 / 4.5498 | 0.602 | 1530, 540, 465 |
| 60 | on-repeat | 59.9997 | 1.2882 | 0.4432 / 0.7385 / 0.8618 | 0.7231 | 450, 480, 465 |
| 60 | off-repeat | 58.8519 | 1.333 | 0.1044 / 0.1679 / 0.2457 | 0.5106 | 450, 795, 360 |

Five samples averaged the selected submission rate. The 60 FPS repeat with IPC disabled included a single 406 ms gap between successful swaps and averaged 58.85 submissions/s. The probe counted two draws per swap, with zero new texture allocations, uploads or framebuffer creations during each sample. Frames measure application submissions. Swap timing and GPU clocks varied across runs, including P0 in one 60 FPS IPC sample. The reverse-order 60 FPS repeat reduced the host frame p95 observed with IPC enabled. The samples do not isolate IPC cost from driver and desktop variance.

A separate paused run recorded zero swaps in about 2.60 seconds in both configurations. Process CPU time increased by 0.442 ms with IPC disabled and 0.391 ms with IPC enabled. The pause probe delivered a synthetic click and resumed from the last phase.

The integration driver measured connect, request and response time on a running preview. The final 64 sequential state queries yielded p50 0.133 ms, p95 0.333 ms and max 9.551 ms. Four simultaneous clients completed 160 state queries with p50 0.336 ms, p95 8.648 ms and max 10.253 ms. There were no rejected or lost responses in either series. Another run measured p95 0.202 ms sequentially and 0.389 ms under the same burst, illustrating scheduling variance. These latency measurements include dispatch on the SDL thread and exclude CLI process startup. A separate socket test deliberately fills the command queue and verifies the busy response.

## Koi Pond stateful scene (TASK-009)

Release, NVIDIA GeForce GTX 1660 SUPER, driver 615.78.08, Wayland/Hyprland, GLES 3.2 with swap interval 1. Fullscreen framebuffer 1920 × 1080, Liberation Mono Regular 16 px, 11 × 19 px cells and a 174 × 56 grid. Each stable window lasted about six seconds. The count was set through a temporary manifest for each run. Flow/navigation and IPC were outside these samples. The combined workload injected one batch of 16 alternating left/right presses every 2.4 seconds and verified the active uniform count. Other runs used a calm field and no live wave uniforms.

The probe counted successful swaps and timed host elapsed duration from scene framebuffer bind to swap return. The GPU elapsed mean covers both draws via nonblocking EXT_disjoint_timer_query. A test-only linker wrapper measured render-thread CPU time in agent stepping and interpolation/packing, including clock overhead. Whole-process CPU usage is measured against one core. Two clock samples per run showed 1530 MHz (P0) and 360–480 MHz (P5/P8). The uncontrolled transition makes individual GPU means noisy.

| Target | Workload | Agents | Waves | Submissions/s | CPU % | Agent CPU ms/frame | Host frame p50 / p95 / p99 (ms) | GPU mean (ms) |
| ---: | --- | ---: | ---: | ---: | ---: | ---: | --- | ---: |
| 30 | water | 0 | 0 | 29.99913 | 0.61051 | 0.0 | 0.08607 / 0.15598 / 0.41191 | 0.32126 |
| 30 | koi-4 | 4 | 0 | 30.00014 | 0.64725 | 0.00239 | 0.08516 / 0.16606 / 0.35846 | 0.3375 |
| 30 | koi-8 | 8 | 0 | 30.0022 | 0.60102 | 0.00339 | 0.08633 / 0.17194 / 0.42206 | 0.33615 |
| 30 | koi-16 | 16 | 0 | 29.99659 | 0.68597 | 0.00596 | 0.1055 / 0.22046 / 0.8001 | 0.5203 |
| 30 | koi-24 | 24 | 0 | 29.99847 | 0.64003 | 0.00867 | 0.09793 / 0.16378 / 0.40733 | 0.35363 |
| 30 | koi-8-waves | 8 | 16 | 30.00277 | 0.6223 | 0.00384 | 0.09128 / 0.15568 / 0.42651 | 0.38904 |
| 60 | water | 0 | 0 | 60.00498 | 1.15705 | 0.0 | 0.07995 / 0.13525 / 0.20924 | 0.32536 |
| 60 | koi-4 | 4 | 0 | 59.99451 | 1.19135 | 0.00191 | 0.08454 / 0.1728 / 0.21235 | 0.33317 |
| 60 | koi-8 | 8 | 0 | 59.99863 | 1.35859 | 0.00272 | 0.08781 / 0.18348 / 0.267 | 0.27748 |
| 60 | koi-16 | 16 | 0 | 59.99852 | 1.16802 | 0.00398 | 2.42358 / 2.65806 / 2.77065 | 0.35231 |
| 60 | koi-24 | 24 | 0 | 59.99924 | 1.23844 | 0.00553 | 0.08743 / 0.14236 / 0.20075 | 0.33296 |
| 60 | koi-8-waves | 8 | 16 | 59.99978 | 1.28477 | 0.00267 | 2.61923 / 3.66716 / 3.88305 | 0.3536 |

The test observed two draws per submitted frame and no steady-state texture allocation, texture upload or FBO creation. Up to 768 bytes of pose and style uniforms are sent per active frame. The 60 FPS cases with 16 agents or with waves had higher host frame times while GPU means remained close to the baseline. The host interval includes driver calls and swap elapsed time, so it cannot identify the cause of those spikes. The six-second samples show available headroom for this workload and GPU, with no worst-case guarantee for other shaders or drivers.

On a separate Koi run the paused preview sent zero frames for 2.6003 s, used 0.439 ms of process CPU and resumed at the same recorded animation phase with four active impulses. A synthetic click during pause was discarded. GPU readback verifies frozen fish poses. The separate visual captures read only the application's framebuffer.

## ASCII Studio idle connection (TASK-010)

Release on NVIDIA GeForce GTX 1660 SUPER, native Wayland, Flow scene, target 30 FPS, 850 × 700 framebuffer and Liberation Mono Bold at 18 px. Four 5-second windows compare the same engine process with Studio closed and connected. A test-only preload library counted successful SDL swaps and IPC wake events. Process CPU time came from /proc with a 10 ms tick. Each Studio connection sent one initial state request before sampling.

| Engine | Studio | Successful swaps | IPC wakes | Engine CPU (% of one core) |
| --- | --- | ---: | ---: | ---: |
| Playing | Closed | 150 | 0 | 0.6 |
| Playing | Connected and idle | 150 | 0 | 0.6 |
| Paused | Closed | 0 | 0 | 0.0 |
| Paused | Connected and idle | 0 | 0 | 0.0 |

At this sampling resolution the connected idle Studio produced no engine wakeups and no measured CPU difference. The paused intervals recorded no additional CPU ticks. These are short idle measurements. Font rebuild latency and GPU execution time were outside this comparison.

## Native Wayland wallpaper (TASK-011A)

Release, Hyprland 0.57.2, GeForce GTX 1660 SUPER, NVIDIA 620.85.02, OpenGL ES 3.2. The test used one 1920 × 1080 logical and physical surface on HDMI-A-1 at scale 1, with Liberation Mono at 16 px. Existing omarchy-background layers remained active. Successful eglSwapBuffers calls were counted over 7-second samples. Process CPU is the percentage of one logical CPU measured from /proc process ticks. GPU time is the mean of available GL_EXT_disjoint_timer_query samples, covering the two draw passes up to presentation. The query excludes compositor work and swap time.

| Scene and cap | Submissions | Submissions/s | Process CPU | GPU mean |
| --- | ---: | ---: | ---: | ---: |
| Flow, 30 FPS | 210 | 30.00 | 0.57% | 0.233 ms |
| Flow, 60 FPS | 420 | 60.00 | 1.14% | 0.302 ms |
| Koi Pond, 30 FPS | 210 | 30.00 | 0.57% | 0.274 ms |
| Koi Pond, 60 FPS | 420 | 60.00 | 1.14% | 0.318 ms |

A 5-second paused Flow sample submitted no buffers and accumulated no measurable process CPU ticks. After resume it reached 60 submissions/s. A separate run suppressed the native frame callback after one submission. Over 4 seconds it accumulated no measurable process CPU ticks and submitted no further buffers while still accepting scene, FPS, pause, resume and state requests. These rates describe engine submissions. Visible presentation of either background layer depends on compositor stacking.

## Multi-output native wallpaper (TASK-011B)

Release, Hyprland 0.57.2, GeForce GTX 1660 SUPER, NVIDIA 620.85.02, OpenGL ES 3.2, Liberation Mono 16 px. Every output was 1920 × 1080 logical and physical at scale 1. The single-output runs used DP-1. The two-output columns list HDMI-A-1 first and DP-1 second. The existing omarchy-background layers and desktop session remained active.

Each row is a 20-second steady interval. Submission rate counts successful eglSwapBuffers calls. Nonblocking GL_EXT_disjoint_timer_query samples cover the engine's two draw passes per frame. Process CPU is the percentage of one logical CPU over the interval. RSS is the higher process-resident reading at the start or end of the interval. NVIDIA clock and power readings are whole-GPU means, including the compositor and other desktop work.

| Scene | Outputs | Cap | Submissions/s per output | GPU ms per output | Process CPU | RSS | GPU clock | GPU power |
| --- | ---: | ---: | --- | --- | ---: | ---: | ---: | ---: |
| Water | 1 | 30 | 30.00 | 0.359 | 0.55% | 93.6 MiB | 666 MHz | 25.0 W |
| Water | 2 | 30 | 30.00 / 30.00 | 0.286 / 0.285 | 1.05% | 93.8 MiB | 939 MHz | 30.8 W |
| Water | 1 | 60 | 59.95 | 0.318 | 1.00% | 94.0 MiB | 768 MHz | 27.3 W |
| Water | 2 | 60 | 60.00 / 59.95 | 0.210 / 0.209 | 1.80% | 94.5 MiB | 921 MHz | 33.3 W |
| Koi Pond | 1 | 30 | 30.00 | 0.356 | 0.55% | 93.8 MiB | 836 MHz | 25.7 W |
| Koi Pond | 2 | 30 | 30.00 / 30.00 | 0.284 / 0.282 | 1.10% | 94.1 MiB | 978 MHz | 31.0 W |
| Koi Pond | 1 | 60 | 60.00 | 0.318 | 1.05% | 94.2 MiB | 916 MHz | 30.0 W |
| Koi Pond | 2 | 60 | 60.05 / 60.00 | 0.222 / 0.223 | 1.80% | 94.7 MiB | 880 MHz | 30.8 W |

Observed swap latency across active runs was 0.040–0.099 ms at the 95th percentile, with a maximum of 1.606 ms. A swap still holds the shared render thread while it executes. The measurements characterize the local driver and compositor under these conditions. Totals characterize submissions, and physical presentation also depends on output refresh and compositor stacking. Clock and power differences affect the per-draw timings, so the comparison does not isolate shader cost at fixed clocks.

Five-second paused Water samples sent no buffers and added no measurable process CPU ticks on either configuration. Whole-GPU readings averaged 510 MHz and 23.2–23.5 W while paused. Ten CLI ping calls per configuration, including client launch, had medians of 1.71–2.01 ms and a worst sample of 2.62 ms during the benchmark.

In a separate integration run on the two Hyprland layers, a probe withheld the first surface's frame callback after its first submission. The other surface submitted 360 frames over six seconds at a 60 FPS cap. CLI ping had a 1.74 ms median, and scene changes completed with the callback still withheld. Synthetic registry removal and re-addition exercised two, one, zero, one and two drawables with the same socket in both explicit and all-outputs modes. A scene switch and font replacement made with zero drawables persisted when the surfaces returned. The physical monitor connections were unchanged.

A separate injected integer scale change moved one surface from 1920 × 1080 to 3840 × 2160 and back at the same logical size. The other surface kept its original dimensions. Both resumed at 30 submissions/s after the paused reconfiguration. No compositor settings changed in these tests.

## Wallpaper pointer sources (TASK-011C)

Release, Hyprland 0.57.2, NVIDIA 620.85.02 on a GeForce GTX 1660 SUPER. Water at Liberation Mono 16 px on DP-1 and HDMI-A-1, both 1920 × 1080 at scale 1. The desktop and existing background layers were running. Each active interval lasted 15 seconds with no deliberate motion. CPU readings are process ticks as a percentage of one logical CPU. Hyprland CPU includes compositor work for the rest of the session. GPU time comes from nonblocking time-elapsed queries around the two engine draw passes. Rates count buffer submissions.

| Input | Cap | Submissions/s per output | GPU ms per output | Engine CPU | Hyprland CPU | Cursor requests/s |
| --- | ---: | --- | --- | ---: | ---: | ---: |
| none | 30 | 30.00 / 29.87 | 0.192 / 0.192 | 1.00% | 8.33% | 0 |
| surface | 30 | 30.00 / 30.00 | 0.230 / 0.225 | 1.13% | 8.60% | 0 |
| hyprland | 30 | 30.00 / 30.00 | 0.145 / 0.133 | 1.47% | 6.53% | 29.33 |
| none | 60 | 59.87 / 59.80 | 0.170 / 0.169 | 2.27% | 9.47% | 0 |
| surface | 60 | 60.07 / 60.07 | 0.228 / 0.222 | 2.00% | 8.87% | 0 |
| hyprland | 60 | 60.07 / 60.00 | 0.178 / 0.177 | 2.27% | 7.73% | 29.40 |

The two-output columns list HDMI-A-1 and DP-1 in that order. Each five-second paused interval sent no buffers or cursor requests and accumulated no measurable engine CPU ticks. Hyprland continued processing the desktop. CLI ping medians including client launch were 1.69–1.88 ms, with a 2.42 ms maximum in this sweep. The variation in whole-compositor CPU across runs cannot isolate the incremental cost of one cursor request.

A same-process follow-up alternated movement tracking off/on/on/off in eight-second intervals at each cap, with hover disabled throughout. Mean active-minus-idle engine CPU changed by +0.12 percentage points at 30 FPS and −0.06 at 60 FPS. Hyprland changed by +2.06 and −0.44 percentage points respectively. The samples capture session variation and do not establish a repeatable compositor overhead at this precision. Requests were 29.25–29.37 Hz in the active intervals and zero with both movement and hover off. The largest IPC ping in the follow-up was 2.51 ms.
