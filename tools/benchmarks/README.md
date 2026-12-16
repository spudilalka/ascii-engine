# Wallpaper performance benchmarks

Run from the repository root in the Wayland session being measured. Use the same
Release build, outputs, font, refresh rates, existing wallpaper layers and
desktop workload for comparisons. The tool rejects a session with a preexisting
`ascii-engine` wallpaper. It owns and stops only the processes it launches.

```sh
cmake --preset release -DASCII_ENGINE_BUILD_STUDIO=ON
cmake --build --preset release -j6
mkdir -p build/task012
c++ -std=c++23 -O2 -Wall -Wextra -shared -fPIC tools/benchmarks/probe.cpp \
  -o build/task012/probe.so -ldl -pthread
python3 tools/benchmarks/run.py \
  --font /usr/share/fonts/liberation/LiberationMono-Regular.ttf \
  --outputs DP-1 HDMI-A-1 --out build/task012/core --seconds 22 --warmup 5
python3 -B -m unittest discover -s tools/benchmarks
```

Use repeated `--case NAME` options to select rows. List the names with
`--help`. Keep repeats in separate result directories. The first listed
connector is used for one-output cases. The Studio case requires the optional
Qt build. The desktop cases sample the session between engine launches.
The driver fields assume one NVIDIA GPU at index 0. Use `--pointer-pair` for a same-process off/on/on/off comparison of compositor polling at 30 FPS.

Each result directory contains `results.json`, one text trace per animated
case and engine diagnostics. Machine-readable process memory totals are in KiB.
GPU framebuffer memory from NVIDIA's process monitor is in MiB. A null GPU
timer or process memory value means a sample was unavailable. The routine
does not change compositor, graphics driver or power settings.

## Measurement boundaries

- Process CPU uses Linux process ticks and one logical CPU as 100%. The
  runtime snapshots memory from `/proc/PID/smaps`. PSS apportions shared
  pages, while private memory totals private clean and dirty pages. Named
  driver mappings can be separated from executable and other library maps.
  Anonymous driver allocations may be mixed with the application's heap.
- Successful `eglSwapBuffers` calls supply submission rates and inter-submit
  intervals. The probe records elapsed time and render-thread CPU time from
  the first program bind to swap return. EGL surface binding, swap time and
  frame callback arrival are reported separately. These measurements say
  when the engine submits buffers. Physical presentation is unmeasured.
- The GPU query covers the two draw passes. The probe checks an older timer
  query for availability and skips pending or disjoint results. CPU and GPU
  data come from the same workload, but only GPU-counter statistics already
  available in the trace enter the sample. No global GPU synchronization is
  inserted. The optional `--split-gpu` pass uses separate queries around the procedural and glyph draws. GPU utilization, clocks, temperature, total video memory and
  board power come from `nvidia-smi` samples every two seconds and include
  compositor and other desktop work.
- IPC latency uses 30 short connect/query/reply cycles without a client
  process launch. These run after the stable resource window. Texture
  counters distinguish storage allocation from transfers with a payload.
  Uniform-location lookups and shader links are also recorded.
- The impulse rows use a fixed set of sixteen waves at the shader uniform
  boundary. They measure procedural shading with dense active waves. Motion
  events, ripple generation and their CPU overhead are outside that replay.
  The 15 Hz cursor row rate-limits connections in the benchmark shim, using
  the production worker and compositor endpoint. The delayed-callback and
  absent-output rows suppress a callback or remove outputs only inside the
  instrumented test client.
- The shared library is preloaded only into the measured engine. Timing
  calls, query calls and buffered trace writes add overhead in these runs.
  A regular Release executable needs no instrumentation.

## Existing translucent windows and games

For an overlay comparison, use `--case water-30 --case water-paused-single`
twice, with a different result directory for each pair. Use the same output
and layout except for the test window. Begin with an exposed area, then place
a Kitty window using its existing profile over most of that output. Keep the
terminal content static and record window coverage. The paused row holds
the overlay constant. This comparison measures the combined cost of the
terminal, blending, possible blur and compositor damage. A callback trace
does not establish complete occlusion.

For gaming, use a repeatable in-game benchmark or fixed route. Select the same
resolution, graphics preset, frame cap and display for all runs. Let shader
compilation and temperatures settle, and use at least three equal-length
runs for each of the four conditions below. Start each sequence from the
same save or benchmark checkpoint. Record average FPS and p95/p99 frametime
from the game's benchmark or a frame-time recorder already installed.
Record whole-GPU utilization and power alongside each run.

```sh
# In a separate terminal, use a new CSV file for each condition.
nvidia-smi --query-gpu=utilization.gpu,power.draw,clocks.current.graphics,temperature.gpu \
  --format=csv --loop-ms=1000 > game-gpu.csv

# Run condition 1 first with the ASCII wallpaper process stopped.
# Start the wallpaper for condition 2.
font=/usr/share/fonts/liberation/LiberationMono-Regular.ttf
./build/release/ascii-engine --wallpaper --output all --scene water \
  --font "$font" --fps 30 --ipc game-bench

# Use another terminal for conditions 3 and 4.
./build/release/ascii-engine --ctl --instance game-bench set-fps 60
./build/release/ascii-engine --ctl --instance game-bench pause
# Stop the test wallpaper with Ctrl+C in its terminal.
```

Keep the other background layers and the game's focus state consistent.
Compare the paired differences and repeat any outliers. Game FPS counts
and wallpaper submissions describe different workloads.
