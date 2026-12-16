#!/usr/bin/env python3
"""Capture native wallpaper performance, with an optional, benchmark-only GL probe."""

import argparse
import collections
import contextlib
import json
import math
import os
from pathlib import Path
import re
import signal
import socket
import statistics
import subprocess
import time
import uuid
from dataclasses import asdict, dataclass


@dataclass(frozen=True)
class Case:
    name: str
    scene: str | None = "water"
    fps: int = 30
    font: int = 16
    outputs: int = 1
    fish: int | None = None
    impulses: bool = False
    input: str = "none"
    cursor_limit: int = 30
    paused: bool = False
    studio: bool = False
    withheld: str | None = None
    churn: bool = False
    no_outputs: bool = False


CASES = (
    Case("desktop-start", scene=None),
    Case("flow-15", scene="flow", fps=15), Case("flow-30", scene="flow"), Case("flow-60", scene="flow", fps=60),
    Case("flow-60-font8", scene="flow", fps=60, font=8), Case("flow-60-font12", scene="flow", fps=60, font=12),
    Case("water-30"), Case("water-30-impulses", impulses=True),
    Case("koi-30-8", scene="koi-pond", fish=8), Case("koi-30-24", scene="koi-pond", fish=24),
    Case("koi-30-8-impulses", scene="koi-pond", fish=8, impulses=True),
    Case("water-30-dual", outputs=2), Case("water-60-dual", fps=60, outputs=2),
    Case("water-30-studio", outputs=2, studio=True),
    Case("water-30-surface", outputs=2, input="surface"),
    Case("water-30-hypr15", outputs=2, input="hyprland", cursor_limit=15),
    Case("water-30-hypr30", outputs=2, input="hyprland"),
    Case("water-paused", outputs=2, input="hyprland", paused=True),
    Case("water-paused-single", paused=True),
    Case("water-60-withheld", fps=60, outputs=2, withheld="1"),
    Case("water-all-withheld", fps=60, outputs=2, withheld="all"),
    Case("desktop-end", scene=None),
    Case("water-churn", outputs=2, churn=True),
    Case("water-no-outputs", outputs=2, input="hyprland", no_outputs=True),
)
GPU_FIELDS = ("utilization.gpu", "memory.used", "clocks.current.graphics", "clocks.current.memory",
              "temperature.gpu", "power.draw")
GRAPHIC_MEMORY = re.compile(r"^\s*\d+\s+(\d+)\s+[CG+]+\s+(\d+)")


def run(*args):
    return subprocess.check_output(args, text=True, timeout=5).strip()


def hypr(command):
    return json.loads(run("hyprctl", "-j", command))


def gpu_query(*fields):
    row = run("nvidia-smi", "--id=0", "--query-gpu=" + ",".join(fields),
              "--format=csv,noheader,nounits").split(", ")
    return dict(zip(fields, row, strict=True))


def numbers(items):
    result = {}
    for key, value in items.items():
        try:
            result[key] = float(value)
        except ValueError:
            result[key] = None
    return result


def proportions(values):
    """Linear interpolation between adjacent ranks."""
    ordered = sorted(values)
    if not ordered:
        return None

    def rank(fraction):
        pos = (len(ordered) - 1) * fraction
        lo = int(pos)
        return ordered[lo] + (ordered[min(lo + 1, len(ordered) - 1)] - ordered[lo]) * (pos - lo)

    return {"n": len(ordered), "min": ordered[0], "mean": statistics.fmean(ordered),
            "p50": rank(.5), "p95": rank(.95), "p99": rank(.99), "max": ordered[-1]}


def cpu_ticks(pid):
    fields = Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()
    return int(fields[11]) + int(fields[12])


def memory(pid):
    path = Path(f"/proc/{pid}")
    fields = {"Rss", "Pss", "Private_Clean", "Private_Dirty", "Shared_Clean", "Shared_Dirty"}
    result = collections.defaultdict(collections.Counter)
    group = "anonymous"
    try:
        for line in (path / "smaps").read_text().splitlines():
            key = line.partition(":")[0]
            if key in fields:
                result[group][key] += int(line.split()[1])
            elif re.match(r"^[\da-f]+-[\da-f]+ ", line):
                parts = line.split(maxsplit=5)
                name = parts[5] if len(parts) == 6 else ""
                if name.startswith("/dev/nvidia") or name.startswith("/dev/dri/"):
                    group = "gpu_device_maps"
                elif re.search(r"/(lib[^/]*(nvidia|EGL|GLES|GLdispatch)[^/]*|nvidia/[^/]+)", name, re.I):
                    group = "graphics_libraries"
                elif name.startswith(("/memfd:", "/dev/shm/", "/SYSV")):
                    group = "shmem_mappings"
                elif name.endswith("/ascii-engine"):
                    group = "engine_executable"
                elif ".so" in name and name.startswith("/"):
                    group = "other_libraries"
                elif name.startswith("/"):
                    group = "other_file_mappings"
                else:
                    group = "anonymous"
    except OSError:
        return {"rss_kib": int((path / "status").read_text().split("VmRSS:")[1].split()[0])}
    totals = sum(result.values(), collections.Counter())
    return {"rss_kib": totals["Rss"], "pss_kib": totals["Pss"],
            "private_kib": totals["Private_Clean"] + totals["Private_Dirty"],
            "shared_rss_kib": totals["Shared_Clean"] + totals["Shared_Dirty"], "smaps_kib": dict(result)}


