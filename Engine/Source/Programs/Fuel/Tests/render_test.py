"""Checks that Fuel brings rendering up on demand and renders a frame of a world.

Run it with a normal Python 3, not the engine's; it boots the host with itself as the script and reports the checks:
    python render_test.py                                   the monolithic Fuel.exe
    python render_test.py --exe <Engine>/Binaries/Win64/UnrealEditor-Cmd.exe    the editor with -fuel
Exit code 0 = every check passed, 1 = a check failed or the host died, 2 = usage or setup error.

In the host it brings rendering up through FuelHostToolset, opens the engine's Entry map, captures the view
of a scene capture into a small render target, places a cube and a light in front of it and captures again. A
rendered frame shows the cube; a process that can't render reads back the same pixels twice. Nothing is saved: the
throwaway project only gives /Game somewhere harmless to point.
"""

import json
import os
import sys
import traceback

try:
    import unreal
except ImportError:
    unreal = None


# --- In the host ------------------------------------------------------------------------------------------------

def run_checks(out_path):
    results = {"complete": False, "checks": []}
    state = {}

    def write():
        # Replaced whole, so a host that dies mid-write leaves the previous results rather than half a file
        if out_path:
            temp_path = out_path + ".tmp"
            with open(temp_path, "w", encoding="utf-8") as f:
                json.dump(results, f, indent=1)
            os.replace(temp_path, out_path)

    def check(name, fn):
        entry = {"name": name}
        results["checks"].append(entry)
        try:
            entry["value"] = fn()
            entry["status"] = "pass"
        except Exception as e:
            entry["status"] = "fail"
            entry["value"] = f"{type(e).__name__}: {e}"
            unreal.log_warning(f"render_test: {name} failed\n{traceback.format_exc()}")
        write()
        return entry["status"] == "pass"

    def require(condition, message):
        if not condition:
            raise AssertionError(message)

    toolset = unreal.FuelHostToolset
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)

    def ensure():
        result = toolset.ensure_rendering()
        require(result.rendering_available, f"ensure_rendering failed: {result.error}")
        return {"ms": round(result.duration_ms, 1)}

    def ensure_again():
        result = toolset.ensure_rendering()
        require(result.rendering_available, f"second ensure_rendering failed: {result.error}")
        # Even a warm bring-up takes seconds, so this only trips on a real second bring-up, not a scheduler stall
        require(result.duration_ms < 1000.0, f"second call took {result.duration_ms:.1f} ms, so it brought rendering up again")
        return True

    def prepare_world():
        require(unreal.get_editor_subsystem(unreal.LevelEditorSubsystem).load_level("/Engine/Maps/Entry"), "load_level failed")
        world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
        require(world is not None, "no editor world")
        error = toolset.prepare_world_for_rendering(world)
        require(not error, f"prepare_world_for_rendering failed: {error}")
        state["world"] = world
        return True

    def capture():
        error = toolset.render_scene_capture(state["capture"].capture_component2d, 3)
        require(not error, f"render_scene_capture failed: {error}")
        return unreal.RenderingLibrary.read_render_target(state["world"], state["target"])

    def capture_background():
        world = state["world"]
        # Cleared to magenta, so a frame the capture never wrote is told apart from one it rendered black
        target = unreal.RenderingLibrary.create_render_target2d(world, 64, 64, unreal.TextureRenderTargetFormat.RTF_RGBA8, unreal.LinearColor(1, 0, 1, 1))
        require(target is not None, "create_render_target2d returned None")
        camera = actors.spawn_actor_from_class(unreal.SceneCapture2D, unreal.Vector(0, 0, 100), unreal.Rotator(0, 0, 0))
        component = camera.capture_component2d
        component.set_editor_property("texture_target", target)
        component.set_editor_property("capture_source", unreal.SceneCaptureSource.SCS_FINAL_COLOR_LDR)
        component.set_editor_property("capture_every_frame", False)
        state["target"], state["capture"] = target, camera
        pixels = capture()
        require(len(pixels) == 64 * 64, f"read back {len(pixels)} pixels")
        magenta = sum(1 for p in pixels if p.r > 250 and p.g < 5 and p.b > 250)
        require(magenta == 0, f"{magenta} of {len(pixels)} pixels still have the clear colour, so the capture didn't write them")
        state["background"] = pixels
        return True

    def capture_cube():
        cube = actors.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(200, 0, 100))
        cube.static_mesh_component.set_static_mesh(unreal.load_asset("/Engine/BasicShapes/Cube"))
        light = actors.spawn_actor_from_class(unreal.PointLight, unreal.Vector(100, 0, 200))
        light.point_light_component.set_intensity(50000.0)
        pixels = capture()
        changed = sum(1 for a, b in zip(state["background"], pixels) if (a.r, a.g, a.b) != (b.r, b.g, b.b))
        centre = pixels[32 * 64 + 32]
        unreal.log(f"render_test: {changed} of {len(pixels)} pixels changed, centre ({centre.r}, {centre.g}, {centre.b})")
        # The cube covers about a sixth of the view
        require(changed > len(pixels) // 20, f"only {changed} of {len(pixels)} pixels changed with the cube in view")
        return True

    check("render.ensure", ensure) \
        and check("render.ensure_again", ensure_again) \
        and check("render.prepare_world", prepare_world) \
        and check("render.capture_background", capture_background) \
        and check("render.capture_cube", capture_cube)

    results["complete"] = True
    write()
    failed = [c["name"] for c in results["checks"] if c["status"] != "pass"]
    unreal.log(f"render_test: {len(results['checks'])} checks, {len(failed)} failed: {failed}")


# --- Driver -----------------------------------------------------------------------------------------------------

def drive():
    import argparse
    import shutil
    import subprocess
    import tempfile

    tests_dir = os.path.dirname(os.path.abspath(__file__))
    engine_dir = os.path.normpath(os.path.join(tests_dir, "..", "..", "..", ".."))
    parser = argparse.ArgumentParser(description="Check Fuel's on-demand rendering.")
    parser.add_argument("--exe", default=os.path.join(engine_dir, "Binaries", "Win64", "Fuel.exe"))
    parser.add_argument("--out", help="directory for the project, log and results (default: a new temporary one)")
    parser.add_argument("--timeout", type=int, default=900, help="seconds")
    parser.add_argument("--extra", nargs=argparse.REMAINDER, default=[], help="extra arguments for the host")
    args = parser.parse_args()
    if not os.path.exists(args.exe):
        print(f"no such executable: {args.exe}")
        return 2

    # The PythonScript argument parser processes backslash escapes, so engine-facing paths use forward slashes
    def fwd(path):
        return os.path.abspath(path).replace("\\", "/")

    out = args.out or tempfile.mkdtemp(prefix="fuel_render_")
    project = os.path.join(out, "Project")
    results_path = os.path.join(out, "results.json")
    log_path = os.path.join(out, "run.log")
    if os.path.exists(project) and not os.path.exists(os.path.join(project, "RenderTest.uproject")):
        print(f"{project} exists and isn't this test's project; pick another --out")
        return 2
    try:
        shutil.rmtree(project, ignore_errors=True)
        os.makedirs(os.path.join(project, "Content"))
        with open(os.path.join(project, "RenderTest.uproject"), "w", encoding="utf-8") as f:
            json.dump({"FileVersion": 3, "EngineAssociation": "", "Category": "", "Description": ""}, f)
        if os.path.exists(results_path):
            os.remove(results_path)
    except OSError as e:
        print(f"can't set up {out}: {e}")
        return 2

    host_args = [f"-projectdir={fwd(project)}/"]
    if os.path.basename(args.exe).lower().startswith("unrealeditor"):
        # The editor host ignores -projectdir and would map /Game to the engine directory
        host_args = [fwd(os.path.join(project, "RenderTest.uproject")), "-fuel"]
    command = [args.exe] + host_args + ["-run=PythonScript", f"-Script={fwd(__file__)}", f"-abslog={fwd(log_path)}",
               "-unattended", "-nosplash", "-nopause", "-stdout"] + args.extra
    env = dict(os.environ, FUEL_RENDER_OUT=results_path)
    try:
        exit_code = subprocess.run(command, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=args.timeout).returncode
    except subprocess.TimeoutExpired:
        exit_code = "timeout"

    results = {"complete": False, "checks": []}
    if os.path.exists(results_path):
        try:
            with open(results_path, encoding="utf-8") as f:
                results = json.load(f)
        except ValueError as e:
            print(f"unreadable results in {results_path}: {e}")
    for entry in results["checks"]:
        print(f"  {entry['status']:5} {entry['name']}: {entry['value']}")
    print(f"exit {exit_code}, {'complete' if results['complete'] else 'INCOMPLETE'}, log {log_path}")
    passed = results["complete"] and all(c["status"] == "pass" for c in results["checks"])
    return 0 if passed and exit_code == 0 else 1


if unreal:
    run_checks(os.environ.get("FUEL_RENDER_OUT", ""))
elif __name__ == "__main__":
    sys.exit(drive())
