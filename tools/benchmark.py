#!/usr/bin/env python3
"""Uncapped all-wallpaper benchmark for lwpe-ng.

Runs the engine on a 2560x1600 @ 2000 Hz Hyprland headless output (no 165 Hz
panel cap) for every installed Workshop wallpaper, on one or both GPUs, and
writes results.csv + max/mean/1% low FPS metrics. The DMS wallpaper plugin is
disabled during the run and restored afterwards.

Usage:
  tools/benchmark.py OUTDIR [--warmup 3] [--duration 8] [--scenes id,...] \
      [--gpu amd-igpu|nvidia-dgpu] [--extra-flags '--effect-bounds']
"""
import argparse
import csv
import json
import math
import os
import re
import signal
import struct
import subprocess
import sys
import time
from pathlib import Path

import numpy as np

BUILD = Path("/home/asp/Projects/lwpe-ng/build/output")
ENGINE = str(BUILD / "linux-wallpaperengine")
HOOK = "/tmp/opencode/ts_hook.so"
BASE = Path("/home/asp/.local/share/Steam/steamapps/workshop/content/431960")
TS_SIZE = 4096 + 100000 * 8
HR = 2000

GPUS = {
    "amd-igpu": {"env": {"CUDA_VISIBLE_DEVICES": ""}, "expect_node": "renderD128"},
    "nvidia-dgpu": {
        "env": {"__NV_PRIME_RENDER_OFFLOAD": "1",
                "__EGL_VENDOR_LIBRARY_FILENAMES": "/usr/share/glvnd/egl_vendor.d/10_nvidia.json"},
        "expect_node": "renderD129",
    },
}
FIELDS = ["gpu", "scene", "godrays", "run", "load_s", "warmup_s", "measured_s", "frames",
          "max_fps", "avg_fps", "one_pct_low_fps", "min_fps", "p50_ms", "p95_ms", "p99_ms",
          "cpu_pct", "engine_gpu_ms", "gpu_util_pct", "decoder", "render_nodes", "log_warnings"]


def find_sig():
    for p in Path("/run/user/1000/hypr").iterdir():
        if (p / ".socket.sock").exists():
            return p.name
    raise RuntimeError("no live Hyprland socket")


SIG = find_sig()


def hctl(*args, timeout=10):
    env = os.environ.copy()
    env["HYPRLAND_INSTANCE_SIGNATURE"] = SIG
    r = subprocess.run(["hyprctl", *args], env=env, capture_output=True, text=True, timeout=timeout)
    return (r.stdout + r.stderr).strip()


def disable_plugin():
    r = subprocess.run(["dms", "ipc", "call", "plugins", "disable", "dux-lwpe-ng"], capture_output=True, text=True)
    # make sure no stale engine processes survive the plugin being disabled
    subprocess.run(["pkill", "-f", "build/output/linux-wallpaperengine"], capture_output=True)
    time.sleep(2)
    return r.returncode, (r.stdout + r.stderr).strip()


def enable_plugin():
    r = subprocess.run(["dms", "ipc", "call", "plugins", "enable", "dux-lwpe-ng"], capture_output=True, text=True)
    return r.returncode, (r.stdout + r.stderr).strip()


def engine_pids():
    out = subprocess.run(["pgrep", "-af", "linux-wallpaperengine"], capture_output=True, text=True).stdout
    pids = []
    for line in out.splitlines():
        parts = line.split(None, 1)
        if len(parts) < 2:
            continue
        pid, cmd = int(parts[0]), parts[1]
        if "pgrep" in cmd or "benchmark.py" in cmd:
            continue
        if "linux-wallpaperengine" in cmd and not cmd.startswith("/usr/bin/bash"):
            pids.append((pid, cmd))
    return pids


def read_header(path):
    with open(path, "rb") as f:
        return struct.unpack("<Q", f.read(8))[0]


def render_nodes(pid):
    nodes = set()
    try:
        for fd in os.listdir(f"/proc/{pid}/fd"):
            try:
                target = os.readlink(f"/proc/{pid}/fd/{fd}")
            except OSError:
                continue
            m = re.search(r"renderD\d+", target)
            if m:
                nodes.add(m.group(0))
    except OSError:
        pass
    return ",".join(sorted(nodes))