def gpu_process_memory(pids):
    """Read NVIDIA's process view for graphics as well as compute clients."""
    try:
        lines = run("nvidia-smi", "pmon", "-i", "0", "-s", "m", "-c", "1").splitlines()
        samples = {int(pid): int(mib) for line in lines if (match := GRAPHIC_MEMORY.match(line))
                   for pid, mib in (match.groups(),)}
        return {label: samples.get(pid) for label, pid in pids.items()}
    except (OSError, subprocess.SubprocessError):
        return {label: None for label in pids}


def wait_for(predicate, deadline=8):
    end = time.monotonic() + deadline
    while time.monotonic() < end:
        result = predicate()
        if result:
            return result
        time.sleep(.05)
    raise RuntimeError("Timed out waiting for a benchmark process")


def stop(process, graceful=True):
    if process.poll() is None:
        process.send_signal(signal.SIGTERM)
    try:
        code = process.wait(timeout=8)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
        raise
    if graceful and code:
        raise RuntimeError(f"Process {process.args[0]} exited with {code}")


def ipc(path, command, args=None):
    request = {"version": 1, "id": "bench", "command": command, "args": args or {}}
    with socket.socket(socket.AF_UNIX) as conn:
        conn.settimeout(4)
        conn.connect(str(path))
        conn.sendall(json.dumps(request).encode() + b"\n")
        with conn.makefile("rb") as reply:
            result = json.loads(reply.readline(262145))
    if not result["ok"]:
        raise RuntimeError(result["error"])
    return result["result"]


def ping(path):
    samples = []
    for _ in range(30):
        start = time.monotonic_ns()
        if ipc(path, "ping") != "pong":
            raise RuntimeError("Unexpected IPC ping reply")
        samples.append((time.monotonic_ns() - start) / 1e6)
    return proportions(samples)


