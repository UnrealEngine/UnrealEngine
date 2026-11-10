# ML Deformer Python agent guide

These recipes use the ML Deformer scripting APIs supplied by this source tree. Enable MLDeformerFramework, the required model plugin, PythonScriptPlugin, and EditorToolset. Discover capabilities in the running editor before using a recipe on another engine revision.

Examples reuse the subsystem variables and helpers in [Start with the subsystem](#start-with-the-subsystem). Supply your own compatible asset paths, frame selections, and output destinations. Combine the bootstrap and relevant recipe into one script, or retain shared state in an importable module for requests on later ticks.

Read only the sections needed for the current operation:

- [Typed AI workflows](#typed-ai-workflows)
- [Create, configure, validate, and train](#create-configure-validate-and-train)
- [Save and reload](#save-and-reload)
- [Inputs, groups, and masks](#inputs-groups-and-masks)
- [Structured validation](#structured-validation)
- [Effective Neural Morph settings and Detail Pose authoring](#effective-neural-morph-settings-and-detail-pose-authoring)
- [Stored training inputs versus current configuration](#stored-training-inputs-versus-current-configuration)
- [Component health, lighting and external morph sets](#component-health-lighting-and-external-morph-sets)
- [Numerical quality, performance, and memory](#numerical-quality-performance-and-memory)
- [Live PIE debugging](#live-pie-debugging)
- [Native legacy processing](#native-legacy-processing)
- [Cloth generation](#cloth-generation)

## Python request rules

EditorToolset submissions have isolated namespaces. Put imports at the top level of each submitted script. For multi-request workflows, keep state and ticker callbacks in a Python module and import that module in every request. Imports inside that module can use ordinary Python scopes.

Run Perforce and blocking subprocess work from external Python. A rejected script creates no job or completion marker: inspect the rejection and correct it before submitting again. Wait only after a request was accepted. Retry busy responses automatically only when they explicitly say the request did not run and made no changes.

Use a unique log for each editor launch. Engine initialization and an open MCP port do not guarantee Python-toolset readiness. Confirm the registered Python execution toolset and an accepted read-only Python probe before measuring a workflow.

Prefer one cohesive configuration request with model and visualization settings together. Use later ticks for asynchronous work and package reload. Discover capabilities once per build and reuse the same external transport session.

## Capabilities and preflight

Discover the live API once per editor build:

```python
import ml_deformer_agent

manifest = ml_deformer_agent.capabilities(asset=None)
checked = ml_deformer_agent.preflight(
    required_plugins=("NeuralMorphModel", "DeformerGraph"))
if not checked["preflight"]["success"]:
    raise RuntimeError(str(checked["preflight"]["errors"]))
```

Schema version 1.0.0 includes exact Python signatures, native setting schemas, units, vertex domains, plugin state and working directories. Pass an asset to include its configuration and structured diagnostics. Preflight creates missing directories and removes its temporary write probes. Rendering requires a GPU editor; NullRHI commandlets cannot evaluate final geometry.

## Typed AI workflows

`MLDeformerFramework` supplies the Python workflow tools and one discoverable
`MLDeformerSkill` covering authoring, numerical evaluation and data generation.
When the editor has `ToolsetRegistry` enabled, the framework registers
`ml_deformer_toolset.workflows.MLDeformerWorkflowToolset` automatically. No
separate ML Deformer toolset plugin is required. Without `ToolsetRegistry`,
the framework skips Python workflow registration.

The native `MLDeformerScriptingSubsystem` belongs to `MLDeformerFrameworkEditor`
and exposes its detailed operations as AI tools. Use the Python workflow layer
to combine common sequences. The framework dependency on `PythonMLPackages`
supplies NumPy.

| Workflow | Use |
| --- | --- |
| `inspect_training` | Read readiness, trained state, diagnostics, input counts and byte estimates. Validation can initialize authoring defaults. |
| `configure_training` | Apply mesh, animation/cache pairs, Neural Morph mode and training budgets together. Omitted settings remain unchanged. |
| `configure_inputs` | Replace supplied bone/curve lists and Local groups in one transaction. Empty lists clear them. |
| `start_training_checked` | Require readiness, select a cancellation policy and return a training job handle. |
| `wait_for_training` | Await terminal state without a time limit and report saved/trained state and payload disposition. |
| `profile_runtime` | Measure fresh CPU component ticks after warmup and restore exported preview settings. |
| `compare_models` | Compare final GPU LOD0 positions at identical explicit frames against aligned truth and zero-weight skinning. |
| `rebuild_compression` | Rebuild stored morph resources without training and return before/after memory estimates. |
| `save_and_verify` | Save, close editors, reload and verify exported settings and trained state. |

Workflow adapters decode native JSON into typed return values. Failures raise tool errors. A completed readiness inspection may legitimately report an unready asset as diagnostic data.

Use typed registry arguments and full object paths, including the object name:

```python
import unreal
import toolset_registry

toolset = "ml_deformer_toolset.workflows.MLDeformerWorkflowToolset"
reference = {"refPath": asset.get_path_name()}
configured = await toolset_registry.execute_tool(
    toolset, "configure_training",
    {"asset": reference, "iterations": 2000, "batch_size": 128})
inspection = configured["returnValue"]

started = await toolset_registry.execute_tool(
    toolset, "start_training_checked",
    {"asset": reference, "cancellation_policy": "DISCARD",
     "save_after_training": True})
finished = await toolset_registry.execute_tool(
    toolset, "wait_for_training", {"job": started["returnValue"]})
training = finished["returnValue"]

persisted = await toolset_registry.execute_tool(
    toolset, "save_and_verify", {"asset": reference})
asset = unreal.load_asset(persisted["returnValue"]["asset_path"])
```

Inside the AI Assistant Python tool, the injected
`await call_tool(toolset + ".inspect_training", asset=reference)` bridge returns
the value directly, without the `returnValue` wrapper. Direct asynchronous
UFunction calls return an async carrier object, so use the awaited registry or
bridge when you need the completed value.

Training pair fields are `animation`, `geometry_cache`, `use_frame_range`,
`start_frame`, and `end_frame`. References use `{"refPath": full_object_path}`.
Group fields are `name` and `members`. If constructing Python-defined request
structs directly, use `ml_deformer_toolset.types.make(StructType, **fields)` or
assign their properties explicitly. Their generated constructors ignore keyword
field values on this build.

Memory dictionary values are exact decimal byte strings because Python-defined
reflected integer properties are 32-bit. Convert a value with `int(value)` for
arithmetic. Timing and quality outputs use numerical fields with explicit units.
The profiler returns summary distributions and a sample count, not raw samples.
Compression accepts the reflected range 0.01 through 1000. Typical values are
1 through 50, subject to measured quality.

Discover `MLDeformerSkill` through
`ToolsetRegistry.AgentSkillToolset.ListSkills` and load its returned path with
`GetSkills`. Its registered path is
`/MLDeformerFramework/Python/ml_deformer_toolset/skills/ml_deformer_PY.MLDeformerSkill`.
The skill contains the essential workflow guidance. This guide supplies longer
Python examples that agents can search and read by section. The skill points to
`MLDeformer/MLDeformerFramework/Documentation/MLDeformerPythonGuide.md`
relative to `unreal.Paths.engine_plugins_dir()`, converted to an absolute path.
Markdown files in
plugin documentation folders are not automatically registered as skills.
Keep specialized model, mask, pose, cloth, morph-resource and legacy operations
on their native toolsets.

## Start with the subsystem

```python
import json
import unreal

mld = unreal.get_editor_subsystem(unreal.MLDeformerScriptingSubsystem)
assets = unreal.get_editor_subsystem(unreal.EditorAssetSubsystem)
editors = unreal.get_editor_subsystem(unreal.AssetEditorSubsystem)

def load_required(path):
    asset = assets.load_asset(path)
    if asset is None:
        raise RuntimeError("Required asset is unavailable: " + path)
    return asset

def configure(asset, values):
    result = json.loads(mld.apply_configuration(asset, json.dumps(values)))
    if not result.get("success"):
        raise RuntimeError(str(result))
    return result

model_types = json.loads(mld.list_model_types())
```

Use native property names in configuration JSON. Put visualization properties inside `viz_settings`. Arrays replace the previous array. Build an explicit merge with stable deduplication when retaining existing inputs.

Duplicate source assets before experiments that change or replace their payloads. Duplicate existing assets with `assets.duplicate_asset(source_path, destination_path)`. For disposable assets, mount a dedicated directory under the project's Saved folder:

```python
from pathlib import Path

work_directory = Path(unreal.Paths.convert_relative_path_to_full(
    unreal.Paths.project_saved_dir())) / "MLDeformerWork"
work_directory.mkdir(parents=True, exist_ok=True)
world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
mount_command = (
    'PackageName.RegisterMountPoint /MLDWork/ "'
    + work_directory.as_posix() + '/"')
unreal.SystemLibrary.execute_console_command(world, mount_command)
unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous(
    ["/MLDWork/"], True)
```

Create the disk directory before mounting it. Scan a newly mounted directory before duplicating assets from it. Save assets explicitly. Preserve project assets and respect source control for persistent outputs.

## Create, configure, validate, and train

```python
asset = mld.create_asset("/MLDWork/Models", "Body", "NeuralMorphModel")
if asset is None:
    raise RuntimeError("Asset creation failed")
configure(asset, {
    "Mode": "Local",
    "SkeletalMesh": mesh_path,
    "NumIterations": 2000,
    "TrainingInputAnims": [{
        "animSequence": training_animation_path,
        "geometryCache": training_cache_path,
        "bEnabled": True,
        "bUseCustomRange": True,
        "startFrame": 0,
        "endFrame": 999,
    }],
})
animated_inputs = json.loads(mld.add_animated_bones(asset))
validation = json.loads(mld.validate(asset))
```

For Global neural morphs, use `"Mode": "Global"`. Create `"DetailPoseModel"` for detail poses; configure `DetailPosesAnimSequence` and `DetailPosesGeomCache` in addition to compatible training inputs. Validate topology, vertex counts, animation/cache coverage, and required references. Missing detail references, group members and vertex attributes are reported as structured validation errors.

```python
if not validation["is_ready_for_training"]:
    raise RuntimeError(str(validation))
training = json.loads(mld.train(asset, True))
```

`train` is synchronous. `start_training(asset, True)` returns a job ID and schedules the same operation on the game thread. It does not make training concurrently interactive.

```python
job = json.loads(mld.start_training(asset, True))
status = json.loads(mld.get_job_status(job["job_id"]))
```

Poll from later editor ticks or a later external request. Expect Queued, Running, Succeeded, Failed, or Cancelled. The editor may reject requests during a slow task with an explicit message that the request made no changes. Wait for completion evidence before retrying. A trigger acknowledgment is not completed training. Verify the result, trained state, generated resources, save, and reload. An unspecified training device may resolve to the detected device during training.

For live progress and explicit partial-result handling:

```python
job = json.loads(mld.start_training_with_options(asset, json.dumps({
    "cancellation_policy": "KeepUsable",
    "save_after_training": True,
})))
```

Use `"Discard"` to preserve the prior payload on interruption. While training blocks editor dispatch, an external Python process can read `Path(job["progress_path"]).read_text()` and request cancellation with `Path(job["cancel_path"]).touch()`. Parse progress defensively during file replacement. `mld.cancel_training(job_id)` is available when editor dispatch is responsive. Optional `cancel_after_iterations` requests reproducible interruption without changing the training budget.

After completion, read `mld.get_job_status(job["job_id"])`. A cancelled job remains `Cancelled` even when usable partial output was committed. Inspect `status["result"]`: `trainer_result`, `completed_iterations`, `output_committed` and `prior_payload_disposition`, then independently compare saved/reloaded payload and output. KeepUsable only commits usable output; it does not imply convergence or improved quality. Progress files remain for inspection; remove only the completed job's own directory when no longer needed.

## Save and reload

```python
if not assets.save_loaded_asset(asset, False):
    raise RuntimeError("Asset save failed")
path = asset.get_path_name()
editors.close_all_editors_for_asset(asset)
reload_result = unreal.EditorLoadingAndSavingUtils.reload_packages(
    [asset.get_outermost()],
    unreal.ReloadPackagesInteractionMode.ASSUME_POSITIVE)
asset = load_required(path)
reloaded_configuration = json.loads(mld.get_configuration(asset))
```

Validate before saving and taking a stable configuration snapshot: validation can initialize default Local masks. Schedule reload on an editor ticker when the current invocation holds editor objects. Reacquire by path and compare immediately after reload, before further validation can initialize defaults. Compare references and semantic values; struct strings can contain changing memory addresses. Use close_all_editors_for_asset; a second call returning zero confirms no editor remains. AssetEditorSubsystem.get_all_edited_assets is unavailable on this build.

## Settings and model switching

`json.loads(mld.get_configuration(asset))` returns model and visualization settings, excluding generated bulk payloads. `mld.get_model(asset)` returns the editable model object.

`mld.set_model_type(asset, "DetailPoseModel")` replaces the model, carries common settings, and discards its trained payload. Export settings first. Verify copied settings and new defaults, then configure the new model's required fields.

For readable fields absent from configuration JSON, use `get_editor_property`. Select the actual visualization settings object by both its outer model and the exported class:

```python
model = mld.get_model(asset)
configuration = json.loads(mld.get_configuration(asset))
viz = next((item for item in unreal.ObjectIterator(unreal.Object)
    if item.get_outer() == model
    and item.get_class().get_name() == configuration["viz_settings_class"]), None)
if viz is None:
    raise RuntimeError("Visualization settings were not found")
weight = viz.get_editor_property("Weight")
viz.set_editor_property("Weight", 1.0)
```

Weight and GroundTruthLerp can require this path. Obsolete visualization objects may share the same outer model, so checking only the outer is insufficient. Use native configuration JSON for protected or unreflected enum fields. Record inaccessible properties explicitly in complete exports. Do not use a guessed model.viz_settings property.

## Inputs, groups, and masks

Input structures:
```python
configure(asset, {
    "BoneIncludeList": [{"boneName": "spine_01"}, {"boneName": "spine_02"}],
    "CurveIncludeList": [{"curveName": "Expression"}],
})
configure(asset, {
    "BoneGroups": [{"groupName": "Spine", "boneNames": [
        {"boneName": "spine_01"}, {"boneName": "spine_02"}]}],
})
configure(asset, {
    "BoneMaskInfoMap": {
        "spine_01": {"maskMode": "Generated", "boneNames": ["spine_01", "spine_02"]}},
    "BoneGroupMaskInfoMap": {
        "Spine": {"maskMode": "Generated", "boneNames": ["spine_01", "spine_02"]}},
})
```

Current apply_configuration accepts a full get_configuration result or a flat settings object. It validates types and unsupported fields before mutation, then applies mesh, mode, inputs, groups, masks and visualization settings in dependency order within one transaction. Distinct aliases of the same property are rejected. Inspect changed/reset fields and call validate for semantic readiness. Older builds require separate ordered calls.

Clear lists with `[]` and maps with `{}`. Removing inputs/groups prunes owned masks. Regenerate defaults directly with json.loads(mld.regenerate_default_masks(asset, hierarchy_depth=1)); supported depth is 1 through 64. Default bone ordering can differ after regeneration; compare bone sets and weights within numerical tolerance.

For named skeletal vertex attributes:
```python
binding = {"maskMode": "VertexAttribute", "vertexAttributeName": "RegionWeight"}
configure(asset, {
    "BoneMaskInfoMap": {"spine_01": binding},
    "BoneGroupMaskInfoMap": {"Spine": binding},
    "MaskChannel": "VertexAttribute",
    "VertexAttributeName": "RegionWeight",
    "bInvertMaskChannel": False,
})
page = json.loads(mld.read_mask_weights(asset, "bone", "spine_01", 0, 4096))
```

Use `"bone_group"` for group masks. Page until `next_vertex == -1`. Output contains render-order imported indices, input weights, global weights, and their product. Global inversion uses `1 - global_weight`; it does not invert the input attribute. `MaskChannel: "Disabled"` disables global masking; `bEnableBoneMasks: False` makes input masking neutral.

Build numerical mask oracles from the same LOD and vertex domain. GeometryScript can copy skeletal render data and expose vertex bone influences. Seam accumulation can exceed one, so do not clamp an independently computed oracle. Tiny summation-order differences require a declared tolerance.

## Generate training animations

```python
settings = mld.get_or_create_training_data_settings(asset)
values = {
    "AnimList": [{"animSequence": {"refPath": source_animation.get_path_name()},
                  "bEnabled": True}],
    "BoneList": {"boneNames": ["spine_01", "spine_02"]},
    "NumOutputFrames": 16,
    "bReduceFrames": True,
    "bRemixPoses": False,
    "OutputAnimSequence": {"refPath": output_animation.get_path_name()},
}
await call_tool("EditorToolset.ObjectToolset.SetProperties",
                instance=settings, values=json.dumps(values))
result = json.loads(await mld.generate_training_data(asset, True))
```

`call_tool` is the injected EditorToolset Python bridge. Soft object references in this tool use `{"refPath": "/Package.Asset"}`. The processor overwrites its output, so use a disposable destination. Save the owning ML asset to persist processor settings.

For remixing, set `bReduceFrames: False`, `bRemixPoses: True`, `RandomSeed`, and:
```python
groups = {"BoneGroups": {"groups": [
    {"groupName": "LeftArm", "boneNames": ["upperarm_l", "lowerarm_l"]},
    {"groupName": "RightArm", "boneNames": ["upperarm_r", "lowerarm_r"]},
]}}
```

A group shares one frame permutation. Ungrouped rotations remain in source order. Generated translations and scales use the skeleton reference pose. Verify reproducibility with the same seed. The frame budget is capped by enabled input frames.

For exact animation frames, use the AnimPoseExtensions recipe below. Read float curve keys with `unreal.AnimationLibrary.get_float_keys(anim, curve_name)`. Obtain an animation controller with `anim.get_editor_property("controller")`.

## Numerical quality, performance, and memory

```python
quality = json.loads(mld.evaluate_against_ground_truth(
    asset, animation_path, cache_path, first_frame, last_frame, 10))
memory = json.loads(mld.get_memory_stats(asset))
gpu_resources = json.loads(mld.get_gpu_memory_stats(asset))
job = json.loads(mld.start_runtime_profile(asset, animation_path, 30, 120))
```

Use identical animations, frames, LOD, weight, and sample protocol for comparisons. The quality evaluator compares CPU deltas in pre-skinning training space and excludes GPU morph compression. Near-singular blended skin transforms can magnify these errors substantially; use final GPU positions against aligned truth for component-space surface error. Report coverage, finite values, mean/RMS/max error, correction distribution, and outliers. Keep training and held-out frames distinct. The evaluator can change preview configuration; save after the final intended preview settings are established.

Neural Morph training logs the exact JSON history path after completion. That file records sampling_seconds, optimizer_seconds, python_finalization_seconds and duration_seconds in seconds, plus loss samples and the trainer result. These durations cover Python training phases; native asset loading and morph compression are outside that total. Interrupted runs can omit later phase fields, so treat missing values as unavailable.

Runtime profiling collects fresh samples after warmup. CPU units are microseconds and the scope excludes animation evaluation and GPU morph application. Memory values are estimates; logical RHI buffer sizes are not physical VRAM measurements.

For final GPU geometry without depending on a visible viewport:
```python
job = json.loads(mld.start_evaluation(asset, json.dumps({
    "animation": animation_path, "frame": frame, "lod": 0, "weight": 1.0,
    "output_file": output_binary_path, "animation_data": "raw",
})))
```

Choose animation_data explicitly: raw matches the ML Deformer editor preview, while compressed matches ordinary runtime animation evaluation and is the default. Animation compression or imported coordinate differences can change the pose substantially. Match this mode before comparing vertices; the result reports animation_data.

The job owns a nontransactional offscreen scene and releases it at completion or cancel_evaluation(job_id). Results report requested/effective frame and LOD, weight, freshness, vertex domain and output stage. Optional deformer_graph selects the graph for that evaluation without changing preview settings. Choose explicit baseline/recompute graphs when comparing normals. For existing preview or level components:
```python
job = json.loads(mld.read_preview_deformed_mesh(
    asset, animation_path, frame, output_binary_path))
job = json.loads(mld.start_deformed_mesh_readback(component, output_binary_path))
```

Wait for the returned job. Component readback requires a newly rendered frame and rejects stale output. The binary begins with four little-endian int32 values: magic 0x4D4C4431 and position/normal/tangent counts, followed by each float32 xyz array. Positions are centimeters; normals and tangents are unit vectors.

## Morph compression and recomputed normals

```python
configure(asset, {"MorphCompressionLevel": 4.0, "MorphDeltaZeroThreshold": 0.01})
rebuilt = json.loads(mld.rebuild_morph_targets(asset))
```

This rebuilds stored morph deltas without neural training. Establish an unchanged-settings rebuild baseline when older stored resources may have been generated by a different revision. Compare fresh memory and CPU measurements and final GPU positions before/after; CPU reconstruction cannot measure compression loss.

```python
graph_path = "/DeformerGraph/Deformers/DG_LinearBlendSkin_Morph_Cloth_RecomputeNormals"
mld.set_deformer_graph(asset, graph_path)
component.call_method("SetMeshDeformer", (load_required(graph_path),))
```

The subsystem setter affects asset previews. The component method binds the actual level component. Python's `set_mesh_deformer` name can resolve to a property, so use `call_method("SetMeshDeformer", ...)`.

Inspect graphs with `DeformerGraphScriptingSubsystem.get_graph_info` and `get_kernel_info`. Follow Function node references into their function assets; the normal/tangent kernel may not reside directly in UpdateGraph. Verify TangentX/TangentZ output connections and numerical vector changes, finite values, unit lengths, and unchanged positions.

## Persistent level characters and offscreen verification

Create a SkeletalMeshActor, set its mesh, and call `override_animation_data` to serialize animation playback. `play_animation` only changes transient playback state.

```python
component.override_animation_data(animation, False, False, frame / frame_rate, 0)
component.set_update_animation_in_editor(True)
deformer = unreal.ActorToolset.add_component(
    actor, unreal.MLDeformerComponent, "MLDeformer")
if deformer is None:
    raise RuntimeError("ML Deformer component creation failed")
deformer.set_deformer_asset(asset)
deformer.set_weight(1.0)
```

Save/reload using LevelEditorSubsystem and reacquire the actor/components. Verify bindings and evaluated output independently.

If the level viewport is not rendering, use a temporary SceneCapture2D actor aimed at the component. Assign an in-memory target from `unreal.RenderingLibrary.create_render_target2d`, enable `capture_every_frame`, and call `capture_scene()`. After several ticks, request `start_deformed_mesh_readback`. This exercises the actual component without screen reading. Destroy the capture actor and release its target after measurement.

For cooked builds, the mesh may require the graph in TargetMeshDeformers so its extra data is cooked. A level validation warning about this is distinct from editor runtime failure.

## External Python transport

Use `http://127.0.0.1:PORT/mcp` for a local IPv4 editor server. On hosts where localhost tries unsupported IPv6 first, each connection can otherwise incur a resolver fallback delay. Reuse sessions where possible. Send one cohesive workflow per Python request and use tick callbacks for asynchronous sampling/reload; do not repeatedly rediscover methods or flood a busy editor.

## Discover assets before loading them

Use registry metadata to select assets before triggering animation compression or resource loading:

```python
registry = unreal.AssetRegistryHelpers.get_asset_registry()
lod_count = unreal.AssetRegistryHelpers.get_tag_value(mesh_asset_data, "LODs")
trained = unreal.AssetRegistryHelpers.get_tag_value(model_asset_data, "MLDeformer.IsTrained")
model_type = unreal.AssetRegistryHelpers.get_tag_value(model_asset_data, "MLDeformer.ModelType")
```

Other useful model tags are MLDeformer.SkeletalMesh and MLDeformer.MaxNumLODs. The skeletal tag is LODs. Loading an old animation can trigger expensive compression even when no model training is requested.

## Comparison presentation and detail selection

```python
configure(asset, {"viz_settings": {
    "VisualizationMode": "TestData",
    "TestAnimSequence": animation_path,
    "GroundTruth": cache_path,
    "TestingFrameNumber": frame,
    "AnimPlaySpeed": 0,
    "MeshSpacing": 90,
    "CompareActors": [{"DeformerAsset": comparison_asset_path}],
    "bShowHeatMap": True,
    "HeatMapMode": "GroundTruth",
    "HeatMapMax": 0.2,
}})
```

HeatMapMode also accepts Activations. Inspect actual component material, weight, visibility, LOD and animation time after several ticks. Preview role names come from owner.get_name(); actor labels may be generic. The current implementation rebuilds comparison actors when CompareActors is replaced or cleared, so configure the array directly while the asset editor stays open. Older builds without whole-array change handling require closing the asset editor before replacement and reopening through mld.validate(asset).

For a Detail Pose model, set DetailPoseWeight and bDrawDetailPose in viz_settings. Identify the detail GeometryCacheComponent in the same preview world as the asset's Test ML Deformed component. Its get_animation_time() follows native closest-pose tracking; do not assign its playback time manually.

```python
count = detail_component.get_number_of_frames()
duration = detail_component.get_duration()
selected_index = round(detail_component.get_animation_time() * (count - 1) / duration)
```

Handle count <= 1 or zero duration separately. The cache's start_frame and end_frame are properties, not getter methods. The component's native GetTimeAtFrame is not reflected. Compare finite GPU output at detail weights 0, 0.5 and 1, and verify the detail actor's effective visibility.

## Exact animation poses

Prefer exact-frame raw pose evaluation when validating extracted or remixed animations:

```python
options = unreal.AnimPoseEvaluationOptions(
    evaluation_type=unreal.AnimDataEvalType.RAW, should_retarget=False)
pose = unreal.AnimPoseExtensions.get_anim_pose_at_frame(animation, frame, options)
if not unreal.AnimPoseExtensions.is_valid(pose):
    raise RuntimeError("Animation pose is invalid")
transform = unreal.AnimPoseExtensions.get_bone_pose(pose, bone_name)
```

AnimationLibrary.get_bone_pose_for_frame passes through float time and can sample the previous step at frame boundaries. Adding a time epsilon is unreliable at the final frame. animation.get_editor_property("data_model_interface").get_number_of_keys() counts samples; get_number_of_frames() can count intervals. RawAnimSequenceTrack has get_positional_keys(), get_rotational_keys(), and get_scale_keys(), but those arrays can be empty when data is held in another representation.

## Morph inspection and existing LODs

```python
target = json.loads(mld.read_morph_target_deltas(asset, target_index, lod, 0, 4096))
activity = json.loads(mld.get_morph_activity_stats(asset))
configure(asset, {"viz_settings": {
    "VisualizationMode": "TestData", "bDrawMorphTargets": True,
    "MorphTargetNumber": target_index}})
```

Delta output includes render/imported vertex indices, stored deltas, debug_position_deltas, input masks and debug_included. Debug geometry uses reference positions plus debug deltas at weight 1, before skinning and runtime weighting. Generated target count is not runtime active count. Activity reports its effective LOD, animation time and threshold.

To generate resources over existing mesh LODs, configure MaxNumLODs and call rebuild_morph_targets. Set component.set_forced_lod(lod + 1), wait for rendered frames, and verify both get_predicted_lod_level() and active_count > 0. Finite geometry alone can be plain skinning after a compatibility failure. Reducing MaxNumLODs and rebuilding prunes obsolete morph sets.

Changing the mesh on a trained copy also requires compatible trained input-info references. Only after independently proving identical LOD0 vertex order, bind positions, skin weights, bones and parents may a same-geometry mesh reference be migrated inside that copied asset package:

```python
unreal.AssetToolsHelpers.get_asset_tools().rename_referencing_soft_object_paths(
    [asset.get_outermost()],
    {unreal.SoftObjectPath(old_mesh_path): unreal.SoftObjectPath(new_mesh_path)})
```

Close/reopen the asset editor afterward to recreate the runtime instance. Arbitrary mesh or basis changes require retraining.

## Native legacy processing

```python
legacy = unreal.get_editor_subsystem(unreal.NearestNeighborScriptingSubsystem)
job = json.loads(legacy.start_processing(asset, "update_neighbors", None, True))
status = json.loads(legacy.get_job_status(job["job_id"]))
```

Operations are `update_neighbors`, `extract_poses` and `neighbor_usage`. The latter two require `NearestNeighborKMeansData` and `NearestNeighborStatsData`. Poll on later ticks. The subsystem owns the native context, returns complete mappings/statistics and network/basis identities, then releases the context. One legacy job runs at a time. Invalid input returns `Rejected` with a code/message and no job ID.

Neighbor-only updates preserve basis dimensions and the network while rebuilding morph resources. Configure each section's NeighborPoses and NeighborMeshes first. Processing requires a trained model and valid paired sampler inputs; it does not train a network.

For representative poses, supply synchronized sources and separate destinations:

```python
settings = unreal.new_object(unreal.NearestNeighborKMeansData)
settings.set_editor_properties({
    "section_index": section_index,
    "num_clusters": cluster_count,
    "extract_geometry_cache": True,
    "extracted_poses": output_animation,
    "extracted_cache": output_cache,
    "inputs": [unreal.NearestNeighborKMeansInputData(
        poses=source_animation, cache=source_cache,
        must_include_frames=mandatory_frames)],
})
job = json.loads(legacy.start_processing(asset, "extract_poses", settings, True))
```

Mandatory frame indices must be unique and fit the cluster budget. The terminal result's `source_frames` contains source-index/source-frame pairs. Compare the extracted raw poses and aligned cache positions using that mapping. With `extract_geometry_cache=False`, a stale output-cache reference is ignored.

For complete neighbor usage:

```python
settings = unreal.new_object(unreal.NearestNeighborStatsData)
settings.set_editor_properties({
    "section_index": section_index,
    "test_anim": test_animation,
})
job = json.loads(legacy.start_processing(asset, "neighbor_usage", settings, False))
```

The terminal result includes counts, frame indices, zero-use neighbors, the neighbor chosen for each frame, and similar neighbors. Counts must sum to evaluated frames, and each frame must occur once. Similarity is squared coefficient-space distance, not a geometric error. PCA applies only when `model.does_use_pca()` is true; otherwise the basis is learned. The similar-neighbor routine skips the first sorted result as self, which is ambiguous for tied distances. The result fields are `counts`, `frame_indices`, `zero_use_neighbors`, `neighbor_for_frame`, `similar_neighbors` and `frames_evaluated`. Each count must match its frame list.

For dedicated file-cache inspection:

```python
model = mld.get_model(asset)
model.set_file_cache_directory(str(work_directory.resolve()))
model.set_editor_property("use_file_cache", True)
model.update_file_cache()
cache_paths = {
    "deltas": model.get_cached_deltas_paths(),
    "pca": model.get_cached_pca_paths(),
    "network": model.get_cached_network_paths(),
}
```

Cache-file presence is independent of the serialized inference payload. Inspect category timestamps, sizes, and hashes separately. Before deleting a cache file, resolve it and verify that it is a regular file inside the dedicated disposable directory. Delta changes invalidate dependent PCA/network data conceptually; file presence alone does not establish freshness. These cache methods inspect current state and do not themselves regenerate missing training data.

### Specialized cache maintenance

```python
import json
import sys
from pathlib import Path
import unreal

def run_legacy_processing(asset, processing, directory):
    mld = unreal.get_editor_subsystem(unreal.MLDeformerScriptingSubsystem)
    directory = Path(directory)
    directory.mkdir(parents=True, exist_ok=True)
    model = mld.get_model(asset)
    if model is None or not isinstance(model, unreal.NearestNeighborModel):
        raise RuntimeError("A Nearest Neighbor model is required")
    model.set_file_cache_directory(str(directory.resolve()))
    validation = json.loads(mld.validate(asset))
    if not validation["is_ready_for_training"]:
        raise RuntimeError(str(validation))
    candidates = [item for item in unreal.ObjectIterator(
        unreal.NearestNeighborTrainingModel) if hasattr(item, "import_module")]
    if not candidates:
        raise RuntimeError("Legacy Python training class is unavailable")
    globals_map = candidates[0].import_module.__func__.__globals__
    original_reload = globals_map["reload"]
    result = {}

    def scoped_reload(module):
        module = original_reload(module)
        if module.__name__ == "nearestneighbormodel":
            def invoke(api):
                result["processing"] = processing(api, module)
                return 2
            module.train = invoke
        return module

    globals_map["reload"] = scoped_reload
    try:
        result["native_orchestration"] = json.loads(mld.train(asset, False))
    finally:
        globals_map["reload"] = original_reload
        if "nearestneighbormodel" in sys.modules:
            original_reload(sys.modules["nearestneighbormodel"])
    if "processing" not in result:
        raise RuntimeError("Processing callback did not run")
    return result
```

Use this compatibility route only for delta/PCA cache regeneration, which has no native processing operation. Run it serially in a dedicated disposable copy and directory. The native training entry initializes a processing context. The current native entry releases its sampler after the callback. The callback returns AbortedCantUse (2) so no network is loaded. A native success=false/training_started=true result is expected for this adapter; separately verify processing success and the preserved network. Do not describe this orchestration as neural training.

The native readiness check needs more training samples than basis dimensions. Compatible repeated animation/cache frames can establish a sampler context without training a network. Use NearestNeighborAnimStream and NearestNeighborGeometryCacheStream to append the same frame indices to both assets.

Read timestamps, sizes and hashes with pathlib. An absent network cache can coexist with a trained asset. Cache presence is independent of the serialized inference payload.

Within the scoped processing callback, initialize module.TrainParam(api) with init_train_param(). compute_and_save_deltas(parameters) samples real inputs and deltas. compute_and_save_pca(parameters) reconstructs per-section PCA files from retained deltas and writes coefficients to parameters.outputs_path. For learned-basis configurations the latter path ends in deltas.bin and NumPy appends .npy; do not mistake that auxiliary file for the raw delta cache. This PCA inspection does not change the model's learned basis unless load_pca_to_model is called.

Before invalidating a category, require every Path.resolve() to be beneath the dedicated directory and reject the directory itself. Delete only that category's enumerated regular files. Refresh state, verify other categories' hashes and timestamps, regenerate with the appropriate processing function, refresh again and verify fresh files. Delta changes invalidate dependent PCA/network data conceptually; file presence alone cannot establish freshness. Save and reload the copied model to verify its cache directory and enablement. Clean only the disposable directory after validation.


Use an explicit callback to choose the cache category:

```python
def regenerate_legacy_cache(api, module, category):
    parameters = module.TrainParam(api)
    parameters.init_train_param()
    if category == "deltas":
        module.compute_and_save_deltas(parameters)
    elif category == "pca":
        module.compute_and_save_pca(parameters)
    else:
        raise ValueError("Unsupported cache category: " + category)
    return {"category": category, "completed": True}

result = run_legacy_processing(
    asset,
    lambda api, module: regenerate_legacy_cache(api, module, "deltas"),
    work_directory)
```

### Synchronized frame selection

Read the model mesh and source animation skeleton from their persistent asset properties before creating streams. Append identical indices to animation and geometry-cache streams, then save both outputs.

```python
model = mld.get_model(asset)
skeletal_mesh = model.get_editor_property("skeletal_mesh")
skeleton = source_animation.get_editor_property("skeleton")
if skeletal_mesh is None or skeleton is None:
    raise RuntimeError("Required mesh or skeleton is unavailable")
if skeletal_mesh.get_editor_property("skeleton") != skeleton:
    raise RuntimeError("Animation and model skeletons differ")

stream = unreal.NearestNeighborAnimStream()
stream.init(skeleton)
if not stream.append_frames(source_animation, selected_frames):
    raise RuntimeError("Frame selection failed")
if not stream.to_anim(output_animation):
    raise RuntimeError("Animation output failed")
```

Use a disposable output animation. For synchronized cache selection, initialize NearestNeighborGeometryCacheStream from the source cache, append the same frame indices, then call to_geometry_cache on a disposable output cache. Save both outputs. On a retry, reacquire any outputs already created before the failed step.

## Live PIE debugging

The current scripting subsystem uses the native debug selector:

```python
sources = json.loads(mld.list_debug_sources(asset))["sources"]
if not sources:
    raise RuntimeError("No compatible live PIE source is available")
actor = unreal.find_object(None, sources[0]["actor"])
if actor is None:
    raise RuntimeError("The selected PIE source no longer exists")
selected = json.loads(mld.set_debug_source(asset, actor))
state = json.loads(mld.get_debug_source_state(asset))
mld.set_debug_source(asset, None)
```

Each source includes actor path, world path, PIE instance and network mode. A compatible source needs an MLDeformerComponent and matching skeletal data. Read source_pose and preview pose arrays after editor ticks. Each component-space transform contains translation XYZ in centimeters, quaternion XYZW and unitless scale XYZ. Preview roles 2 and 3 are the test linear and ML actors. Ground truth and comparison actors hide while debugging. Detaching restores ordinary preview playback. Set GroundTruth and its visibility before attaching if the ordinary preview should show a cache after detaching. Refresh discovery after actor changes. Destroyed actors and ended PIE worlds are removed from active selection.

## Cloth generation

Enable ChaosClothGenerator and, for authoring, ChaosClothAssetDataflowNodes and Dataflow. Build the editor with the same plugin selection used at launch. Cloth render LOD0 must match the ML skeletal mesh's section layout, vertex order, reference positions, and skeleton. Supply a compatible cloth asset and separate output caches.

```python
cloth = unreal.get_editor_subsystem(unreal.ClothGeneratorScriptingSubsystem)
settings = cloth.get_settings()
settings.set_editor_properties({
    "skeletal_mesh_asset": mesh, "cloth_asset": cloth_asset,
    "animation_sequence": animation, "simulated_cache": output_cache,
    "debug_cache": debug_cache, "frames_to_simulate": "0,10,20",
    "time_step": 1 / 60, "num_steps": 10, "num_threads": 2,
    "debug": False,
})
ready = json.loads(cloth.validate_generation(settings))
if not ready["ready"]:
    raise RuntimeError(ready["error"])
job = json.loads(cloth.start_generation(settings, True))
if not job.get("job_id"):
    raise RuntimeError(str(job))
status = json.loads(cloth.get_job_status(job["job_id"]))
```

Poll on subsequent editor ticks until state is Succeeded, Failed or Cancelled. Do not block the game thread. The subsystem runs one job at a time. A busy or invalid submission returns an error without replacing the active job. The job snapshots settings and reports effective values, selected source frames and output sample count. Retain terminal status before starting another job. Normal cache indices compact the selected frames. Build a paired compact animation using the same source indices. Debug mode simulates debug_frame and writes one sample per solver step to debug_cache. Its effective thread count is one and sampling rate is the reciprocal of time_step. Restore debug=False after inspection. cancel_generation(job_id) discards partial output and preserves the previous destination.

### Construct a compatible cloth graph

The example imports both simulation and render geometry from one skeletal mesh. Uniform maximum distance limits motion to two centimeters around the animated skin position.

```python
dataflow = unreal.get_editor_subsystem(unreal.DataflowScriptingSubsystem)
cloth_asset = dataflow.create_asset_with_dataflow(
    unreal.ChaosClothAsset, cloth_asset_path, "")
graph = dataflow.get_dataflow_from_asset(cloth_asset)
for node_type, name in [
    ("FChaosClothAssetSkeletalMeshImportNode_v2", "ImportMesh"),
    ("FChaosClothAssetSimulationDefaultConfigNode", "Defaults"),
    ("FChaosClothAssetSimulationMaxDistanceConfigNode", "MaxDistance"),
    ("FChaosClothAssetTerminalNode_v2", "Terminal"),
]:
    dataflow.add_node(graph, "", node_type, name, unreal.Vector2D())
dataflow.set_node_properties(
    graph, "ImportMesh", {"SkeletalMesh": mesh.get_path_name(), "UVChannel": "-1"})
dataflow.set_node_properties(
    graph, "MaxDistance",
    {"MaxDistance": '(Low=2.0,High=2.0,WeightMap="")'})
for output_pin, input_pin in [
    ("ImportMesh.Collection", "Defaults.Collection"),
    ("Defaults.Collection", "MaxDistance.Collection"),
    ("MaxDistance.Collection", "Terminal.CollectionLods[0]"),
]:
    dataflow.add_link(graph, output_pin, input_pin)
dataflow.set_dataflow_terminal(cloth_asset, "Terminal")
if not unreal.DataflowBlueprintLibrary.regenerate_asset_from_dataflow(cloth_asset):
    raise RuntimeError("Cloth asset regeneration failed")
assets.save_loaded_asset(cloth_asset, False)
```

Node properties use Unreal text export format. get_node_info(graph, node_name).export_text() exposes pin paths and property values. A ProxyDeformer node is unnecessary for whole-mesh simulation; default proxy mapping is generated automatically. An unconfigured explicit ProxyDeformer node can instead leave the render mesh fully skinned.


### Compact animation and cache alignment

```python
skeleton = source_animation.get_editor_property("skeleton")
if skeleton is None:
    raise RuntimeError("Source animation skeleton is unavailable")
stream = unreal.NearestNeighborAnimStream()
stream.init(skeleton)
if not stream.append_frames(source_animation, completed_job["source_frames"]):
    raise RuntimeError("Animation frame selection failed")
if not stream.to_anim(output_animation):
    raise RuntimeError("Animation output failed")
if not assets.save_loaded_asset(output_animation, False):
    raise RuntimeError("Animation save failed")
```

This optional pairing recipe requires NearestNeighborModel. Use a separate output animation and compare its exact raw transforms with the selected source frames. Read actual cache geometry with `read_ground_truth_positions` using the compact output sample index and a model asset bound to the compatible mesh; training is unnecessary.

Debug output has one sample per solver step for a fixed source pose. Verify finite geometry at every step and compare its last sample with the normal output for that source frame using identical solver settings. Debug time represents solver progression. Save/reload both caches and the paired animation, then repeat the numerical comparisons. Retain source-frame mappings alongside the outputs.

For asynchronous training, capture the log from before submission through terminal completion. The trigger response alone excludes later log markers. Dataset partition messages describe actual counts; a zero-sized test set means all selected frames were used for training. Validate quality on separate held-out input frames.

## Structured validation

Validate before training and inspect warnings as well as readiness:

```python
import json
import unreal

mld = unreal.get_editor_subsystem(unreal.MLDeformerScriptingSubsystem)
report = json.loads(mld.validate(asset))
for severity in ("errors", "warnings"):
    for diagnostic in report[severity]:
        print(severity, diagnostic["code"],
              diagnostic.get("property_path", ""), diagnostic["message"])
preview_warnings = report["viz_warnings"]
ready = report["is_ready_for_training"]
trained = report["is_trained"]
```

The typed `MLDeformerWorkflowToolset.inspect_training(asset)` returns
`errors` and `warnings` whose items expose `code`, `message` and
`property_path`. Native `viz_warnings` are also included in the overall
warnings list, so count each preview finding once. Its `trained` field and the
native `is_trained` flag report the editor's trained state. Readiness is a
separate input check: a fresh model can be ready while still untrained.

| Diagnostic | Meaning |
| --- | --- |
| `InputBoneMissing` | Configured bone is missing from the mesh reference skeleton or is None. The editor ignores it. |
| `InputCurveMissing` | Curve is missing from skeleton/mesh curve metadata or is None. This alone does not prove absence from animation data. |
| `GroupEmpty`, `GroupTooSmall` | A group needs at least two members. |
| `GroupMemberInvalid`, `GroupBoneMissing`, `GroupCurveMissing` | A member name is invalid or missing from the mesh/skeleton metadata. |
| `GroupMemberMissing` | A member is absent from the effective editor input list. |
| `GeometryCacheAnimMismatch` | Training pair differs in sampled frame count, duration or FPS. |
| `DetailPoseGeometryCacheAnimMismatch` | Detail Pose animation/cache pair has timing differences. |
| `VizGeometryCacheAnimMismatch` | Test animation and ground-truth cache have timing differences. |
| `VizIncompatibleSkeleton`, `VizGeometryCacheMismatch`, `VizGeometryCacheMeshMapping` | Preview skeleton compatibility, vertex/import data or mesh mapping is invalid. |
| `VizDeformerGraphMissing` | The model requires a graph, but the preview graph is unset. |

Property paths identify affected entries, such as
`BoneIncludeList[3].boneName`, `BoneGroups[0].boneNames[1]`,
`TrainingInputAnims[0]` and `viz_settings.GroundTruth`.
Detail Pose skeleton and cache mapping errors identify their input properties.
Disabled training pairs retain their own diagnostics in `training_inputs`,
but do not contribute to top-level training errors or warnings.

These checks reuse the editor's input lists, skeleton/curve metadata rules,
skeleton compatibility and geometry-cache helpers. Preview findings are
warnings and do not block training. A ready asset can still have timing
warnings, so repair synchronization before relying on training or evaluation.
Validation can initialize authoring defaults such as Local masks.

## Component health, lighting and external morph sets

Asset validation checks authoring and training inputs. Check the actual level
or PIE component separately:

```python
import json
import unreal

mld = unreal.get_editor_subsystem(unreal.MLDeformerScriptingSubsystem)
health = json.loads(mld.validate_component(deformer_component))
print(health["is_trained"], health["is_compatible"],
      health["is_ready_for_deformation"])
print(health["errors"], health["warnings"], health["lighting"])
set_id = health["external_morph_set_id"]

mesh_component = deformer_component.get_skeletal_mesh_component()
sets = json.loads(mld.get_external_morph_sets(
    mesh_component, lod=-1, start_morph=0, max_morphs=64))
for lod in sets["lods"]:
    for morph_set in lod["sets"]:
        print(lod["lod"], morph_set["id"], morph_set["num_morphs"],
              morph_set["num_active_morphs"])
```

Component health refreshes the native model-specific compatibility status
without logging issues, running inference, changing bindings or advancing
playback. It reports missing assets/models/mesh bindings, untrained payloads,
stale instance bindings, incompatible runtime inputs or debug sources,
registration and tick state, effective weight including console overrides,
supported/current LODs, current pose availability, graph requirements and
external morph resource/weight registration. Read every warning even when
`is_ready_for_deformation` is true. This flag reports known current execution
gates; it does not prove network execution, rendering or numerical quality.

The `lighting` object reports the configured morph-normal setting, the active
LOD's material usage and section tangent recompute flags/mask channels,
skin-cache console settings and the active graph's declared output buffers.
Diagnostics identify missing material morph usage, absent tangent output,
missing normal-update configuration and globally disabled tangent recomputation.
`normal_recompute_verified` remains false: declaring tangent output does not
prove geometric recomputation. Follow graph kernels and referenced Function
assets, then check fresh final positions, normals and tangents numerically.

Prefer normals and tangents recomputed from the final deformed surface.
**Include Normals** in morph settings can be faster, but can reduce lighting
quality and consume more morph memory. It is usually better disabled when a
working recompute path is configured. Changing this setting requires rebuilding
stored morph resources where supported; changing the flag alone does not prove
the existing resources contain the intended normal data.

Materials used by morphing sections need **Used with Morph Targets**.
Check the effective material, including component overrides and material-instance
parents. Missing shader usage can cause black or incorrect rendering. This is
a possible cause to diagnose, not proof that every black result comes from that
flag. Skin-cache recomputation also depends on shader support, runtime allow/mode,
mesh inclusion, per-section flags and optional vertex-color masks. Confirm
recomputation runs after the final position deformation.

External morph IDs belong to runtime instances and can change after
reinitialization, mesh changes or PIE restart. Rediscover them instead of storing
them as persistent asset identifiers. `get_external_morph_sets` lists every
registered set on the mesh, not just the current ML Deformer instance's set.
Its resource presence/initialization and paged weight arrays are CPU snapshots.
Active counts and thresholds are reported as stored, without recomputation or
an animation tick. Weights can be negative or exceed one. A sampled nonfinite
weight is returned as null and counted explicitly. Use `start_morph` and
`has_more_weights` to page through up to 4096 weights per set per request.

## Effective Neural Morph settings and Detail Pose authoring

Neural Morph uses only the network settings belonging to its effective mode:

| Effective mode | Active network settings | Active Local authoring |
| --- | --- | --- |
| Local | `LocalNumMorphTargetsPerBone`, `LocalNumHiddenLayers`, `LocalNumNeuronsPerLayer` | Bone/curve groups and the bone-mask switch. Regional mask maps apply only when bone masking is enabled. |
| Global | `GlobalNumMorphTargets`, `GlobalNumHiddenLayers`, `GlobalNumNeuronsPerLayer` | Local groups and regional bone masks are inactive. |

Inputs, iteration count, batch size, learning rate, regularization, loss and
skinning settings are shared. The inherited overall vertex mask can apply in
both modes; do not confuse it with Local regional bone masks.

`get_configuration` preserves inactive values in `model` and lists their
names in `inactive_model_settings`. `apply_configuration` preserves
specified inactive values and lists them in `inactive_settings`, evaluated
after the complete configuration is applied. An inactive value has no effect
on the current mode but may become active after a later mode change.
Validation ignores inactive Local groups and regional masks. Property types
and enum values must still be valid when storing inactive settings.

```python
import json

result = json.loads(mld.apply_configuration(asset, json.dumps({
    "Mode": "Local",
    "LocalNumMorphTargetsPerBone": 6,
    "LocalNumHiddenLayers": 1,
    "LocalNumNeuronsPerLayer": 8,
})))
assert result["success"], result["errors"]
configuration = json.loads(mld.get_configuration(asset))
print(configuration["inactive_model_settings"])
```

Changing network architecture or mode is authoring, not retraining. Check the
reported reset fields and trained state, then train when a new payload is
required.

Detail Pose always operates in Global mode. Setting `Mode` to Local through
configuration returns `UnsupportedValue` without mutation. Older Global-only
assets with a contradictory stored mode are normalized to Global on load.
Its Local settings and mode selector are inactive.
Author detail poses through a synchronized animation/cache pair, with each
frame representing a desired pose and matching ground truth:

```python
result = json.loads(mld.apply_configuration(detail_asset, json.dumps({
    "DetailPosesAnimSequence": detail_animation.get_path_name(),
    "DetailPosesGeomCache": detail_cache.get_path_name(),
    "BlendSpeed": 0.3,
    "bUseRBF": True,
    "RBFRange": 1.0,
})))
assert result["success"], result["errors"]
validation = json.loads(mld.validate(detail_asset))
```

The paired inputs generate additional corrective morphs during training.
The internal `DetailPoses` runtime array is generated data and is not an
editable authoring list. Blend speed affects both RBF and non-RBF paths.
RBF range is inactive when RBF blending is disabled. Verify synchronized
frame counts, timing, skeleton and mesh mapping before training.

## Stored training inputs versus current configuration

Read the runtime input information separately from current authoring settings:

```python
import json

inputs = json.loads(mld.get_training_input_info(asset))
stored = inputs["stored_input_info"]
current = inputs["effective_editor_input_info"]
configured = inputs["configured_model"]
if stored["available"]:
    print(stored["class"], stored["properties"]["BoneNames"],
          stored["properties"]["CurveNames"])
print(inputs["differences"])
print(inputs["matches_current_effective_input_info"])
```

`stored_input_info` reads `Model->GetInputInfo()`. Its ordered bone/curve
names, trained skeletal-mesh path and imported vertex counts belong to the
stored runtime inputs. It also includes serializable subclass input fields,
such as Neural Morph groups and skinning mode, Detail Pose's recorded global
morph output count and legacy reference rotations. Per-vertex mask buffers
are summarized as omitted fields with value counts.

`configured_model` is the current authored model configuration, including
current training animation/cache selections. `effective_editor_input_info`
is a separate refreshed editor input object constructed from that
configuration. The refresh does not overwrite the model's stored input info.
Differences preserve order and include both values and whether the property
is active in the current configuration. Matching refers only to the exported
input-info fields; it does not establish matching network architecture,
datasets or every training setting.

`validate` includes the same scoped report as `training_input_info`.
Its top-level input counts and frame budget describe the current editor
configuration. Check the report's `is_trained` before interpreting stored
input info as evidence of a usable trained payload.

InputInfo does not retain a complete historical record of animation/cache
datasets, selected frame ranges or hyperparameters. The API explicitly
reports `training_dataset_history_available: false`. Current UI dataset
selections cannot prove the datasets used by an older payload. Preserve a
training-time manifest when complete dataset provenance is required.

## Model-specific setting boundaries

Configuration is checked against the selected model's reflected properties.
A morph compression field on a non-morph model, a Detail Pose field on a
plain Neural Morph model, or a Neural Morph field on an unrelated model
returns `UnsupportedProperty`, identifying the property and target class.
The entire configuration is validated before mutation, so combining one
unsupported field with valid fields applies none of them.

```python
before = json.loads(mld.get_configuration(non_morph_asset))
result = json.loads(mld.apply_configuration(non_morph_asset, json.dumps({
    "MorphCompressionLevel": 20,
})))
assert not result["success"]
assert result["errors"][0]["code"] == "UnsupportedProperty"
assert result["applied"] == []
```

Specialized operations such as `rebuild_morph_targets`, morph delta
readback and morph activity readback independently reject non-morph models
with `NotSupported`. The typed workflow adapters propagate native failures.

An existing property that is inactive in the current mode is a different
case: it remains configurable and is listed as inactive. For example,
Global network fields on a Local Neural Morph model remain stored for a
future mode switch. They do not become unknown properties.

Future model plugins participate in general configuration through their
reflected fields. They can override the editor-only native
`IsSettingActive(FName)` hook for conditional applicability; the default is
active. Specialized operations still enforce their required model base
classes. Reflection alone cannot discover arbitrary semantic constraints,
so future model-specific validation must expose those rules explicitly.

Model plugins can also override `GetSettingValueError` to reject unsupported
values before configuration mutation. This is independent of applicability:
a stored inactive network setting can be valid, while selecting Local mode on
a Global-only model is unsupported. Per-value constraints must not be inferred
solely from property existence or UI visibility.
