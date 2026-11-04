#!/usr/bin/env python3
"""The page's WebGPU prewarm pack: from captures of a staged game to WebGPUPrewarm-<shader format>.json.

A capture is the OPFS file logs/webgpu-capture.json that the page writes with ?prewarm=capture (Build/Template/wasm-prewarm.js):
every shader module, bind group layout, pipeline layout and pipeline the engine created on the page's device, with canonical
descriptors and page times. Pull it with `webrun.py run ... --pull logs/webgpu-capture.json <dest>`.

The pack holds each object the engine created before it was ready (plus --after-ready seconds), once: the pipelines (those the
RHI cannot wait for first: compute pipelines, and render pipelines that write depth or stencil; then the others; each group in
the order the engine first asked for them), the modules and layouts they need, then every other module and layout made in that
window. Its header names the shader format, the stage's stamp (the page refuses a pack whose stamp differs from the stage it
runs on), the capture's canvas format, the in-flight cap and the per-frame module budget.

  python prewarm_pack.py pack <capture.json>... --stage <staged Wasm dir> --out <dir> [--after-ready S] [--in-flight N]
                              [--module-kb-per-frame KB] [--log <console log of the first capture's load>]
  python prewarm_pack.py stamp <staged Wasm dir> <mobile|desktop>
  python prewarm_pack.py selftest

Several captures of the same stage and tier merge by content (each object named by a hash of its kind and descriptor), so a
pack can hold the union of several loads. Stage the result by copying it to <Project>/Build/Wasm/PipelinePrewarm/ (UAT stages it
next to the pipeline lists, in the project's Content folder), or into a staged build's <Project>/Content/ and its wasm-cache.json.
"""
import argparse
import gzip
import hashlib
import json
import re
import sys
from pathlib import Path

FORMAT = {"desktop": "SF_WEBGPU_SM5", "mobile": "SF_WEBGPU_ES3_1"}
PLATFORM = {"desktop": "SP_WEBGPU_SM5", "mobile": "SP_WEBGPU_ES3_1"}
PIPELINE_KINDS = ("compute", "render")


def stamp_files(entries, tier):
    """The "url sha1" lines the stamp covers (wasm-prewarm.js stampFiles: keep the two in step)."""
    fmt, platform = FORMAT[tier], PLATFORM[tier]
    out = []
    for e in entries:
        url, sha1 = e.get("url"), e.get("sha1")
        if not isinstance(url, str) or not sha1:
            continue
        if (re.search(r"/Binaries/Wasm/[^/]+\.wasm$", url) or re.search(r"/Content/Paks/[^/]+\.utoc$", url)
                or (re.search(r"/ShaderArchive-[^/]+\.ushaderbytecode$", url) and f"-{fmt}-" in url)
                or url.endswith(f"GlobalShaderCache-{platform}.bin")):
            out.append(f"{url} {sha1}")
    return sorted(out)


def stamp_of(entries, tier):
    return hashlib.sha1("\n".join(stamp_files(entries, tier)).encode("utf-8")).hexdigest()


def read_listing(stage: Path):
    data = json.loads((stage / "wasm-cache.json").read_text(encoding="utf-8"))
    if not isinstance(data, list):
        raise SystemExit(f"{stage / 'wasm-cache.json'} is not a file list")
    return data


def refs(value, out):
    """Every {"$": id} reference inside a canonical descriptor, in order."""
    if isinstance(value, dict):
        if set(value) == {"$"}:
            out.append(value["$"])
            return out
        for v in value.values():
            refs(v, out)
    elif isinstance(value, list):
        for v in value:
            refs(v, out)
    return out