def analyze(path, left, right, labels, fps):
    frames = collections.defaultdict(list)
    gpu = collections.defaultdict(list)
    passes = collections.defaultdict(lambda: collections.defaultdict(list))
    callback = collections.defaultdict(list)
    bindings = collections.defaultdict(list)
    counters = collections.Counter()
    initialization = collections.Counter()
    for line in path.read_text().splitlines():
        kind, stamp, *values = line.split()
        stamp = int(stamp)
        if stamp < left:
            initialization[kind] += 1
            continue
        if stamp >= right:
            continue
        if values:
            index = int(values[0])
        if kind == "frame":
            start, cpu, swap = map(int, values[1:])
            frames[index].append((stamp, start, cpu, swap))
        elif kind == "gpu":
            gpu[index].append((stamp, int(values[1]) / 1e6))
        elif kind in ("gpu_scene", "gpu_glyph"):
            passes[index][kind].append(int(values[1]) / 1e6)
        elif kind == "callback":
            callback[index].append(stamp)
        elif kind == "bind":
            bindings[index].append(int(values[1]) / 1e6)
        else:
            counters[kind] += 1
    surfaces = {}
    for sid, name in enumerate(labels, 1):
        submitted = frames[sid]
        stamps = [frame[0] for frame in submitted]
        intervals = [(b - a) / 1e6 for a, b in zip(stamps, stamps[1:])]
        waiting = [(current[1] - previous[0]) / 1e6 for previous, current in zip(submitted, submitted[1:])]
        callbacks = callback[sid]
        outstanding = [None] * len(stamps)
        i = 0
        for j, stamp in enumerate(stamps):
            while i < len(callbacks) and callbacks[i] < stamp:
                i += 1
            if i < len(callbacks) and (j + 1 == len(stamps) or callbacks[i] <= stamps[j + 1]):
                outstanding[j] = (callbacks[i] - stamp) / 1e6
                i += 1
        outliers = []
        for i, interval in enumerate(intervals):
            if interval > 1.5 * 1000 / fps:
                end, start, _, swap = submitted[i + 1]
                outliers.append({"interval_ms": interval, "pre_draw_gap_ms": waiting[i],
                                 "draw_to_swap_ms": (end - start) / 1e6, "swap_ms": swap / 1e6,
                                 "previous_callback_ms": outstanding[i]})
        outliers.sort(key=lambda frame: frame["interval_ms"], reverse=True)
        surfaces[name] = {"submissions": len(submitted), "submissions_hz": len(submitted) * 1e9 / (right - left),
                          "interval_ms": proportions(intervals), "pre_draw_gap_ms": proportions(waiting),
                          "draw_to_swap_ms": proportions([(end - start) / 1e6 for end, start, _, _ in submitted]),
                          "thread_cpu_ms": proportions([cpu / 1e6 for _, _, cpu, _ in submitted]),
                          "swap_ms": proportions([swap / 1e6 for _, _, _, swap in submitted]),
                          "gpu_ms": proportions(ms for _, ms in gpu[sid]), "egl_bind_ms": proportions(bindings[sid]),
                          "gpu_first_7s_ms": proportions(ms for stamp, ms in gpu[sid] if stamp < left + 7_000_000_000),
                          "gpu_last_7s_ms": proportions(ms for stamp, ms in gpu[sid] if stamp >= right - 7_000_000_000),
                          "gpu_draw_pass_ms": {name: proportions(values) for name, values in passes[sid].items()},
                          "frame_callback_ms": proportions(x for x in outstanding if x is not None), "long_interval_count": len(outliers),
                          "longest_intervals": outliers[:4]}
    return {"surfaces": surfaces, "before_window": dict(initialization),
            "cursor_hz": counters.pop("cursor", 0) * 1e9 / (right - left),
            "steady_counters": {key: counters[key] for key in
                                ("texture_alloc", "texture_upload", "uniform_lookup", "shader_link", "withheld",
                                 "impulse_frame", "gpu_disjoint", "gpu_late")}}


def sample_window(seconds, pids):
    tick_rate = os.sysconf("SC_CLK_TCK")
    start_ticks = {label: cpu_ticks(pid) for label, pid in pids.items()}
    gpu = []
    left = time.monotonic_ns()
    end = left + int(seconds * 1e9)
    for index in range(0, int(seconds * 1e9), 2_000_000_000):
        time.sleep(max(0, (left + index - time.monotonic_ns()) / 1e9))
        reading = numbers(gpu_query(*GPU_FIELDS))
        if time.monotonic_ns() < end:
            gpu.append(reading)
    time.sleep(max(0, (end - time.monotonic_ns()) / 1e9))
    right = time.monotonic_ns()
    cpu = {label: (cpu_ticks(pid) - start_ticks[label]) / tick_rate / (right - left) * 1e11
           for label, pid in pids.items()}
    gpu_summary = {field: proportions([r[field] for r in gpu if r[field] is not None]) for field in GPU_FIELDS}
    return left, right, cpu, gpu_summary


def start_case(args, case, context):
    instance = "ascii-bench-" + uuid.uuid4().hex[:10]
    endpoint = Path(os.environ["XDG_RUNTIME_DIR"]) / "ascii-engine" / (instance + ".sock")
    trace = (args.out / f"{case.name}.trace").resolve()
    log = args.out / f"{case.name}.log"
    environ = {**os.environ, "ASCII_BENCH_TRACE": str(trace), "LD_PRELOAD": str(args.probe.resolve())}
    if case.impulses:
        environ["ASCII_BENCH_IMPULSES"] = "1"
    if args.split_gpu:
        environ["ASCII_BENCH_SPLIT_GPU"] = "1"
    if case.cursor_limit == 15:
        environ["ASCII_BENCH_CURSOR_15"] = "1"
    if case.withheld:
        environ["ASCII_BENCH_WITHHOLD"] = case.withheld
    remove = (args.out / f"{case.name}.remove").resolve()
    if case.no_outputs:
        remove.unlink(missing_ok=True)
        environ["ASCII_BENCH_REMOVE_OUTPUTS"] = str(remove)
    command = [args.engine, "--wallpaper", "--font", args.font, "--font-size", str(case.font),
               "--scene", case.scene, "--fps", str(case.fps), "--wallpaper-input", case.input,
               "--ipc", instance]
    for output in args.outputs[:case.outputs]:
        command.extend(["--output", output])
    process = subprocess.Popen(command, env=environ, stdout=context.enter_context(log.open("w")),
                               stderr=subprocess.STDOUT)
    context.callback(stop, process)
    wait_for(lambda: endpoint.exists() or process.poll() is not None)
    if process.poll() is not None:
        raise RuntimeError(f"Wallpaper failed, see {log}")
    wait_for(lambda: all(item["rendering"] for item in ipc(endpoint, "get-state")["outputs"]))
    return process, endpoint, instance, trace, log, remove