def cpu_ticks(pid):
    return int(Path(f"/proc/{pid}/stat").read_text().split()[13]) + int(Path(f"/proc/{pid}/stat").read_text().split()[14])


def amd_gfx_ns(pid):
    total = 0
    seen = set()
    try:
        fds = os.listdir(f"/proc/{pid}/fd")
    except OSError:
        return 0
    for fd in fds:
        try:
            target = os.readlink(f"/proc/{pid}/fd/{fd}")
        except OSError:
            continue
        if not target.startswith("/dev/dri/"):
            continue
        try:
            info = Path(f"/proc/{pid}/fdinfo/{fd}").read_text()
        except OSError:
            continue
        if "drm-driver:\tamdgpu" not in info:
            continue
        lines = info.splitlines()
        cid = next((l.split(":\t")[1] for l in lines if l.startswith("drm-client-id:")), "")
        key = (target, cid)
        if key in seen:
            continue
        seen.add(key)
        for line in lines:
            if line.startswith("drm-engine-gfx:"):
                total += int(line.split()[1])
    return total


def amd_gpu_busy():
    try:
        return int(Path("/sys/class/drm/card1/device/gpu_busy_percent").read_text())
    except Exception:
        return None


class NvmlSampler:
    def __init__(self):
        import ctypes
        self.ctypes = ctypes
        self.lib = ctypes.CDLL("libnvidia-ml.so.1")
        self.lib.nvmlInit_v2()
        self.lib.nvmlDeviceGetHandleByIndex_v2.argtypes = [ctypes.c_uint, ctypes.POINTER(ctypes.c_void_p)]
        self.h = ctypes.c_void_p()
        self.lib.nvmlDeviceGetHandleByIndex_v2(0, ctypes.byref(self.h))

        class Util(ctypes.Structure):
            _fields_ = [("gpu", ctypes.c_uint), ("memory", ctypes.c_uint)]

        self.Util = Util

    def sample(self):
        u = self.Util()
        if self.lib.nvmlDeviceGetUtilizationRates(self.h, self.ctypes.byref(u)) != 0:
            return None
        return float(u.gpu)

    def close(self):
        try:
            self.lib.nvmlShutdown()
        except Exception:
            pass


def create_headless():
    hctl("output", "create", "headless")
    time.sleep(0.8)
    mons = json.loads(hctl("monitors", "all", "-j"))
    names = [m["name"] for m in mons if m["name"].startswith("HEADLESS")]
    if not names:
        raise RuntimeError("headless output was not created")
    name = names[0]
    hctl("eval", f'hl.monitor({{ output = "{name}", mode = "2560x1600@{HR}", position = "1920x0", scale = 1 }})')
    time.sleep(0.6)
    m = [x for x in json.loads(hctl("monitors", "all", "-j")) if x["name"] == name][0]
    if (m["width"], m["height"]) != (2560, 1600) or abs(m["refreshRate"] - HR) > 1:
        raise RuntimeError(f"headless mode not applied: {m['width']}x{m['height']}@{m['refreshRate']}")
    return name


def remove_headless(name):
    try:
        hctl("output", "remove", name)
    except Exception:
        pass