def urgent(call) -> bool:
    """A pipeline whose use the RHI cannot skip while it compiles: compute (a dispatch is never skipped), or render that writes
    depth or stencil (made synchronously at its draw)."""
    if call["kind"] == "compute":
        return True
    ds = call["desc"].get("depthStencil") or {}
    if ds.get("depthWriteEnabled"):
        return True
    for face in ("stencilFront", "stencilBack"):
        ops = ds.get(face) or {}
        if any(ops.get(k, "keep") != "keep" for k in ("failOp", "depthFailOp", "passOp")) and ds.get("stencilWriteMask", 0xFFFFFFFF) != 0:
            return True
    return False


def with_content_ids(capture):
    """The capture's calls with each object's id replaced by a hash of its kind and descriptor (the objects it references
    named by their own content ids): captures number objects in creation order, which differs between loads."""
    content = {}

    def rename(value):
        if isinstance(value, dict):
            if set(value) == {"$"}:
                return {"$": content.get(value["$"], value["$"])}
            return {k: rename(v) for k, v in value.items()}
        if isinstance(value, list):
            return [rename(v) for v in value]
        return value

    out = []
    for c in capture.get("calls") or []:
        c = dict(c)
        if "desc" in c and not c.get("dup"):
            desc = rename(c["desc"])
            key = c["kind"] + json.dumps(desc, sort_keys=True, separators=(",", ":"))
            content.setdefault(c["id"], c["kind"][0] + hashlib.sha1(key.encode("utf-8")).hexdigest()[:16])
            c["desc"] = desc
        c["id"] = content.get(c["id"], c["id"])
        out.append(c)
    return out


def build(captures, stamp, after_ready=8.0, in_flight=16, module_kb_per_frame=128):
    tiers = {c.get("tier") for c in captures}
    if len(tiers) != 1 or next(iter(tiers)) not in FORMAT:
        raise ValueError(f"the captures must be of one tier (mobile or desktop), not {sorted(map(str, tiers))}")
    tier = next(iter(tiers))
    canvas = {c.get("canvas_format") for c in captures}
    if len(canvas) != 1:
        raise ValueError(f"the captures were made with different canvas formats: {sorted(map(str, canvas))}")
    calls = []
    for n, one in enumerate(captures):
        ready = (one.get("marks") or {}).get("ready")
        limit = None if ready is None else ready + after_ready * 1000
        for c in (with_content_ids(one) if len(captures) > 1 else [dict(c) for c in one.get("calls") or []]):
            c["before"] = limit is None or c.get("t", 0) <= limit
            c["capture"] = n
            calls.append(c)
    before = [c for c in calls if c["before"]]
    first = {}
    for c in calls:
        if not c.get("dup") and "desc" in c and c["id"] not in first:
            first[c["id"]] = c
    first_t = {}
    for c in before:
        first_t[c["id"]] = min(first_t.get(c["id"], float("inf")), c.get("t", 0))
    used = sorted(first_t, key=lambda i: first_t[i])

    pipelines = []
    for urgent_group in (True, False):
        for i in used:
            c = first.get(i)
            if not c or c["kind"] not in PIPELINE_KINDS or c.get("error") or urgent(c) != urgent_group:
                continue
            pipelines.append({"id": i, "kind": c["kind"], "desc": c["desc"]})

    needed, stack = set(), [p["id"] for p in pipelines]
    while stack:
        c = first.get(stack.pop())
        if not c:
            continue
        for r in refs(c["desc"], []):
            if r not in needed:
                needed.add(r)
                stack.append(r)
    for i in used:
        c = first.get(i)
        if c and c["kind"] in ("module", "bgl", "layout"):
            needed.add(i)
    missing = sorted(i for i in needed if i not in first)
    order = {i: n for n, i in enumerate(used)}

    def of(kind):
        ids = [i for i in needed if i in first and first[i]["kind"] == kind]
        return [{"id": i, "desc": first[i]["desc"]} for i in sorted(ids, key=lambda i: order.get(i, len(order)))]

    pack = {
        "version": 1,
        "tier": tier,
        "format": FORMAT[tier],
        "stamp": stamp,
        "canvas_format": next(iter(canvas)),
        "in_flight": in_flight,
        "module_kb_per_frame": module_kb_per_frame,
        "captured": {"captures": len(captures), "at": [c.get("at") for c in captures], "ua": captures[0].get("ua"),
                     "after_ready_s": after_ready},
        "modules": of("module"),
        "bgls": of("bgl"),
        "layouts": of("layout"),
        "pipelines": pipelines,
    }
    counts_before = {}
    for c in before:
        if c["capture"] == 0:
            counts_before[c["kind"]] = counts_before.get(c["kind"], 0) + 1
    report = {
        "tier": tier,
        "captures": len(captures),
        "calls_total": len(calls),
        "calls_in_window": len(before),
        "first_capture_calls_in_window_by_kind": counts_before,
        "unique": {k: len(pack[k]) for k in ("modules", "bgls", "layouts", "pipelines")},
        "pipelines_by_kind": {k: sum(1 for p in pipelines if p["kind"] == k) for k in PIPELINE_KINDS},
        "urgent_pipelines": sum(1 for p in pipelines if urgent(p)),
        "missing_refs": missing[:20],
        "wgsl_bytes": sum(len(m["desc"].get("code", "")) for m in pack["modules"]),
    }
    return pack, report