def benchmark(args, case, compositor):
    pids = {"hyprland": compositor}
    state = trace = endpoint = before = latency = engine = None
    churn_memory = []
    with contextlib.ExitStack() as context:
        if case.scene:
            engine, endpoint, instance, trace, log, remove = start_case(args, case, context)
            pids["engine"] = engine.pid
            if case.fish:
                ipc(endpoint, "set-parameter", {"id": "fish_count", "value": case.fish})
            if case.paused:
                ipc(endpoint, "pause")
            if case.studio:
                output = context.enter_context((args.out / "studio.log").open("w"))
                studio = subprocess.Popen([args.studio, "--instance", instance], stdout=output,
                                          stderr=subprocess.STDOUT,
                                          env={**os.environ, "QT_QPA_PLATFORM": "wayland"})
                context.callback(stop, studio, False)
                wait_for(lambda: any(w["pid"] == studio.pid for w in hypr("clients")))
                pids["studio"] = studio.pid
            state = ipc(endpoint, "get-state")
        time.sleep(args.warmup)
        if engine:
            before = memory(engine.pid)
        if case.churn:
            for _ in range(2):
                for _ in range(12):
                    ipc(endpoint, "set-scene", {"id": "koi-pond"})
                    ipc(endpoint, "set-font-size", {"value": 8})
                    ipc(endpoint, "reload")
                    ipc(endpoint, "set-font-size", {"value": case.font})
                    ipc(endpoint, "set-scene", {"id": case.scene})
                time.sleep(args.warmup)
                churn_memory.append(memory(engine.pid))
        if case.no_outputs:
            remove.touch()
            wait_for(lambda: not any(o["connected"] for o in ipc(endpoint, "get-state")["outputs"]))
            state = ipc(endpoint, "get-state")
            time.sleep(args.warmup)
        windows_before = desktop_shape()
        left, right, cpu, gpu = sample_window(args.seconds, pids)
        windows_after = desktop_shape()
        after = {label: memory(pid) for label, pid in pids.items()}
        gpu_mem = gpu_process_memory(pids)
        if engine:
            latency = ping(endpoint)
    record = {"settings": asdict(case), "seconds": (right - left) / 1e9, "cpu_percent_one_core": cpu,
              "memory_after": after, "engine_memory_before": before,
              "gpu_process_memory_mib": gpu_mem, "gpu_total": gpu, "ipc_ms": latency,
              "active_workspace_windows_before": windows_before, "active_workspace_windows_after": windows_after}
    if churn_memory:
        record["churn_memory"] = churn_memory
    if engine:
        if endpoint.exists():
            raise RuntimeError("Engine left the benchmark IPC socket behind")
        labels = list(dict.fromkeys(re.findall(r"^Wallpaper ([^:]+):", log.read_text(), flags=re.M)))
        if len(labels) != case.outputs:
            raise RuntimeError(f"Unexpected output list in {log}")
        record["state"] = {key: state.get(key) for key in ("backend", "outputs", "wallpaperInput", "font", "paused")}
        # Strip local paths from published reports.
        record["state"]["font"].pop("path", None)
        record.update(analyze(trace, left, right, labels, case.fps))
    return record


def pointer_pair(args, compositor):
    # Leave hover off and alternate movement tracking on the same process/surfaces.
    case = Case("pointer-pair", outputs=2, input="hyprland")
    windows = []
    with contextlib.ExitStack() as context:
        engine, endpoint, _, trace, log, _ = start_case(args, case, context)
        pids = {"hyprland": compositor, "engine": engine.pid}
        ipc(endpoint, "set-interaction", {"name": "hover", "value": False})
        for index, enabled in enumerate((False, True, True, False), 1):
            ipc(endpoint, "set-interaction", {"name": "move", "value": enabled})
            time.sleep(args.warmup)
            before = desktop_shape()
            left, right, cpu, gpu = sample_window(args.seconds, pids)
            after = desktop_shape()
            name = f"pointer-pair-{index}-{'on' if enabled else 'off'}"
            record = {"settings": {**asdict(case), "movement": enabled}, "seconds": (right - left) / 1e9,
                      "cpu_percent_one_core": cpu, "gpu_total": gpu, "ipc_ms": ping(endpoint),
                      "active_workspace_windows_before": before, "active_workspace_windows_after": after}
            windows.append((name, left, right, record))
            print(name, cpu, flush=True)
    labels = list(dict.fromkeys(re.findall(r"^Wallpaper ([^:]+):", log.read_text(), flags=re.M)))
    for name, left, right, record in windows:
        record.update(analyze(trace, left, right, labels, case.fps))
        yield name, record