def run_one(headless, gpu, scene, run_idx, warmup, duration, extra_flags):
    cfg = GPUS[gpu]
    others = engine_pids()
    if others:
        raise RuntimeError(f"other engine running: {others[:1]}")
    tsf = OUT / f"ts-{gpu}-{scene}.bin"
    with open(tsf, "wb") as f:
        f.truncate(TS_SIZE)
    env = os.environ.copy()
    env["HYPRLAND_INSTANCE_SIGNATURE"] = SIG
    env["LD_PRELOAD"] = HOOK
    env["LWPE_TS_FILE"] = str(tsf)
    for key in ("__NV_PRIME_RENDER_OFFLOAD", "__EGL_VENDOR_LIBRARY_FILENAMES", "CUDA_VISIBLE_DEVICES",
                "LIBVA_DRIVER_NAME", "__GLX_VENDOR_LIBRARY_NAME"):
        env.pop(key, None)
    env.update(cfg["env"])
    logpath = OUT / "logs" / f"{gpu}-{scene}.log"
    log = open(logpath, "w")
    cmd = [ENGINE, "--screen-root", headless, "--bg", str(BASE / scene), "--volume", "50",
           "--fps", "4000", "--scaling", "fill", "--layer", "background", "--disable-mouse",
           "--noautomute", "--no-fullscreen-pause", *extra_flags]
    t_start = time.monotonic()
    p = subprocess.Popen(cmd, cwd=BUILD, env=env, stdout=log, stderr=subprocess.STDOUT)
    row = {"gpu": gpu, "scene": scene, "run": run_idx, "godrays": "on" if "--disable-godrays" not in extra_flags else "off"}
    nv = None
    try:
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline:
            if p.poll() is not None:
                raise RuntimeError(f"engine exited rc={p.returncode}")
            if read_header(tsf) > 0:
                break
            time.sleep(0.02)
        else:
            raise RuntimeError("no first frame within 30s")
        row["load_s"] = round(time.monotonic() - t_start, 3)
        time.sleep(warmup)
        if p.poll() is not None:
            raise RuntimeError("engine exited during warmup")
        nodes = render_nodes(p.pid)
        row["render_nodes"] = nodes
        if cfg["expect_node"] not in nodes:
            raise RuntimeError(f"{gpu}: expected {cfg['expect_node']} in render nodes, got {nodes}")
        if gpu == "amd-igpu" and "renderD129" in nodes:
            raise RuntimeError(f"nvidia render node opened on amd run: {nodes}")
        nv = NvmlSampler() if gpu == "nvidia-dgpu" else None
        t0 = time.monotonic()
        c0 = read_header(tsf)
        ct0 = cpu_ticks(p.pid)
        g0 = amd_gfx_ns(p.pid) if gpu == "amd-igpu" else 0
        busy_samples = []
        while True:
            now = time.monotonic()
            if now - t0 >= duration:
                break
            if gpu == "amd-igpu":
                b = amd_gpu_busy()
            else:
                b = nv.sample() if nv else None
            if b is not None:
                busy_samples.append(b)
            time.sleep(min(0.2, max(0.01, t0 + duration - now)))
        t1 = time.monotonic()
        c1 = read_header(tsf)
        ct1 = cpu_ticks(p.pid)
        g1 = amd_gfx_ns(p.pid) if gpu == "amd-igpu" else 0
        if nv is not None:
            nv.close()
    finally:
        if p.poll() is None:
            p.terminate()
            try:
                p.wait(timeout=5)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait()
        log.close()
    with open(tsf, "rb") as f:
        f.read(8)
        ncap = min(c1, 100000)
        f.seek(4096)
        raw = f.read(8 * ncap)
    ts = np.frombuffer(raw, dtype=np.uint64)[c0:min(c1, 100000)].astype(np.float64) / 1e9
    if len(ts) < 10:
        raise RuntimeError(f"too few frames: {len(ts)}")
    iv = np.diff(ts) * 1000.0
    frames = len(ts)
    span = float(ts[-1] - ts[0])
    avg_fps = (frames - 1) / span
    k = max(1, int(math.floor(len(iv) * 0.01)))
    slowest = np.sort(iv)[-k:]
    one_pct_low = 1.0 / (slowest.mean() / 1000.0)
    p50, p95, p99 = np.percentile(iv, [50, 95, 99])
    j = 0
    max_1s = 0.0
    for i in range(len(ts)):
        while j + 1 < len(ts) and ts[j + 1] - ts[i] <= 1.0:
            j += 1
        cnt = j - i + 1
        if cnt >= 2 and ts[j] - ts[i] >= 0.5:
            f = (cnt - 1) / (ts[j] - ts[i])
            if f > max_1s:
                max_1s = f
    wall = t1 - t0
    clk = os.sysconf("SC_CLK_TCK")
    cpu_pct = ((ct1 - ct0) / clk) / wall * 100.0
    row.update({
        "warmup_s": warmup, "measured_s": round(wall, 3), "frames": frames,
        "max_fps": round(float(max_1s), 2),
        "avg_fps": round(float(avg_fps), 2),
        "one_pct_low_fps": round(float(one_pct_low), 2),
        "min_fps": round(float(1000.0 / iv.max()), 2),
        "p50_ms": round(float(p50), 2), "p95_ms": round(float(p95), 2), "p99_ms": round(float(p99), 2),
        "cpu_pct": round(cpu_pct, 1),
        "engine_gpu_ms": round((g1 - g0) / 1e6 / frames, 2) if gpu == "amd-igpu" and g1 >= g0 else "",
        "gpu_util_pct": round(float(np.mean(busy_samples)), 1) if busy_samples else "",
    })
    logtxt = logpath.read_text(errors="replace")
    decoders = re.findall(r"Using hardware decoding \((\w+)\)", logtxt)
    row["decoder"] = ",".join(sorted(set(decoders))) if decoders else "none"
    row["log_warnings"] = len(re.findall(r"Disabling filter scale", logtxt))
    tsf.unlink(missing_ok=True)
    time.sleep(0.2)
    return row


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("outdir")
    parser.add_argument("--warmup", type=float, default=3.0)
    parser.add_argument("--duration", type=float, default=8.0)
    parser.add_argument("--scenes", default="")
    parser.add_argument("--gpu", default="")
    parser.add_argument("--extra-flags", default="")
    args = parser.parse_args()
    global OUT, WARM, DUR
    OUT = Path(args.outdir)
    WARM = args.warmup
    DUR = args.duration
    (OUT / "logs").mkdir(parents=True, exist_ok=True)
    scenes = sorted(p.name for p in BASE.iterdir() if (p / "project.json").is_file())
    if args.scenes:
        scenes = [s for s in scenes if s in {x.strip() for x in args.scenes.split(",") if x.strip()}]
    titles = {s: json.loads((BASE / s / "project.json").read_text()).get("title", "") for s in scenes}
    json.dump({"scene_titles": titles, "warmup_s": WARM, "measured_s": DUR, "scenes": scenes},
              open(OUT / "meta.json", "w"), indent=2)
    csvpath = OUT / "results.csv"
    rows = []
    extra_flags = args.extra_flags.split() if args.extra_flags else []
    print(f"sig={SIG} scenes={len(scenes)} warm={WARM}s dur={DUR}s out={OUT}", flush=True)
    rc, msg = disable_plugin()
    print("plugin off:", rc, msg, flush=True)
    time.sleep(2)
    for _ in range(20):
        if not engine_pids():
            break
        time.sleep(0.25)
    if engine_pids():
        print("WARNING engines still running:", engine_pids(), flush=True)
        for pid, cmd in engine_pids():
            if "/opt/linux-wallpaperengine" in cmd:
                os.kill(pid, signal.SIGTERM)
        time.sleep(1)
    headless = None
    try:
        headless = create_headless()
        print("headless:", headless, flush=True)
        wanted = args.gpu
        for gpu in GPUS:
            if wanted and gpu != wanted:
                continue
            for i, sid in enumerate(scenes, 1):
                print(f"[{gpu} {i}/{len(scenes)}] {sid} ...", flush=True)
                row = run_one(headless, gpu, sid, 1, WARM, DUR, extra_flags)
                rows.append(row)
                with open(csvpath, "w", newline="\n") as f:
                    w = csv.DictWriter(f, fieldnames=FIELDS, lineterminator="\n")
                    w.writeheader()
                    w.writerows(rows)
                print(json.dumps(row, separators=(",", ":")), flush=True)
    finally:
        if headless:
            remove_headless(headless)
        rc, msg = enable_plugin()
        print("plugin on:", rc, msg, flush=True)
        time.sleep(2)
        with open(csvpath, "w", newline="\n") as f:
            w = csv.DictWriter(f, fieldnames=FIELDS, lineterminator="\n")
            w.writeheader()
            w.writerows(rows)
    print("done, rows:", len(rows), flush=True)


if __name__ == "__main__":
    main()
