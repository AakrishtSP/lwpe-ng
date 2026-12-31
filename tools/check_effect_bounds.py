#!/usr/bin/env python3
"""Render scenes with and without --effect-bounds at a fixed state and compare.

--effect-bounds only skips pixels a pass leaves alone, so the two frames have to
match. Differences of one level on a few pixels are the pass' own float rounding
(the plain run resamples every untouched pixel on every pass).

This version drives lwpe-ng's own binary on a Hyprland headless output
(2560x1600@2000 by default), disabling the DMS wallpaper plugin for the run and
restoring it afterwards. Rendering uses --playback-rate 0 to freeze scene time.

Usage:
  tools/check_effect_bounds.py SCENE [SCENE ...] [--binary B] [--size WxH]
      [--frames 10] [--max-diff 2] [--max-pixels 0.0005] [--out-dir DIR] [--keep]

SCENE may be a Workshop id (resolved under
~/.local/share/Steam/steamapps/workshop/content/431960) or a directory path.
Exit status 1 when a frame differs by more than --max-diff on more than
--max-pixels of the pixels, or when a render fails.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import numpy as np
from PIL import Image

BASE = Path.home() / ".local/share/Steam/steamapps/workshop/content/431960"
BUILD_DEFAULT = Path("/home/asp/Projects/lwpe-ng/build/output")
ENGINE_DEFAULT = str(BUILD_DEFAULT / "linux-wallpaperengine")
HR = 2000


def find_sig():
    for p in Path("/run/user/1000/hypr").iterdir():
        if (p / ".socket.sock").exists():
            return p.name
    raise RuntimeError("no live Hyprland socket")


def hctl(sig, *args, timeout=10):
    e = os.environ.copy()
    e["HYPRLAND_INSTANCE_SIGNATURE"] = sig
    r = subprocess.run(["hyprctl", *args], env=e, capture_output=True, text=True, timeout=timeout)
    return (r.stdout + r.stderr).strip()


def toggle_plugin():
    r = subprocess.run(["dms", "ipc", "call", "plugins", "toggle", "dux-lwpe-ng"],
                       capture_output=True, text=True)
    return r.returncode, (r.stdout + r.stderr).strip()


def engine_pids():
    out = subprocess.run(["pgrep", "-af", "linux-wallpaperengine"], capture_output=True, text=True).stdout
    pids = []
    for line in out.splitlines():
        parts = line.split(None, 1)
        if len(parts) < 2:
            continue
        try:
            pid = int(parts[0])
        except ValueError:
            continue
        cmd = parts[1]
        if "pgrep" in cmd or "check_effect_bounds" in cmd:
            continue
        if "linux-wallpaperengine" in cmd:
            pids.append((pid, cmd))
    return pids


def create_headless(sig, width, height):
    import json
    hctl(sig, "output", "create", "headless")
    time.sleep(0.8)
    mons = json.loads(hctl(sig, "monitors", "all", "-j"))
    names = [m["name"] for m in mons if m["name"].startswith("HEADLESS")]
    if not names:
        raise RuntimeError("headless output was not created")
    name = names[0]
    hctl(sig, "eval", 'hl.monitor({ output = "%s", mode = "%dx%d@%d", position = "0x0", scale = 1 })'
         % (name, width, height, HR))
    time.sleep(0.6)
    m = [x for x in json.loads(hctl(sig, "monitors", "all", "-j")) if x["name"] == name][0]
    if (m["width"], m["height"]) != (width, height):
        raise RuntimeError("headless mode not applied: %dx%d" % (m["width"], m["height"]))
    return name


def remove_headless(sig, name):
    try:
        hctl(sig, "output", "remove", name)
    except Exception:
        pass


def resolve_scene(item):
    p = Path(item).expanduser()
    if p.is_dir():
        if not (p / "project.json").is_file():
            raise RuntimeError("not a scene directory (no project.json): %s" % p)
        return p
    cand = BASE / item
    if cand.is_dir() and (cand / "project.json").is_file():
        return cand
    raise RuntimeError("scene not found: %s" % item)


def count_bounded_passes(log_text):
    n = 0
    for line in (log_text or "").splitlines():
        if "Effect bounds object=" in line and " rectangles" in line:
            n += 1
    return n


def run_render(binary, scene, delay, out, effect_bounds, env, headless, timeout, keep_log=False):
    out.parent.mkdir(parents=True, exist_ok=True)
    try:
        out.unlink()
    except FileNotFoundError:
        pass
    cmd = [binary, "--screen-root", headless, "--bg", str(scene),
           "--playback-rate", "0", "--fps", "30", "--scaling", "fill",
           "--layer", "background", "--disable-mouse", "--noautomute",
           "--no-fullscreen-pause", "--no-config", "--silent",
           "--volume", "50", "--screenshot", str(out),
           "--screenshot-delay", str(delay),
           "--render-debug", "pass-log"]
    if effect_bounds:
        cmd.append("--effect-bounds")
    log = out.with_suffix(".render.log")
    lf = open(log, "w")
    p = subprocess.Popen(cmd, env=env, stdout=lf, stderr=subprocess.STDOUT,
                         cwd=str(Path(binary).resolve().parent))
    try:
        p.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        p.kill()
        p.wait()
        lf.close()
        raise RuntimeError("render timed out after %ds: %s delay=%d" % (timeout, scene.name, delay))
    lf.close()
    if p.returncode != 0:
        tail = ""
        try:
            lines = log.read_text(errors="replace").splitlines()
            tail = "\n".join(lines[-20:])
        except Exception:
            pass
        if not keep_log:
            try:
                log.unlink()
            except Exception:
                pass
        raise RuntimeError("engine exited %d for %s delay=%d:\n%s"
                           % (p.returncode, scene.name, delay, tail))
    bounded_count = 0
    try:
        bounded_count = count_bounded_passes(log.read_text(errors="replace"))
    except Exception:
        bounded_count = 0
    if not keep_log:
        try:
            log.unlink()
        except Exception:
            pass
    if not out.is_file() or out.stat().st_size == 0:
        raise RuntimeError("no screenshot produced for %s delay=%d" % (scene.name, delay))
    return bounded_count


def load_img(path):
    return np.asarray(Image.open(path).convert("RGB")).astype(np.int32)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n", 1)[0])
    parser.add_argument("items", nargs="+", help="scene id or directory path")
    parser.add_argument("--binary", default=ENGINE_DEFAULT)
    parser.add_argument("--size", default="2560x1600", help="headless output size WxH")
    parser.add_argument("--frames", "--delay", "--screenshot-delay", dest="frames",
                        default="10", help="comma-separated screenshot delays (frames)")
    parser.add_argument("--max-diff", type=int, default=2)
    parser.add_argument("--max-pixels", type=float, default=0.0005)
    parser.add_argument("--out-dir", default=None)
    parser.add_argument("--keep", action="store_true")
    parser.add_argument("--timeout", type=int, default=30)
    args = parser.parse_args()

    w, h = (int(x) for x in args.size.lower().split("x"))

    scenes = [resolve_scene(x) for x in args.items]
    delays = [int(x) for x in args.frames.split(",") if x.strip()]
    if not delays:
        delays = [10]

    sig = find_sig()

    rc, msg = toggle_plugin()
    print("plugin off:", rc, msg, flush=True)
    time.sleep(2)

    for _ in range(20):
        if not engine_pids():
            break
        time.sleep(0.25)
    if engine_pids():
        print("WARNING engines still running:", engine_pids(), flush=True)

    if args.out_dir:
        out_dir = Path(args.out_dir).expanduser()
        created = False
    else:
        out_dir = Path(tempfile.mkdtemp(prefix="lwe-bounds-"))
        created = True
    out_dir.mkdir(parents=True, exist_ok=True)

    env = os.environ.copy()
    env["HYPRLAND_INSTANCE_SIGNATURE"] = sig
    for key in ("__NV_PRIME_RENDER_OFFLOAD", "__EGL_VENDOR_LIBRARY_FILENAMES",
                "CUDA_VISIBLE_DEVICES", "LIBVA_DRIVER_NAME", "__GLX_VENDOR_LIBRARY_NAME"):
        env.pop(key, None)
    env["CUDA_VISIBLE_DEVICES"] = ""
    env.setdefault("XDG_SESSION_TYPE", "wayland")

    headless = None
    failed = 0
    render_errors = 0
    try:
        headless = create_headless(sig, w, h)
        print("headless:", headless, flush=True)
        for scene in scenes:
            for delay in delays:
                name = scene.name
                plain_path = out_dir / ("%s_%d_plain.png" % (name, delay))
                bounded_path = out_dir / ("%s_%d_bounded.png" % (name, delay))
                tag = "%s delay=%d" % (name, delay)
                try:
                    run_render(args.binary, scene, delay, plain_path, False, env, headless, args.timeout, keep_log=args.keep)
                    img_plain = load_img(plain_path)
                    bounded_count = run_render(args.binary, scene, delay, bounded_path, True, env, headless, args.timeout, keep_log=args.keep)
                    img_bounded = load_img(bounded_path)
                except Exception as e:
                    print("ERROR", tag, str(e), flush=True)
                    render_errors += 1
                    failed += 1
                    continue
                if img_plain.shape != img_bounded.shape:
                    print("ERROR", tag, "shape mismatch", img_plain.shape, img_bounded.shape, flush=True)
                    render_errors += 1
                    failed += 1
                    continue
                d = np.abs(img_plain - img_bounded)
                per_pixel = d.max(axis=2) if d.ndim == 3 else d
                max_abs = int(per_pixel.max()) if per_pixel.size else 0
                mean_abs = float(d.mean()) if d.size else 0.0
                differing = float((per_pixel > 0).mean()) if per_pixel.size else 0.0
                over = float((per_pixel > args.max_diff).mean()) if per_pixel.size else 0.0
                ok = over <= args.max_pixels
                bounds_ok = bounded_count > 0
                if not ok or not bounds_ok:
                    failed += 1
                if not bounds_ok:
                    status = "FAIL (0 passes bounded)"
                elif not ok:
                    status = "FAIL"
                else:
                    status = "PASS"
                print("%-20s max %3d  mean %.4f  differing %.5f  above %d: %.5f  bounded=%d  %s"
                      % (tag, max_abs, mean_abs, differing, args.max_diff, over, bounded_count,
                         status), flush=True)
        print("renders in", out_dir, flush=True)
    finally:
        if headless:
            remove_headless(sig, headless)
        rc, msg = toggle_plugin()
        print("plugin on:", rc, msg, flush=True)
        time.sleep(2)
        if created and not args.keep:
            shutil.rmtree(out_dir, ignore_errors=True)

    if render_errors or failed:
        sys.exit(1)
    sys.exit(0)


if __name__ == "__main__":
    main()