def desktop_shape():
    monitors = hypr("monitors")
    windows = hypr("clients")
    return {
        monitor["name"]: sum(
            window["monitor"] == monitor["id"] and window["mapped"] and not window.get("hidden", False)
            and window["workspace"]["id"] == monitor["activeWorkspace"]["id"]
            for window in windows
        )
        for monitor in monitors
    }


def environment(args):
    monitors = hypr("monitors")
    fields = ("name", "width", "height", "x", "y", "refreshRate", "scale", "transform", "vrr", "dpmsStatus")
    layers = {name: [item["namespace"] for item in layer["levels"]["0"]]
              for name, layer in hypr("layers").items()}
    options = {}
    for option in ("decoration:blur:enabled", "decoration:blur:size", "decoration:blur:passes",
                   "decoration:blur:new_optimizations", "misc:vfr", "render:direct_scanout"):
        try:
            data = json.loads(run("hyprctl", "-j", "getoption", option))
            for key in ("bool", "int"):
                if key in data:
                    options[option] = data[key]
                    break
        except (json.JSONDecodeError, subprocess.SubprocessError):
            continue
    return {"hardware": gpu_query("name", "driver_version"), "kernel": os.uname().release,
            "hyprland": run("hyprctl", "version").splitlines()[0],
            "engine_version": run(args.engine, "--version"),
            "git_head": run("git", "rev-parse", "HEAD"),
            "font": Path(args.font).name, "warmup_seconds": args.warmup, "split_gpu": args.split_gpu,
            "monitors": [{key: monitor.get(key) for key in fields} for monitor in monitors],
            "background_layers": layers, "compositor_options": options}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, default=Path("build/release/ascii-engine"))
    parser.add_argument("--studio", type=Path, default=Path("build/release/ascii-studio"))
    parser.add_argument("--probe", type=Path, default=Path("build/task012/probe.so"))
    parser.add_argument("--font", required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--outputs", nargs=2, required=True, metavar=("PRIMARY", "SECONDARY"))
    parser.add_argument("--seconds", type=float, default=22)
    parser.add_argument("--warmup", type=float, default=4)
    parser.add_argument("--split-gpu", action="store_true", help="Time the scene and glyph draws separately")
    parser.add_argument("--pointer-pair", action="store_true", help="Alternate cursor polling off/on/on/off at 30 FPS")
    parser.add_argument("--case", action="append", choices=[case.name for case in CASES],
                        help="Choose one or more rows. Default runs the full suite.")
    args = parser.parse_args()
    if (not math.isfinite(args.seconds) or not math.isfinite(args.warmup) or args.seconds < 2 or
            args.warmup < 0 or len(set(args.outputs)) != 2):
        parser.error("Use two distinct outputs, at least two sample seconds, and a nonnegative warm-up")
    if args.pointer_pair and args.case:
        parser.error("--pointer-pair runs its own comparison")
    if args.case and len(set(args.case)) != len(args.case):
        parser.error("Place repeats in separate output directories")
    args.out.mkdir(parents=True, exist_ok=True)
    if not args.probe.is_file() or not args.engine.is_file():
        parser.error("Build the Release executable and measurement probe first")
    if any(item["namespace"] == "ascii-engine" for layer in hypr("layers").values()
           for item in layer["levels"]["0"]):
        parser.error("Stop any other ascii-engine wallpaper before measuring")
    signature = os.environ["HYPRLAND_INSTANCE_SIGNATURE"]
    compositor = next(i["pid"] for i in hypr("instances") if i["instance"] == signature)
    cases = [next(case for case in CASES if case.name == name) for name in args.case] if args.case else CASES
    report = {"schema": 1, "environment": environment(args), "case_order": [], "results": {}}
    destination = args.out / "results.json"
    records = pointer_pair(args, compositor) if args.pointer_pair else (
        (case.name, benchmark(args, case, compositor)) for case in cases
    )
    for name, result in records:
        report["case_order"].append(name)
        report["results"][name] = result
        temporary = destination.with_suffix(".tmp")
        temporary.write_text(json.dumps(report, indent=2, sort_keys=True) + '\n')
        temporary.replace(destination)
        print(name, result["cpu_percent_one_core"],
              {key: round(row["submissions_hz"], 2) for key, row in result.get("surfaces", {}).items()},
              flush=True)


if __name__ == "__main__":
    main()