def compressed_size(data: bytes):
    try:
        import brotli  # type: ignore
        return len(brotli.compress(data, quality=11)), "brotli"
    except ImportError:
        return len(gzip.compress(data, 9)), "gzip-9 (no brotli module)"


def log_counts(path: Path):
    """The RHI's own module and pipeline lines before the ready line (-WebGPUPipelineLog)."""
    modules = pipelines = 0
    ready = False
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if "UE_RUN READY" in line:
            ready = True
            break
        if "WebGPU module:" in line:
            modules += 1
        if "WebGPU pipeline time:" in line:
            pipelines += 1
    return {"modules": modules, "pipelines": pipelines, "saw_ready": ready}


def cmd_pack(args):
    captures = [json.loads(Path(p).read_text(encoding="utf-8")) for p in args.capture]
    tier = captures[0].get("tier")
    if tier not in FORMAT:
        print(f"prewarm_pack: {args.capture[0]} has no tier (the page could not tell the tier from its start arguments)", file=sys.stderr)
        return 2
    stage = Path(args.stage)
    stamp = stamp_of(read_listing(stage), tier)
    stale = [p for p, c in zip(args.capture, captures) if c.get("stamp") and c["stamp"] != stamp]
    if stale:
        print(f"prewarm_pack: captured on another build than {stage}: {', '.join(stale)}", file=sys.stderr)
        return 2
    pack, report = build(captures, stamp, args.after_ready, args.in_flight, args.module_kb_per_frame)
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    target = out / f"WebGPUPrewarm-{pack['format']}.json"
    data = json.dumps(pack, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    target.write_bytes(data)
    size, how = compressed_size(data)
    report.update({"pack": str(target), "stamp": stamp, "raw_bytes": len(data), "compressed_bytes": size, "compression": how})
    if args.log:
        log = log_counts(Path(args.log))
        before = report["first_capture_calls_in_window_by_kind"]
        report["count_check"] = {"modules": {"capture": before.get("module", 0), "log": log["modules"]},
                                 "pipelines": {"capture": before.get("render", 0) + before.get("compute", 0), "log": log["pipelines"]},
                                 "log_saw_ready": log["saw_ready"]}
    print(json.dumps(report, indent=2))
    if report["missing_refs"]:
        print("prewarm_pack: references to objects the captures never created: " + ", ".join(report["missing_refs"]), file=sys.stderr)
        return 1
    return 0


def selftest():
    def call(t, kind, i, desc=None, dup=False):
        c = {"t": t, "kind": kind, "id": i, "async": kind in PIPELINE_KINDS}
        if dup:
            c["dup"] = True
        else:
            c["desc"] = desc
        return c

    module = {"code": "@vertex fn main() {}"}
    layout = {"bindGroupLayouts": []}
    calls = [
        call(10, "module", "m0", module),
        call(11, "layout", "l1", layout),
        call(12, "render", "r2", {"layout": {"$": "l1"}, "vertex": {"module": {"$": "m0"}}, "fragment": {"module": {"$": "m0"}, "targets": [{"format": "rgba8unorm"}]}}),
        call(13, "render", "r3", {"layout": {"$": "l1"}, "vertex": {"module": {"$": "m0"}}, "depthStencil": {"depthWriteEnabled": True}}),
        call(14, "compute", "c4", {"layout": {"$": "l1"}, "compute": {"module": {"$": "m0"}}}),
        call(15, "module", "m0", dup=True),
        call(9000, "module", "m5", {"code": "late"}),
    ]
    capture = {"tier": "desktop", "canvas_format": "rgba8unorm", "marks": {"ready": 100}, "calls": calls}
    pack, report = build([capture], "s", after_ready=1.0)
    assert [p["id"] for p in pack["pipelines"]] == ["r3", "c4", "r2"], pack["pipelines"]
    assert [m["id"] for m in pack["modules"]] == ["m0"], pack["modules"]
    assert report["urgent_pipelines"] == 2 and not report["missing_refs"]
    merged, report2 = build([capture, dict(capture)], "s", after_ready=1.0)
    assert report2["unique"]["pipelines"] == 3 and report2["unique"]["modules"] == 1, report2
    entries = [{"url": "G/Binaries/Wasm/G.wasm", "sha1": "a"}, {"url": "G/Content/Paks/p.utoc", "sha1": "b"},
               {"url": "G/Content/ShaderArchive-G-SF_WEBGPU_SM5-SP_WEBGPU_SM5.ushaderbytecode", "sha1": "c"},
               {"url": "G/Content/ShaderArchive-G-SF_WEBGPU_ES3_1-SP_WEBGPU_ES3_1.ushaderbytecode", "sha1": "d"},
               {"url": "G/Content/WebGPUPrewarm-SF_WEBGPU_SM5.json", "sha1": "e"}, {"url": "Engine/GlobalShaderCache-SP_WEBGPU_SM5.bin", "sha1": "f"}]
    assert len(stamp_files(entries, "desktop")) == 4 and len(stamp_files(entries, "mobile")) == 3
    try:
        build([capture, dict(capture, tier="mobile")], "s")
        raise AssertionError("mixed tiers accepted")
    except ValueError:
        pass
    print("prewarm_pack selftest: ok")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("pack", help="captures to a pack")
    p.add_argument("capture", nargs="+", help="captures of one stage and tier")
    p.add_argument("--stage", required=True, help="the staged Wasm folder the captures ran on (its wasm-cache.json gives the stamp)")
    p.add_argument("--out", required=True, help="folder for WebGPUPrewarm-<shader format>.json")
    p.add_argument("--after-ready", type=float, default=8.0, help="also take what each load made this many seconds after ready")
    p.add_argument("--in-flight", type=int, default=16, help="pipelines compiling at once before the engine takes the device")
    p.add_argument("--module-kb-per-frame", type=int, default=128, help="WGSL kilobytes of shader modules created per page frame")
    p.add_argument("--log", help="the console log of the first capture's load, to compare counts with the RHI's own lines")
    s = sub.add_parser("stamp", help="print a staged build's stamp for a tier")
    s.add_argument("stage")
    s.add_argument("tier", choices=sorted(FORMAT))
    sub.add_parser("selftest")
    args = parser.parse_args()
    if args.cmd == "selftest":
        return selftest()
    if args.cmd == "stamp":
        print(stamp_of(read_listing(Path(args.stage)), args.tier))
        return 0
    return cmd_pack(args)


if __name__ == "__main__":
    sys.exit(main())
