# AnimGenOffline Python agent guide

AnimGenOffline generates character animation offline inside Sequencer. A character in a level sequence has a Generated Animation track whose section owns a pose generator, and pose generators are registered by separate generator plugins. This guide covers everything an agent does with it through editor Python and tool calls: the native API `unreal.AnimGenOfflineScriptingSubsystem` (84 functions), the workflow tools on top of it, and complete scripts for each topic. It is generator agnostic. What is specific to one pose generator is in the skill and guide of its own plugin, which [Generator properties and discovery](#generator-properties-and-discovery) finds at runtime.

Scripts are written for the Python execution tool of the editor (`execute_python`). Each code block is one complete script for one call. A script that continues another one says so in the line above it. The scripts write to the content folder `/Game/AgentGuideCheck`, which must exist before they run. Use your own folder and names, in a content folder that exists. A new section is five seconds long, and the frame numbers in the scripts fit into that at any common display rate.

Read only the sections needed for the current operation. `animgenoffline_agent.guide(name)` returns one piece by name: a section, a part (a `###` heading), one recipe by its id with the text around it, such as `guide("pose_mid_walk")`, or a function name or part of one, such as `guide("remove_target_keys")`, which returns the paragraph that documents it and the recipes that call it. A section or part longer than 12000 characters comes as an index of its parts and recipes, and `guide(name, full=True)` returns all of it. `guide("")` returns this overview with the recipe ids of every section. End the script with the call, because a printed result is not returned. The sections:

- [Python request rules](#python-request-rules): how the Python tool runs a script, what it returns, waiting, transactions.
- [Conventions](#conventions): frames and frame ranges, units, facing yaw, spaces, JSON results, errors, warnings.
- [Direct tool calls](#direct-tool-calls): tool names and argument encoding without Python.
- [Workflow tools](#workflow-tools): preflight, create_animation, verify_animation, read_guide and the importable module.
- [Quick start](#quick-start): create, generate and verify with the native API in one script.
- [Characters](#characters): open or create a level sequence, bind a character to it with every option, describe it, remove it, add a track to an actor that is already bound and remove it again, Control Rig, retargeters.
- [Character favorites](#character-favorites): list, create, update, rename, duplicate, thumbnail, source control, remove.
- [Sections and ranges](#sections-and-ranges): read a section completely, set its duration, move it.
- [Section options and auto key channels](#section-options-and-auto-key-channels): options that are no generation input.
- [Generator properties and discovery](#generator-properties-and-discovery): list generators, find their skill and guide, read and set properties, swap the generator.
- [Anim descriptions](#anim-descriptions): the text prompt of a section, as one text or keyed over time.
- [Movement](#movement): the shortest call for each ask, trajectory generators for a straight line, a circle and a turn in place, turning and its limits, routes through world points, a route in parts, target transforms.
- [Target poses and end effector targets](#target-poses-and-end-effector-targets): create, shape, aim, copy, move, recapture, remove, capture from the generated pose, Control Rig keys.
- [Generating and waiting](#generating-and-waiting): start, wait, join a long job, cancel, clear.
- [Status and stages](#status-and-stages): what a job is doing right now, warnings with codes.
- [Caching and force](#caching-and-force): when a section regenerates.
- [Verifying motion numerically](#verifying-motion-numerically): distance, speed, heading, pose differences, target errors.
- [Variations](#variations): several results per generation.
- [Export](#export): full, range, all variations, batch.
- [Looping animations](#looping-animations): equal first and last pose, export of one cycle.
- [Batch import](#batch-import): one character per animation sequence.
- [Settings and Live Updates](#settings-and-live-updates): read and change settings.
- [Workers](#workers): inference worker state, model state and memory.
- [Undo](#undo): what one undo step covers.
- [Troubleshooting](#troubleshooting): symptoms, causes and fixes.
- [UI buttons and their functions](#ui-buttons-and-their-functions): the function a script calls for each button, such as the capture button and the view or edit mode button.
- [Automatic editor behavior](#automatic-editor-behavior): what the UI does on its own that a script must know.
- [Housekeeping](#housekeeping): assets, saving, content folders, cleanup.

## Python request rules

- Each call runs in a fresh namespace. `unreal`, `asyncio` and `call_tool` are already there. Put every other import at the top level of the script. An import inside a block or function, a star import, `time.sleep`, blocking `subprocess` calls and blocking network calls reject the whole script before anything runs.
- The call returns the value of the final expression: a string as it is, anything else as JSON with Unreal objects as paths, structs as objects and enums as names. `print` goes to the Output Log under LogPython, not to the result, so a script that only prints returns an empty result. End every script with the value you want back.
- Top level `await` works. Wait with `await asyncio.sleep(seconds)`. The two generate functions are awaited directly: `report = json.loads(await scripting.generate_animations_async([section]))`.
- A script without a top level `await` runs inside one undo transaction named Execute Python script. A script with a top level `await` runs without it, so every subsystem call is its own undo step.
- Functions, lambdas and comprehensions see the variables of the script.
- Keep one call below the timeout of the calling client. Generation waits take a wait limit for that, see [Generating and waiting](#generating-and-waiting).
- Nothing carries over between calls except editor state. Carry a section as its path string and get the object back with `unreal.find_object(None, section_path)`, or with `scripting.get_generated_animation_sections(sequence)`.
- `await call_tool(full_tool_name, **arguments)` calls any registered tool from a script and returns its return value. Pass Unreal objects, classes and structs as they are, enums as values or by name. Object results come back as `{"refPath": path}`.
- The native API is one editor subsystem. Functions that return `str` return JSON text. Always get the subsystem with `unreal.get_editor_subsystem`.

<!-- recipe: probe -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
classes = json.loads(scripting.list_pose_generator_classes())
{"subsystem": scripting.get_path_name(),
 "pose_generators": [entry["display_name"] for entry in classes["pose_generator_classes"]],
 "live_updates": scripting.is_live_update_enabled()}
```

Every function of the subsystem with its exact Python signature, plus the enum values, in one call:

<!-- recipe: capabilities -->
```python
import animgenoffline_agent

animgenoffline_agent.capabilities()
```

## Conventions

- Frames are display rate frame numbers of the sequence, as Sequencer shows them. Every result that states a range has `start_frame`, `last_frame` (the last frame inside the range) and `end_frame_exclusive`. A five second section at 30 fps from frame 0 has `start_frame` 0, `last_frame` 149 and `end_frame_exclusive` 150. Use these three. `end_frame` is kept for older scripts and means the exclusive end in section results and the last frame in reads of the generated animation. A frame a function takes must lie from `start_frame` to `last_frame`. The reads of the generated animation, `get_generated_motion_summary`, `get_generated_pose_difference` and `get_generated_bone_transforms`, also take the `end_frame_exclusive` of the section, right after the last generated frame, and read it as the last generated frame. A frame inside the animation is read as given, so a window for a segment or any part inside the section ends at its `last_frame`, not at its `end_frame_exclusive`. In a read of the generated animation `last_frame` is the display position of the last generated frame, a fraction when the model rate and the display rate differ, so take whole frames from a section result such as `describe_section` or `get_targets`.
- Units are centimeters, degrees and seconds. Locations and rotations are world space unless a function says otherwise. Speeds are centimeters per second: 138.889 is 5 km/h walking, 250 is 9 km/h jogging.
- `facing_yaw` is the world yaw of the direction the character faces: 0 is world +X, 90 is world +Y, 180 is world -X, -90 is world -Y. A positive yaw change turns clockwise seen from above, which is a turn to the right. The forward direction on the ground is `(cos(facing_yaw), sin(facing_yaw))` and the right direction is `(-sin(facing_yaw), cos(facing_yaw))`.
- An unrotated character faces along the facing axis of its pose generator, `facing_axis` in `describe_section` and `get_targets`. Do not assume it is +X.
- Character space, used for pose offsets and directions: X forward where the hips face, Y to the right of the character, Z up.
- JSON results use snake_case keys. Locations are `{"x", "y", "z"}`, rotations `{"pitch", "yaw", "roll"}`, object references are path strings or null. Enum values are names.
- In Python build rotators with keywords, `unreal.Rotator(pitch=0, yaw=90, roll=0)`, because the positional order is roll, pitch, yaw.
- Array arguments have no default. Pass `[]`.
- Invalid input raises a script error, in Python an exception whose text reads `AnimGenOfflineScriptingSubsystem: FunctionName: what was wrong and what to do`. A call that raises changes nothing. Two exceptions: a section that cannot generate does not raise, see the report in [Generating and waiting](#generating-and-waiting), and the generate functions deliver bad input as the error of the awaited result.
- A call that fails after it started to change things undoes itself, and its error ends with "The call was undone, so nothing changed". Inside a transaction the script opened with `unreal.ScopedEditorTransaction` it cannot do that: the error then says that what it changed stays in that transaction, which the script can undo.
- A function that needs a generated animation raises one error when there is none: "the section has no generated animation. Call GenerateAnimationsAsync with the section first, has_animation in GetGenerationStatus tells whether one exists".
- Warnings are `{"code", "message", "blocks_generation", "channel", "num_keys"}`. Test the `code`, see [Status and stages](#status-and-stages).
- JSON that sets values (properties, settings, options) is strict: an unknown name, a fraction for a whole number, a number outside the type, an array for a single value, a path that names no asset of the right class and null for a value that is no reference raise an error. A property its edit condition hides is refused, and the error names the value to send in the same call, such as `Send "Mode": "Duration" in the same call`. A number outside the range of its property is clamped, and the result lists it in `clamped` as `[{"property", "requested", "applied"}]`, `[]` when nothing was clamped. Read `clamped` after every such call. The result of the matching read passes back unchanged.
- Edits that can change whether a section generates return the section status warnings in `warnings`: `set_pose_generator_properties`, `set_section_range`, `set_section_duration`, the three anim description functions and every target function that returns the targets. No status call is needed after them.
- Every edit of a sequence through the subsystem is one undoable transaction that is closed when the call returns, and marks the section outdated, except trajectory generator settings, export settings, section options, auto key channels and `apply_target_pose_to_control_rig`. Undoing or redoing one of those, other than the auto key channels, is an edit for the editor, as undo of a details panel edit is, so it can mark the section outdated. Settings and character favorites are saved to disk when they change and are not undoable, except a favorite thumbnail capture. Nothing else is saved.
- Functions open the level sequence of their section in the level editor Sequencer when they need it, which replaces the sequence that was open. That is refused while the open sequence generates. Work on one level sequence at a time.

## Direct tool calls

Every subsystem function is also a tool named `AnimGenOffline.AnimGenOfflineScriptingSubsystem.<FunctionName>`. Argument names are the C++ names in camelCase, and booleans keep their `b`: `section`, `sequence`, `skeletalMesh`, `poseGeneratorClass`, `createSpline`, `bUseFKControls`, `propertiesJson`, `worldPoints`, `frames`, `boneNames`, `pinnedBoneNames`, `bForce`, `maxWaitSeconds`, `outputAssetPath`, `bSave`.

- Objects and classes are `{"refPath": "/Game/Folder/Asset.Asset"}` or `null`. A section is the refPath an earlier call returned.
- Enums are names: `"LeftHand"`, `"GeneratedAnimation"`, `"Character"`, `"Disabled"`.
- Vectors are `{"x", "y", "z"}`, rotators `{"pitch", "yaw", "roll"}`, transforms `{"translation": vector, "rotation": rotator, "scale3D": vector}`.
- Scalars with a default are optional. Arrays and structs are always required by the schema, so send `"pinnedBoneNames": []` and `"characterSpaceOffset": {"x": 0, "y": 0, "z": 0}`.
- The result is `{"returnValue": value}`. JSON text results arrive as a string inside it.

One call, as tool name and arguments:

<!-- recipe: mcp_add_character -->
```json
{
  "tool": "AnimGenOffline.AnimGenOfflineScriptingSubsystem.AddCharacter",
  "arguments": {
    "sequence": {"refPath": "/Game/AgentGuideCheck/LS_Guide_QuickStart.LS_Guide_QuickStart"},
    "createSpline": "Disabled",
    "setupControlRig": "Disabled"
  }
}
```

It returns `{"returnValue": {"refPath": "<path of the new section>"}}`. `GenerateAnimationsAsync` with `{"sections": [{"refPath": "<section path>"}], "bForce": false}` answers when the generation is done, with the report as JSON text in `returnValue`.

The workflow tools are named `animgenoffline_toolset.workflows.AnimGenOfflineWorkflowToolset.<tool_name>` and take their arguments in snake_case as listed in [Workflow tools](#workflow-tools).

## Workflow tools

The plugin registers `animgenoffline_toolset.workflows.AnimGenOfflineWorkflowToolset` when the editor has the Toolset Registry, and one skill, `AnimGenOfflineSkill`. The tools only combine subsystem functions and ordinary Unreal Python. Each returns JSON text. The same functions are importable as `animgenoffline_agent` and return dictionaries there.

`preflight(sequence_path="", include_skill_instructions=True)`. Call once before the first task. It returns `ready`, `blockers` (what prevents any generation), `notes`, `pose_generators` with capabilities, `default_pose_generator`, `trajectory_generators`, `favorites`, `live_update_enabled`, `queue`, `workers` and, as a tool, `generator_skills`: one entry per pose generator with `class_path`, `display_name`, `is_default`, `agent_skill`, `agent_skill_exists`, `agent_guide`, `agent_guide_exists` and, when the skill exists, its `instructions` or a `skill_error`. With a sequence path it adds `sections` with `state`, `stage`, `can_generate`, `needs_regenerate`, `has_animation` and `warnings` per section. In the module the skills are a separate call, `await animgenoffline_agent.generator_skills()`.

`create_animation(sequence_path, favorite="", skeletal_mesh=None, pose_generator_class_path="", duration_seconds=0.0, frames_per_second=0.0, movement_source="GeneratedAnimation", generator_properties_json="", texts=None, text_frames=None, setup_control_rig=False, generate=True, force=False, max_wait_seconds=480.0, straight_speed=0.0, straight_distance=0.0, trajectory_properties_json="", text_seconds=None)`. Loads or creates the level sequence, adds one new character, sizes the section, sets movement source or a straight path, generator properties and the anim description, generates and waits.

- `sequence_path`: package path of the level sequence. A new one gets `frames_per_second` and a playback range of `duration_seconds`, or the project values where they are zero. An existing one keeps its rate.
- Every call adds a new character. On a sequence that already has Generated Animation sections the report has a note that says so. To work on a character that exists, get its section with `get_generated_animation_sections(sequence, name)`, see `section_by_character`, and remove a character you do not want with `remove_character(section)`. Do not create a character only to read the display rate: `json.loads(scripting.describe_level_sequence(scripting.open_or_create_level_sequence(path)))` reads `display_rate` and the playback range without adding one. It creates the sequence when it does not exist, as `create_animation` would. `frames_per_second` fixes the rate of a new sequence, and `text_seconds` keys texts without frame numbers.
- `favorite`: a favorite name or id. A favorite brings its own mesh and pose generator, so it excludes `skeletal_mesh`. `pose_generator_class_path` (a `class_path` or display name of `preflight`) next to it is accepted only when it names the generator of the favorite, otherwise the call raises with the mesh of the favorite. For that character with another generator pass the mesh of the favorite as `skeletal_mesh` together with `pose_generator_class_path`, see `favorite_by_mesh_name`, or call `set_pose_generator` on the new section. In the module `skeletal_mesh` takes a mesh or its asset path, the tool a mesh or `{"refPath": path}`. With none of the three the default pose generator is added on its own generation mesh, which is no character of the project, and a note says so: for a named character pass its favorite and check `skeletal_mesh` of the report. `list_character_favorites()` lists the favorites. `setup_control_rig` adds a Control Rig for a character that is not from a favorite.
- `duration_seconds`: length of the section. Zero keeps the five second default.
- `movement_source`: `GeneratedAnimation` by default in this call, so the generator can move the character, and then no spline is created. This differs from `add_character`, which leaves a new character in `Sequencer` movement, unless it makes neither a spline nor a transform track. `Sequencer` when a path follows with `set_character_path`. Empty keeps what the character has.
- `straight_speed` (cm/s), `straight_distance` (cm): a straight path made with `generate_trajectory` and the Straight Trajectory generator, which switches the section to `Sequencer` movement. Give two of `straight_speed`, `straight_distance` and `duration_seconds`, the third follows: speed and distance resize the section to the time the path takes, speed and duration move at that speed for that time, distance and duration find the speed. `straight_speed` or `straight_distance` alone keeps the section length. From 300 cm/s on, without `generator_properties_json`, a note says that the path is fast: some generators glide there, and their skill names the properties to pass in the same call. With the generator defaults the character walks forward and faces where it goes. Values the generator clamps are listed in `clamped` of `path` and in a note. 1 km/h is 27.778 cm/s.
- `trajectory_properties_json`: more Straight Trajectory properties for that path, as in [Trajectory generators](#trajectory-generators), such as `{"SpeedProfile": {"DecelerationDuration": 0.5, "HoldDurationAtEnd": 1}}` or `{"Direction": "Right"}` for a strafe. Its values win over the derived ones, `SpeedProfile` members are merged, and the generator defaults apply to the rest. On its own it makes a path with the generator defaults. A path warning `AnimGenOffline.PathFacingOffTravel` becomes a note.
- `generator_properties_json`: JSON object for `set_pose_generator_properties`.
- `texts`, `text_frames`, `text_seconds`: the anim description. One text without a frame is set for the whole section (`set_anim_description`). Several texts need one display rate frame each in `text_frames`, or one time each in `text_seconds`, seconds from the section start that the call turns into frames at the display rate of the sequence, and are keyed (`set_anim_description_keys`). A generator that does not take the shared description, or cannot key it, is refused before anything is created.
- `generate`, `force`, `max_wait_seconds`: as the generate functions. `generate=False` sets everything up and generates nothing, so more inputs such as targets can follow before `generate_animations_async`. A task that only reads values of a section, such as its export settings or generator properties, and names no section to read can create one with `generate=False`.
- The arguments are checked before anything is created, the names in `generator_properties_json` and `trajectory_properties_json` only when they are set. A setup step that fails, such as an unknown property name, removes the character again, and the level sequence too when the call created it, and raises the error.
- Report: `sequence`, `sequence_created`, `section`, `section_path`, `skeletal_mesh` (the mesh of the new character), `character_source` (`favorite`, `skeletal_mesh` or `generator_mesh`), `character`, `start_frame`, `last_frame`, `end_frame_exclusive`, `duration_seconds`, `display_rate`, `movement_source`, `pose_generator` with `properties`, `changed_properties`, `anim_description` (as in `describe_section`), `path` (the result of `generate_trajectory` for a straight path, otherwise null), `warnings` (the status warnings with their codes), `generation` (the report of [Generating and waiting](#generating-and-waiting) or null), `motion` (its `motion_summary` or null, with `step_count` and `motion_warnings`) and `notes`. Read `notes` and `warnings`. Each motion warning, such as `AnimGenOffline.PossibleGlide`, is repeated as a note.
- In the module `section` is the section object, which every subsystem function takes, and `section_path` its path. The Python tool returns the object as its path. The tool returns JSON, where `section` is the path as well.
- In the module two arguments also have older names, `frames_per_second_override` and `generate_animation`, which keep working positionally.

`verify_animation(section, loop_check=False)`, where the section can also be its path. Numerical evidence in one call: `has_animation`, `needs_regenerate`, `can_generate`, `warnings`, `last_result`, `motion` (the result of `get_generated_motion_summary`), `targets` (the result of `get_target_errors`), `path` (the result of `get_path_errors` for a section that follows a Sequencer path, otherwise null with the reason in `path_note`), and with `loop_check` a `loop` entry from `get_generated_pose_difference` between the first and the last frame of the section, with the stride seam speeds `speed_a`, `speed_b` and `speed_difference_percent` (also as `stride_speed_a`, `stride_speed_b` and `stride_speed_difference_percent`) and the edge speeds `edge_window_seconds`, `edge_speed_a`, `edge_speed_b` and `edge_speed_difference_percent`. For a loop inside the section call `get_generated_pose_difference` with the two loop frames instead, see [Looping animations](#looping-animations). Without an animation it returns the state only. Both shapes are in [Verifying motion numerically](#verifying-motion-numerically).

`read_guide(section="", generator="", full=False)`. One piece of this guide by section heading, part heading or recipe id, or the overview with the sections and the recipe ids. A section or part longer than 12000 characters comes as an index of its parts and recipes unless `full` is true. A function name, or part of one, returns the paragraph that documents it and the recipes that call it. A name that matches nothing raises with close names. With a generator class path or display name it reads the guide the plugin of that generator registered, read from `agent_guide_file`. In the module: `animgenoffline_agent.guide(section, generator, full)`.

The module also has `scripting()`, `capabilities()`, `find_section(section_or_path)`, which returns the section for a path and accepts the object itself, `await generate(sections, force=False, max_wait_seconds=540.0)`, which returns the decoded generation report, and two reads of the generated motion, see [Verifying motion numerically](#verifying-motion-numerically):

- `measure_facing(section, start_frame=0, end_frame=0, moving_speed=20.0)`: where the character travels relative to where it faces at every moving frame, for a strafe, a backward walk or a turn over the whole motion.
- `verify_pose_drop(section, key_frame, walk_start_frame=None, walk_end_frame=None)`: the pelvis height at a key frame against its mean height in the motion before the key, for a hip drop or a crouch.
- `key_frames(section, every_seconds=0.0, count=0, fractions=None)`: display rate frames for keys by one rule, with `frames` and the `rule` in words, see `keys_every_seconds`.

`capabilities()` lists these helpers with their signatures in `helpers`.

Preflight as a tool call from a script:

<!-- recipe: workflow_preflight -->
```python
import json

report = json.loads(await call_tool(
    "animgenoffline_toolset.workflows.AnimGenOfflineWorkflowToolset.preflight",
    include_skill_instructions=False))
{"ready": report["ready"], "blockers": report["blockers"], "notes": report["notes"],
 "default_pose_generator": report["default_pose_generator"],
 "generator_skills": report["generator_skills"]}
```

Create, generate and verify in one script:

<!-- recipe: workflow_create -->
```python
import animgenoffline_agent

report = await animgenoffline_agent.create_animation(
    "/Game/AgentGuideCheck/LS_Guide_Workflow", duration_seconds=4.0,
    texts=["a person walks forward"])
section = report["section"]
evidence = animgenoffline_agent.verify_animation(section)
{"section": report["section_path"], "generation": report["generation"]["sections"][0]["status"],
 "motion": report["motion"], "notes": report["notes"], "warnings": report["warnings"],
 "needs_regenerate": evidence["needs_regenerate"], "targets": evidence.get("targets")}
```

A straight path at a speed over a distance, set up without generating. Targets or other inputs can follow before the generation:

<!-- recipe: workflow_straight_path -->
```python
import animgenoffline_agent

report = await animgenoffline_agent.create_animation(
    "/Game/AgentGuideCheck/LS_Guide_Workflow", texts=["a person walks forward"],
    straight_speed=140.0, straight_distance=400.0, generate=False)
{"section": report["section_path"], "movement_source": report["movement_source"],
 "path_length": report["path"]["path_length"], "travel_seconds": report["path"]["travel_seconds"],
 "range": [report["start_frame"], report["end_frame_exclusive"]], "notes": report["notes"]}
```

The same creation as a tool call. `skeletal_mesh` takes an asset or `{"refPath": path}`, the other arguments are plain values:

<!-- recipe: workflow_create_tool -->
```python
import json

report = json.loads(await call_tool(
    "animgenoffline_toolset.workflows.AnimGenOfflineWorkflowToolset.create_animation",
    sequence_path="/Game/AgentGuideCheck/LS_Guide_Workflow", duration_seconds=3.0, generate=False))
{"section": report["section"], "range": [report["start_frame"], report["end_frame_exclusive"]],
 "movement_source": report["movement_source"], "notes": report["notes"]}
```

## Quick start

The native API only, in one script: a level sequence, a character with the default pose generator, a text prompt, a finished generation and the motion numbers.

<!-- recipe: quick_start -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature

# Loads the level sequence when it exists. A new one is unsaved, here with 30 fps and 5 seconds.
sequence = scripting.open_or_create_level_sequence(
    "/Game/AgentGuideCheck/LS_Guide_QuickStart", 30.0, 5.0)

# The returned section is the handle for every other function.
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
description = json.loads(scripting.describe_section(section))

# Without a path the character only travels when the generator moves it.
if description["pose_generator"]["supports_movement_source"]:
    scripting.set_movement_source(
        section, unreal.AnimGenOfflineMovementSource.GENERATED_ANIMATION)

# One text prompt for the whole section, for a generator that takes the shared description.
if description["pose_generator"]["supports_anim_description"]:
    scripting.set_anim_description(section, "a person walks forward")

report = json.loads(await scripting.generate_animations_async([section]))
entry = report["sections"][0]
{"section": section.get_path_name(), "completed": report["completed"],
 "status": entry["status"], "error": entry["error"], "motion": entry["motion_summary"]}
```

`status` is `generated` when a new animation was baked, and `motion` then holds the motion summary. Later scripts get the sections back like this:

<!-- recipe: reacquire -->
```python
scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
[section.get_path_name() for section in scripting.get_generated_animation_sections(sequence)]
```

## Characters

`open_or_create_level_sequence(asset_path, display_rate=0.0, duration_seconds=0.0)` returns the level sequence to work in and never prompts: it loads the asset when it exists, otherwise creates it unsaved, and opens it in Sequencer. Rate and duration only apply to a new sequence, and zero takes what the project gives a new level sequence. A rate is 1 to 240 frames per second, where 23.976, 29.97 and 59.94 mean the exact NTSC rates, and a duration is at most 3600 seconds. Pass a rate when a script counts in frames. A refusal leaves no asset behind. Read only content roots are refused, except `/Temp`, which is allowed for a sequence that is never saved.

`describe_level_sequence(sequence)` returns `{"sequence", "created_by_last_open_or_create", "exists_on_disk", "is_dirty", "is_open_in_sequencer", "display_rate", "display_rate_fraction", "tick_resolution", "start_frame", "end_frame", "duration_seconds"}`. `created_by_last_open_or_create` tells whether the most recent `open_or_create_level_sequence` call created this sequence. `exists_on_disk` false means it was never saved. `start_frame` and `end_frame` are the playback range in display rate frames, `end_frame` is the first frame after it. `display_rate_fraction` is the exact rate, such as `30000/1001`.

<!-- recipe: sequence_describe -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Characters")
described = json.loads(scripting.describe_level_sequence(sequence))
{"created": described["created_by_last_open_or_create"],
 "exists_on_disk": described["exists_on_disk"],
 "display_rate": described["display_rate"],
 "playback_range": [described["start_frame"], described["end_frame"]],
 "sections": [section.get_path_name()
              for section in scripting.get_generated_animation_sections(sequence)]}
```

`add_character(sequence, skeletal_mesh=None, pose_generator_class=None, create_spline=PROJECT_DEFAULT, add_transform_track=PROJECT_DEFAULT, setup_control_rig=PROJECT_DEFAULT, control_rig_asset=None, actor_class=None, main_mesh_component_name="None", use_fk_controls=False, forward_retargeter=None, reverse_retargeter=None)` adds a character through the same code as the Add Character dialog and returns its Generated Animation section. It spawns the character as a spawnable in a new Sequencer folder with a Generated Animation track and one section of five seconds.

- `skeletal_mesh` None means the generation mesh of the pose generator, which is no character of the project. A mesh with another skeleton gets retargeters built automatically, unless `forward_retargeter` and `reverse_retargeter` are passed.
- A character named by a person usually has a favorite: `add_character_from_favorite`, then check `skeletal_mesh` of `describe_character`. To find a mesh, read `skeletal_mesh` of the favorites and `generation_skeletal_mesh` of `list_pose_generator_classes` first, see `favorite_by_mesh_name`. An asset registry search needs the class as `unreal.TopLevelAssetPath("/Script/Engine", "SkeletalMesh")`, not as a text, and an `unreal.ARFilter` with `package_paths` set to the folder that holds the mesh, so that it does not list the whole project.
- `pose_generator_class` None means the default pose generator. Load a class with `unreal.load_class(None, class_path)` and a `class_path` from `list_pose_generator_classes()`. A class that is not registered there is refused.
- `create_spline` (a spline actor the character is attached to, the path it follows in Sequencer movement mode), `add_transform_track` and `setup_control_rig` (a Control Rig track for authoring target poses) are `unreal.AnimGenOfflineCharacterFeature.PROJECT_DEFAULT`, `ENABLED` or `DISABLED`. `PROJECT_DEFAULT` follows the Add Character Defaults of the project settings, which `get_settings()` reports under `editor_settings`. Pass `ENABLED` or `DISABLED` for the same result in every project.
- Rig: `control_rig_asset` names the rig, `use_fk_controls` forces FK bone controls, and either one asks for a rig. Without them the rig is chosen automatically: the rig of the pose generator when the mesh matches it, otherwise the one compatible rig found for the mesh, otherwise FK bone controls. When several rigs fit, the call raises an error, so pass one of the two or `DISABLED`.
- Blueprint source: `actor_class` is the generated class of an Actor Blueprint, for example `unreal.load_class(None, "/Game/Characters/BP_Hero.BP_Hero_C")`. It excludes `skeletal_mesh`. `main_mesh_component_name` names the skeletal mesh component to animate, by name or component path. It is required when the Blueprint has more than one candidate, and the error lists the candidates.
- Unlike the dialog it does not move the viewport camera and does not remember the settings as the last used ones.
- The character owns its actor: `remove_character` destroys the actor with it.

`add_character_from_favorite(sequence, favorite_name_or_id)` adds the character of a favorite exactly as choosing it in the dialog does, see [Character favorites](#character-favorites).

`describe_character(section)` returns `{"sequence", "section", "binding_guid", "binding_name", "actor", "actor_label", "actor_class", "skeletal_mesh", "main_mesh", "spline_actor", "spline_binding_guid", "has_transform_track", "control_rig_track", "control_rig_class", "is_managed_rig", "is_editing", "forward_retargeter", "reverse_retargeter", "source_favorite_id", "track_classes", "transform_tracks": [{"path", "role", "is_muted"}], "owns_actor", "volatile_fields"}`. `volatile_fields` names the fields that change between two reads without an edit, `actor` and `spline_actor`: Sequencer gives a spawned actor a new object name whenever it spawns it again, so leave them out when two reads are compared. `actor` and `spline_actor` are the actors currently spawned in the editor world, or null. For a character whose actor the plugin spawns (`owns_actor` true), `actor_label` is the binding name from the moment the character is added and stays so when Sequencer spawns the actor again. A character of a sequence made before that rule relabels once when it next spawns, and an actor of the level keeps its own label. Reading it changes nothing. `control_rig_class` is `/Script/ControlRig.FKControlRig` for FK bone controls. `owns_actor` is true for a character that `add_character` or the dialog made, and false when the actor was there before the generated animation. `transform_tracks` lists the transform tracks of the binding with their `role`, `authored`, `generated` or `transform`. In `GeneratedAnimation` movement a generation keys its root motion on a second, `generated` transform track and mutes the `authored` one (`is_muted` true), so two transform tracks on such a character are by design.

`remove_character(section, remove_spline=True)` removes the character like Delete Selected, after canceling its generations, in one undo step. What goes depends on who made the actor, and `removed_scope` in the result says which case it was:

- `character`: `add_character` or the dialog made the actor (`owns_actor` true). The binding goes with every track and section, the actor is destroyed, and so are its spline, unless another character uses it, and its empty folder.
- `track` or `section`: the actor was there before the generated animation (`owns_actor` false). Only the section goes, and with its last section the Generated Animation track and the tracks that track made. The actor, its binding, its own transform track, the spline and the folder stay. `section` means the track holds more sections or is an Animation Mixer track.
- Result: `{"sequence", "removed_scope", "removed_bindings", "removed_actor", "removed_actor_label", "removed_spline", "spline_kept_for_other_characters", "removed_folder", "num_removed_sections"}`. For the scopes `track` and `section` it also has `removed_section`, `removed_track`, `binding_guid`, `binding_name`, `kept_actor` and `kept_actor_label`, and `removed_actor` is null. Do not use the section afterwards.
- A sequence that was saved before this ownership rule existed can hold a track that was added to an actor of the user and still owns it, so `remove_character` destroys that actor. In a sequence you did not create, read `owns_actor` first, or call `remove_generated_animation_track`, which never touches the actor.

`add_generated_animation_track(sequence, binding, pose_generator_class=None)` adds a Generated Animation track with a five second section to a binding that already exists in the sequence, for an actor that is already bound in Sequencer, and returns the section. `binding` is the binding guid as text (`binding_guid` of `describe_character`, or `binding.get_id().to_string()` of the Sequencer scripting API) or the display name of the binding. The section gets the given generator, or the default one. It does not own the actor, unless a character of that binding already does. A call that cannot give the section its generator undoes itself and raises.

`remove_generated_animation_track(section)` is the inverse: it removes only the generated animation of a section, whoever owns the actor. The section goes, and with its last section the track and the tracks it made. It returns `{"sequence", "removed_scope", "removed_section", "removed_track", "binding_guid", "binding_name", "kept_actor", "kept_actor_label", "num_removed_sections"}` with the scope `track` or `section`. One undo step.

An explicit mesh and generator class with FK bone controls, read back and removed again. The mesh here is the generation mesh of the default generator, replace it with your character mesh:

<!-- recipe: character_explicit -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Characters")
classes = json.loads(scripting.list_pose_generator_classes())["pose_generator_classes"]
default = [entry for entry in classes if entry["is_default"]][0]
section = scripting.add_character(
    sequence, unreal.load_asset(default["generation_skeletal_mesh"]),
    unreal.load_class(None, default["class_path"]), feature.ENABLED, feature.ENABLED,
    use_fk_controls=True)
character = json.loads(scripting.describe_character(section))
description = json.loads(scripting.describe_section(section))
removed = json.loads(scripting.remove_character(section))
{"control_rig_class": character["control_rig_class"], "spline_actor": character["spline_actor"],
 "owns_actor": character["owns_actor"],
 "needs_retargeting": description["retargeters"]["needs_retargeting"],
 "removed_scope": removed["removed_scope"], "removed_bindings": len(removed["removed_bindings"]),
 "removed_spline": removed["removed_spline"]}
```

A Blueprint character. The class and its main mesh come from the first Blueprint favorite of the project here, pass your own Actor Blueprint class instead:

<!-- recipe: character_blueprint -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Characters")
favorites = json.loads(scripting.list_character_favorites())["favorites"]
blueprints = [entry for entry in favorites
              if entry["source"] == "actor_blueprint" and entry["is_complete"]]
result = "this project has no complete Blueprint favorite"
if blueprints:
    section = scripting.add_character(
        sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED,
        actor_class=unreal.load_class(None, blueprints[0]["actor_class"]),
        main_mesh_component_name=blueprints[0]["main_mesh"] or "None")
    character = json.loads(scripting.describe_character(section))
    result = {"actor_class": character["actor_class"], "main_mesh": character["main_mesh"],
              "skeletal_mesh": character["skeletal_mesh"],
              "removed": json.loads(scripting.remove_character(section))["removed_actor_label"]}
result
```

Generated animation on an actor that is already in the level, and off again. The script spawns a skeletal mesh actor to stand in for that actor and binds it with plain Sequencer scripting, which an actor that is already bound does not need. It destroys the stand in at the end:

<!-- recipe: track_on_level_actor -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Characters")
classes = json.loads(scripting.list_pose_generator_classes())["pose_generator_classes"]
default = [entry for entry in classes if entry["is_default"]][0]

# Stands in for an actor of the level that Sequencer possesses.
actor = actors.spawn_actor_from_class(unreal.SkeletalMeshActor, unreal.Vector(300, 0, 0))
actor.skeletal_mesh_component.set_skeletal_mesh_asset(
    unreal.load_asset(default["generation_skeletal_mesh"]))
binding = sequence.add_possessable(actor)
unreal.LevelSequenceEditorBlueprintLibrary.refresh_current_level_sequence()
await asyncio.sleep(0.5)

section = scripting.add_generated_animation_track(sequence, binding.get_id().to_string())
character = json.loads(scripting.describe_character(section))
removed = json.loads(scripting.remove_generated_animation_track(section))
actors.destroy_actor(actor)
{"owns_actor": character["owns_actor"], "track_classes": character["track_classes"],
 "removed_scope": removed["removed_scope"], "kept_actor_label": removed["kept_actor_label"],
 "num_removed_sections": removed["num_removed_sections"]}
```

Control Rig. `setup_control_rig(section, control_rig_asset=None, use_fk_controls=False)` adds the authoring rig later and does nothing when the character already has it. `set_character_editing(section, True)` switches to edit mode, where the Control Rig drives the character so poses can be authored and keyed. View mode shows the generated animation. `is_character_editing(section)` reads the mode and is false for a character without a rig. A finished generation switches the character to view mode. How the rig and scripted poses work together is in [Target poses and end effector targets](#target-poses-and-end-effector-targets).

<!-- recipe: control_rig_modes -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Characters")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
scripting.setup_control_rig(section, use_fk_controls=True)
before = scripting.is_character_editing(section)
scripting.set_character_editing(section, True)
during = scripting.is_character_editing(section)
scripting.set_character_editing(section, False)
character = json.loads(scripting.describe_character(section))
{"before": before, "during": during, "after": character["is_editing"],
 "control_rig_class": character["control_rig_class"]}
```

### Retargeters

`describe_section(section)["retargeters"]` is `{"forward", "reverse", "forward_is_automatic", "reverse_is_automatic", "needs_retargeting", "error"}`. `needs_retargeting` tells whether the character skeleton differs from the skeleton of the generator. The forward retargeter brings the generated animation onto the character, the reverse one brings authored targets back. `set_retargeters(section, forward_retargeter, reverse_retargeter)` assigns IK Retargeter assets, None means automatic. `create_retargeter_assets(section, folder_path)` turns the automatic ones into unsaved, editable IK Rig and IK Retargeter assets in that content folder, assigns them and returns the retargeters object. It only applies to a character that needs retargeting: it refuses a character on the skeleton of the generator, such as one added without a mesh, so add the character from a mesh or favorite with another skeleton first and check `needs_retargeting`. It turns every direction that is still automatic into assets and assigns them, so after one call both the forward and the reverse retargeter are set: to keep only one, assign it with `set_retargeters(section, forward, None)`, where None is the automatic one. With both directions assigned it raises, and `set_retargeters(section, None, None)` starts over.

## Character favorites

A favorite is a saved character configuration: mesh or Actor Blueprint, pose generator, Control Rig, retargeters and the spline and transform track options. Favorites are asset files under `/Game/AnimGenOffline/CharacterFavorites`. Every change is saved to disk at once and is no undo step, except a thumbnail capture. Plugins ship default favorites. Changing one saves a project override of it, and removing that override brings the default back.

Source control: a favorite file that source control tracks is checked out by a change and opened for delete by a removal, as in the editor. Each result says what happened in `source_control_action`: `none`, `checked_out`, `marked_for_add`, `opened_for_delete` or `reverted_add`. Nothing ever submits, and marking for add happens only on request.

- `list_character_favorites()` returns `{"favorites": [...], "load_warning"}`. One favorite: `{"id", "name", "is_plugin_default", "overrides_plugin_default", "is_complete", "incomplete_reason", "source" ("skeletal_mesh" or "actor_blueprint"), "skeletal_mesh", "actor_class", "main_mesh", "pose_generator_class", "pose_generator_display_name", "create_spline", "add_transform_track", "setup_control_rig", "rig_selection" ("auto", "fk", "explicit" or "legacy"), "control_rig", "forward_retargeter", "reverse_retargeter", "asset_path"}`. An incomplete favorite cannot be added, `incomplete_reason` says what is missing.
- `add_character_from_favorite(sequence, favorite_name_or_id)` adds its character and notes the favorite as used, as the dialog does. Names are compared without case. A Blueprint favorite with several candidate meshes and no stored main mesh raises an error that lists them: store one with `update_character_favorite(name, '{"main_mesh": "<component>"}')`.
- `create_character_favorite(name, skeletal_mesh=None, pose_generator_class=None, create_spline=True, add_transform_track=True, setup_control_rig=False, control_rig_asset=None, actor_class=None, main_mesh_component_name="None", use_fk_controls=False, forward_retargeter=None, reverse_retargeter=None, add_to_source_control=False)` saves a new favorite and returns its id. The options mean what they mean in `add_character`, as plain booleans. A rig asset or FK turns the rig on. A name that another favorite or a plugin default has is refused before anything is saved.
- `update_character_favorite(name_or_id, settings_json)` changes only the settings the JSON object names, with the keys the list reports: `skeletal_mesh`, `actor_class`, `main_mesh`, `pose_generator_class`, `create_spline`, `add_transform_track`, `setup_control_rig`, `rig_selection`, `control_rig`, `forward_retargeter`, `reverse_retargeter`. It returns the favorite as listed plus `source_control_action`. A new `pose_generator_class` clears both retargeters and resets the mesh and an explicit rig, as picking a generator in the dialog does. Updating a plugin default saves a project override of it.
- `rename_character_favorite(name_or_id, new_name)` keeps the id and returns the favorite as listed plus `source_control_action`.
- `duplicate_character_favorite(name_or_id, new_name="", add_to_source_control=False)` copies a favorite with its thumbnail and returns the id of the copy. An empty name takes the first free one of Copy, Copy 2 and so on.
- `capture_character_favorite_thumbnail(name_or_id)` captures the active level viewport as the thumbnail of a project favorite and returns the favorite as listed plus `source_control_action`. It is one undo step. Frame the character in the viewport first. A plugin default is refused: duplicate it and capture for the copy.
- `add_character_favorite_to_source_control(name_or_id)` marks the asset file for add and returns `{"id", "name", "file", "source_control_action"}`. It never submits. It raises when source control is off or the file is already added or tracked.
- `remove_character_favorite(name_or_id)` deletes the favorite and its file and returns `{"id", "name", "file", "restored_plugin_default", "source_control_action"}`, or an empty string when none matches, so `if scripting.remove_character_favorite(name):` works. On a plugin default with a project override it deletes the override and `restored_plugin_default` is true. A plugin default without one raises. Characters already added from the favorite are not affected.

<!-- recipe: favorites_list -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
favorites = json.loads(scripting.list_character_favorites())["favorites"]
[{"id": entry["id"], "name": entry["name"], "source": entry["source"],
  "is_complete": entry["is_complete"], "pose_generator": entry["pose_generator_display_name"],
  "rig_selection": entry["rig_selection"]} for entry in favorites]
```

Add a character from the first complete favorite:

<!-- recipe: character_from_favorite -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Characters")
favorites = json.loads(scripting.list_character_favorites())["favorites"]
favorite = [entry for entry in favorites if entry["is_complete"]][0]
section = scripting.add_character_from_favorite(sequence, favorite["name"])
character = json.loads(scripting.describe_character(section))
{"favorite": favorite["name"], "section": section.get_path_name(),
 "skeletal_mesh": character["skeletal_mesh"], "spline_actor": character["spline_actor"],
 "control_rig_class": character["control_rig_class"],
 "source_favorite_id": character["source_favorite_id"]}
```

A character by part of its mesh name, from the favorites, with the mesh checked afterwards. Replace `name_part` with the name you were given:

<!-- recipe: favorite_by_mesh_name -->
```python
import json

name_part = "hero".lower()

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Characters")
favorites = json.loads(scripting.list_character_favorites())["favorites"]
matches = [entry for entry in favorites if entry["is_complete"]
           and name_part in "%s %s" % (entry["name"].lower(), str(entry["skeletal_mesh"]).lower())]
result = {"matches": [[entry["name"], entry["skeletal_mesh"]] for entry in matches]}
if len(matches) == 1:
    section = scripting.add_character_from_favorite(sequence, matches[0]["id"])
    character = json.loads(scripting.describe_character(section))
    result.update({"section": section.get_path_name(), "skeletal_mesh": character["skeletal_mesh"],
                   "mesh_matches": name_part in str(character["skeletal_mesh"]).lower()})
result
```

No match or several: ask, or read the names in `matches`. Create, update, rename, duplicate and remove. The script removes what it created:

<!-- recipe: favorites_manage -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
favorite_id = str(scripting.create_character_favorite("Guide Temporary Favorite"))
updated = json.loads(scripting.update_character_favorite(
    favorite_id, json.dumps({"create_spline": False, "rig_selection": "fk"})))
renamed = json.loads(scripting.rename_character_favorite(favorite_id, "Guide Renamed Favorite"))
copy_id = str(scripting.duplicate_character_favorite(favorite_id))
names = [entry["name"] for entry in json.loads(scripting.list_character_favorites())["favorites"]]
removed = [json.loads(scripting.remove_character_favorite(identifier))["name"]
           for identifier in (copy_id, favorite_id)]
{"create_spline": updated["create_spline"], "setup_control_rig": updated["setup_control_rig"],
 "rig_selection": updated["rig_selection"], "update_action": updated["source_control_action"],
 "renamed": renamed["name"], "copy_listed": "Guide Renamed Favorite Copy" in names,
 "removed": removed, "removed_again": scripting.remove_character_favorite(favorite_id)}
```

## Sections and ranges

`get_generated_animation_sections(sequence, character="")` returns the sections of a level sequence, on generator tracks and animation mixer tracks, in the order their tracks were added in this editor session, the sections of one track by start frame. After a reload a new track can sort before older ones, and generator and animation mixer tracks are numbered apart, so pick the section of a character through the character, never by its index. `character` keeps only the sections of one character, given by its binding guid or its binding display name, which is `character` of `describe_section` and of every generation report entry. A name that matches no character raises and lists the names, and so does a display name that several bindings share: then pass the `binding_guid`. See `section_by_character`. `describe_section(section)` returns everything about one section:

```text
{"section", "sequence", "binding_guid", "actor", "actor_label", "skeletal_mesh",
 "start_frame", "last_frame", "end_frame_exclusive", "end_frame", "duration_seconds",
 "display_rate", "model_frame_rate", "num_model_frames",
 "movement_source": "Sequencer|GeneratedAnimation|None",
 "character", "track",
 "pose_generator": {"class", "class_path", "display_name", "properties": {"PropertyName": value},
     "supports_target_poses", "supports_end_effectors", "supports_movement_source",
     "supports_quality_levels", "uses_target_transforms", "supports_anim_description",
     "supports_anim_description_keys", "generation_skeletal_mesh",
     "facing_axis": {"x", "y", "z"}, "variation_count_property", "variation_count",
     "seed_property", "seed"} or null,
 "anim_description": the result of get_anim_description without section and warnings, or null,
 "trajectory_generator": {"class", "class_path", "display_name", "properties"} or null,
 "pending_character_mesh": path or null,
 "channels": [{"name", "display_name", "enabled", "type": "trigger|string|float|<type name>",
     "num_keys", "key_frames", and for string channels "values"}],
 "auto_key_channels": [{"id", "display_name", "enabled"}],
 "retargeters": {...}, "export": {"include_in_batch_export", "start_at_origin", "output_asset",
     "output_asset_path", "output_asset_name", "can_export"},
 "options": {"auto_generate_on_change", "show_foot_contacts", "show_retarget_debug",
     "mixed_animation_priority", "mixed_animation_target"},
 "targets": {"num_pose_keys", "pose_key_frames", "num_transform_keys", "transform_key_frames"},
 "generation": the status of "Status and stages" plus "is_generating",
 "source_favorite_id", "has_control_rig", "is_editing",
 "held_anim_description": {"text", "num_keys"} or null, "volatile_fields": [names]}
```

`channels` is a list of objects, one per channel, not a map. `anim_description` is null while the section has no pose generator, and `held_anim_description` then shows the text and the number of keys it holds for the next generator, null otherwise. `volatile_fields` lists the fields that change between two reads without an edit, `actor`, `generation.state`, `generation.stage`, `generation.progress`, `generation.is_generating` and `generation.last_result.seconds_ago`: leave them out when two reads are compared. `get_generated_animation_sections` and `batch_import_anim_trajectories` return a Python list of section objects, `describe_section` and every other function that returns `str` return JSON text to decode. A section has no editor properties for these values, read them here. `display_rate` is frames per second as a number. `model_frame_rate` is the rate the pose generator produces, and target keys snap to that grid. `pending_character_mesh` is null unless the character mesh cannot play what the generator makes, see [Generator properties and discovery](#generator-properties-and-discovery).

Continues `quick_start`:

<!-- recipe: describe_section -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
section = scripting.get_generated_animation_sections(sequence)[0]
description = json.loads(scripting.describe_section(section))
{"range": [description["start_frame"], description["last_frame"],
           description["end_frame_exclusive"]],
 "display_rate": description["display_rate"], "model_frame_rate": description["model_frame_rate"],
 "movement_source": description["movement_source"],
 "generator": description["pose_generator"]["display_name"],
 "channels": [[channel["name"], channel["type"], channel["num_keys"]]
              for channel in description["channels"]],
 "has_animation": description["generation"]["has_animation"],
 "needs_regenerate": description["generation"]["needs_regenerate"],
 "warnings": description["generation"]["warnings"]}
```

The sections of one character, and a forced generation of those only. The script lists the characters of the sequence by their `character` name, takes the sections of the wanted one with the `character` argument and generates them with `force`, so every other section keeps its animation and its `needs_regenerate`. Set `wanted` to the name of the character, `character` of `describe_section` or of a generation report. Continues `quick_start`:

<!-- recipe: section_by_character -->
```python
import json

wanted = "Character"

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
names = sorted({json.loads(scripting.describe_section(section))["character"]
                for section in scripting.get_generated_animation_sections(sequence)})
result = {"characters": names}
if wanted in names:
    chosen = scripting.get_generated_animation_sections(sequence, wanted)
    report = json.loads(await scripting.generate_animations_async(chosen, True))
    result["generated"] = [[entry["character"], entry["track"], entry["status"]]
                           for entry in report["sections"]]
result
```

The report lists only the sections of that character, each with status `generated`. To pick by actor label or mesh instead, read `actor_label` and `skeletal_mesh` of `describe_character` for each section.

`set_section_duration(section, duration_seconds)` sets the length of a section in seconds and keeps its start, in one call, without reading the start frame or the display rate first. `set_section_range(section, start_frame, end_frame)` moves and resizes a section like dragging it in Sequencer, with an exclusive `end_frame`. Both return `{"section", "changed", "start_frame", "end_frame", "last_frame", "end_frame_exclusive", "duration_seconds", "moved_frames", "path_moved", "path_shared", "num_model_frames", "needs_regenerate", "warning", "warnings"}`, where `warnings` are the section status warnings after the change.

- When the start changes, description keys and target keys with their stored targets move with it by the same number of frames, and so does a spline path that only this section uses (`path_moved` true), with the keys of its turns on the spot. A path that another section or another attachment shares stays where it is, and `path_shared` is true.
- A change of the length alone leaves the path as it is. A section made longer is not on its path behind the old end: call `set_character_path` again for a path that fits.
- A range that would leave a target key outside is refused with an error that lists the frames. Remove or move those keys first.
- A section may be at most one hour long and must hold at least one frame of the pose generator. `set_character_path` with a speed and `generate_trajectory` resize the section themselves.

`add_section(section, start_frame, end_frame, pose_generator_class=None)` adds another Generated Animation section for the character of `section`, on the same track, from `start_frame` up to but without `end_frame`, and returns it. Use it for a route in parts, such as walk, stop and turn, walk on: each part has its own path, description and targets and is generated like any section. The new section gets a fresh generator of the class (None takes the class of `section`) with default properties and the retargeters of `section`, and nothing else: no description, no targets, no path. A range that overlaps any section of the character is refused with the list of the sections it overlaps. A section may start at the end frame of the one before it. One undo step.
- Do not move or resize a section with plain Sequencer scripting such as `section.set_range`: that leaves the section marked up to date and the path behind.

A duration in seconds, then a move of the whole section by one second:

<!-- recipe: section_range -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Sections")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
resized = json.loads(scripting.set_section_duration(section, 3.0))
shift = resized["end_frame_exclusive"] - resized["start_frame"]
moved = json.loads(scripting.set_section_range(
    section, resized["start_frame"] + shift // 3, resized["end_frame_exclusive"] + shift // 3))
{"duration_seconds": resized["duration_seconds"],
 "resized": [resized["start_frame"], resized["end_frame_exclusive"]],
 "moved": [moved["start_frame"], moved["end_frame_exclusive"]],
 "moved_frames": moved["moved_frames"], "path_moved": moved["path_moved"],
 "path_shared": moved["path_shared"]}
```

The playback range of the sequence is ordinary Sequencer scripting, `sequence.set_playback_start(frame)` and `sequence.set_playback_end(frame)`. Generation uses the section range, not the playback range.

## Section options and auto key channels

`set_section_options(section, options_json)` changes the options the JSON object names and returns all of them. They are no generation input, so the section stays up to date. Undoing the call is an edit for the editor and can mark the section outdated.

- `auto_generate_on_change`: whether Live Updates may regenerate this section in the background when an input changes. Plain Python cannot reach this one.
- `show_foot_contacts`, `show_retarget_debug`: viewport drawing after a generation.
- `mixed_animation_priority` (a whole number) and `mixed_animation_target` (an object with `_structType` and the members of that struct): the priority and target of the section inside an Animation Mixer track. Members without `_structType` are refused while the target holds no struct that has them.

`set_auto_key_channels(section, channel_ids)` chooses which pose target channels get a key automatically when a person poses a rig control in edit mode or presses the capture button. After the call exactly the listed ids are on. The ids are in `auto_key_channels` of `describe_section`: `FullBody`, `LeftHand`, `RightHand`, `LeftFoot`, `RightFoot`, `Hips`, and whatever the generator adds. It is stored on the track, returns `{"section", "changed", "auto_key_channels"}` and does not change what the scripting functions key.

<!-- recipe: section_options -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Sections")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
options = json.loads(scripting.set_section_options(
    section, json.dumps({"auto_generate_on_change": False, "show_foot_contacts": False})))
channels = json.loads(scripting.set_auto_key_channels(section, ["FullBody", "LeftHand"]))
{"options": options,
 "auto_key_ids": [entry["id"] for entry in channels["auto_key_channels"] if entry["enabled"]],
 "described_options": json.loads(scripting.describe_section(section))["options"]}
```

## Generator properties and discovery

`list_pose_generator_classes()` returns `{"pose_generator_classes": [{"class_path", "display_name", "is_default", "priority", "generation_skeletal_mesh", "control_rig", "supports_target_poses", "supports_end_effectors", "supports_movement_source", "supports_quality_levels", "supports_anim_description", "supports_anim_description_keys", "default_anim_description", "model_frame_rate", "agent_skill", "agent_skill_exists", "agent_guide", "agent_guide_exists", "agent_guide_file", "variation_count_property", "variation_count", "seed_property", "seed", "strengths", "recommended_max_duration_seconds", "follows_path", "can_strafe"}], "trajectory_generator_classes": [{"class_path", "display_name"}]}`. The `supports` flags say which sections of this guide apply to a generator.

Choosing a generator when a task names none: take the default (`is_default`) unless the task needs what it lacks. Each entry, and `pose_generator` of `describe_section`, carries what its plugin says for this choice: `strengths`, one line on what it does well and cannot do (empty when the plugin says nothing), `recommended_max_duration_seconds`, the longest stretch one text should drive before the quality degrades (null when it gives none), and `follows_path` and `can_strafe`, true, false or null when unknown. Target poses or end effector targets need `supports_target_poses` or `supports_end_effectors`, a prompt that changes over time `supports_anim_description_keys`, a Sequencer path `follows_path`, a strafe or a backward walk `can_strafe`, generated travel `supports_movement_source`. A generator that splits long prompt segments on its own, which its `strengths` and skill say, applies the recommended duration per segment, otherwise keep the section within it or split it with `add_section`.

The skill and guide of a generator. `agent_skill` is the path of the agent skill of the plugin that provides the generator, with what is specific to it: its properties, texts, quality, settings and model. `agent_guide` is its guide document, as a path relative to a plugins directory of the engine or the project, or of one of their restricted folders (`Restricted/<folder>/Plugins`), and `agent_guide_file` the full path of the file that was found, empty when there is none. Both are empty when the plugin registered nothing. `agent_skill_exists` and `agent_guide_exists` tell whether the skill and the guide file are really there: load the skill and read the guide only when they are true. Read the skill before using a generator for the first time. The guide of a generator also explains its `generator_facts` in the generation report and its `model_detail_flags` in the worker status. `variation_count_property` names the generator property that holds how many variations one generation makes, see [Variations](#variations). `preflight` returns the skill text, `read_guide(section, generator)` and `animgenoffline_agent.guide(section, generator)` read the guide by section.

<!-- recipe: generator_skill -->
```python
import json
import animgenoffline_agent

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
classes = json.loads(scripting.list_pose_generator_classes())["pose_generator_classes"]
result = []
for entry in classes:
    item = {"display_name": entry["display_name"], "agent_skill": entry["agent_skill"],
            "agent_skill_exists": entry["agent_skill_exists"], "agent_guide": entry["agent_guide"],
            "agent_guide_exists": entry["agent_guide_exists"]}
    if entry["agent_skill_exists"]:
        skills = await call_tool(
            "ToolsetRegistry.AgentSkillToolset.GetSkills", skillPaths=[entry["agent_skill"]])
        item["skill_characters"] = len(str(skills))
    if entry["agent_guide_exists"]:
        item["guide_overview"] = animgenoffline_agent.guide("", entry["class_path"])[:300]
    result.append(item)
result
```

A generator without a skill or a guide (`agent_skill_exists` and `agent_guide_exists` false) still works through this guide. What it supports comes from the generator itself:

- The `supports` flags and `model_frame_rate` of its entry in `list_pose_generator_classes`, and `default_anim_description`. Without `supports_anim_description_keys` it takes one text for the whole section.
- Its properties, enum values and edit conditions from `get_pose_generator_properties(section)`, its limits from the warnings of `get_generation_status(section)`, each with a code and a message.
- Its facing: `facing_axis` in `describe_section` is the direction the generator assumes for an unrotated character, and the motion summary splits travel into `forward_distance` and `right_distance` along it. `facing_yaw` in the reads of the generated animation comes from the same axis. When a forward walk reads as `right_distance`, check the axis against the body itself: the body faces the vector from the left to the right upper leg turned a quarter turn, `(y, -x)`, with the upper legs and their locations from `get_generated_bone_transforms`. `verify_steps` computes the facing this way. `effector_chains` and `effector_bones` of `get_targets` name the leg bones only when the generator names its effector bones, otherwise they are empty: then pick the upper leg bones from `bone_names` of `get_targets`.
- Before trusting a result, run the checks of [Verifying motion numerically](#verifying-motion-numerically), also the step count.
- A generator plugin can keep a guide in the `Documentation` folder of its plugin without registering it. The first part of the class path names its module, which usually names the plugin.

`get_pose_generator_properties(section, include_info=True)` returns `{"class", "class_path", "display_name", "properties": {"PropertyName": value}, "info": {"PropertyName": {"display_name", "type", "category", "tooltip", "editable", "read_only", "is_secret", "edit_condition", "enum_values", "clamp_min", "clamp_max"}}}`. Keys are C++ property names. `type` is the C++ type, such as `int32`, `float`, `bool`, `FString` or an enum type name. `editable` false means another property locks it right now and `edit_condition` names that condition. A secret property never exports its value and reads `<redacted>`. `include_info=False` leaves out `info`, a few hundred characters instead of several thousand, for a read of the values only.

`set_pose_generator_properties(section, properties_json)` takes a JSON object of property names and values and returns `{"changed": [names], "applied": [names], "previous": {name: value}, "clamped", "needs_regenerate", "warnings", "properties"}`. `applied` lists every property the call named, `changed` only those whose value changed, so a value that was already set is in `applied` and not in `changed`, and `previous` holds the value each named property had before the call. When a task names an old value or asks for the value before a change, report `previous` together with the new value.

- Enum values go by name, numbers are clamped to their range, booleans need true or false. A JSON array is only accepted for an array or set property, and a JSON object only for a struct or a map.
- A mode and the values it unlocks go in one call in any key order.
- Either every value applies or nothing changes. An unknown name raises an error that lists the valid names.
- Do not use `set_editor_property` on the generator object: it bypasses the edit conditions and leaves the section marked up to date.

Discover what a generator offers, without knowing any name:

<!-- recipe: generator_discovery -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Generators")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
exported = json.loads(scripting.get_pose_generator_properties(section))
{"class": exported["class"], "display_name": exported["display_name"],
 "properties": [{"name": name, "value": exported["properties"][name], "type": info["type"],
                 "editable": info["editable"], "edit_condition": info.get("edit_condition"),
                 "enum_values": info.get("enum_values"), "tooltip": info["tooltip"]}
                for name, info in exported["info"].items()]}
```

Set a property found at runtime, here the first editable integer:

<!-- recipe: generator_set_property -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Generators")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
exported = json.loads(scripting.get_pose_generator_properties(section))
integers = [name for name, info in exported["info"].items()
            if info["type"] == "int32" and info["editable"]]
new_value = int(exported["properties"][integers[0]]) + 1
result = json.loads(scripting.set_pose_generator_properties(
    section, json.dumps({integers[0]: new_value})))
{"property": integers[0], "changed": result["changed"],
 "value": result["properties"][integers[0]], "needs_regenerate": result["needs_regenerate"]}
```

`set_pose_generator(section, pose_generator_class, update_character_mesh=False)` replaces the generator of a section with a new instance of the class, which starts with its default properties, and returns what happened to the inputs of the old one. One undo step.

- Carried over, as far as the new generator supports it: the anim description text and its keys, the movement source, the target keys of every pose target channel both generators have, the target transform keys, and the stored target poses and transforms of those keys, exactly as stored. A generator that takes a text without keys gets the text the keys hold at the section start when no text was set.
- Always removed: the generated animation. The section is outdated. Control Rig keys are never touched.
- A new instance of the same class keeps the description and the targets, only the properties start from the defaults.
- None removes the generator and drops every target key and stored target: the section then has the blocking warning `AnimGenOffline.NoPoseGenerator` and reports `blocked` when generated. The anim description text and keys are held in the section instead, reported as carried and in `held_anim_description` (`{"text", "num_keys"}`, null when nothing is held), and the next generator set gets them as a direct switch would: keys when it takes keys, else the text, else they are dropped as `not_supported`. Its own default description, such as a text the generator uses without one, shows only when nothing was held. While the generator is empty `held_anim_description` of `describe_section` reports the held text.
- When the character mesh cannot play the new generator, also not through a retargeter, the result reports the mesh it needs as `pending_character_mesh`: pass `update_character_mesh=True` to swap the mesh, which drops the pose target keys whose stored poses do not fit the new mesh, each listed in `dropped` with the reason `character_mesh_changed`, or assign retargeters.
- Result: `{"section", "pose_generator": {"class", "class_path", "display_name"} or null, "previous_pose_generator", "carried": {"anim_description_text", "anim_description_keys", "movement_source", "pose_target_keys": {channel id: count}, "target_transform_keys", "target_poses", "target_transforms"}, "dropped": [{"item", "channel", "num", "frames", "reason"}], "num_dropped", "control_rig_keys", "pending_character_mesh", "character_mesh_updated", "needs_regenerate", "held_anim_description"}`. `item` is one of the names under `carried`. `reason` is `not_supported`, `no_generator`, `adopted_as_text`, `outside_grid`, `same_frame` or `character_mesh_changed`. Read `dropped` after every switch.

A description and a target survive a new instance of the same class. A switch to None drops the target and holds the description, which the next generator gets:

<!-- recipe: generator_swap -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Generators")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
generator = json.loads(scripting.describe_section(section))["pose_generator"]
generator_class = unreal.load_class(None, generator["class"])
if generator["supports_anim_description"]:
    scripting.set_anim_description(section, "a person walks forward")
scripting.add_target_pose_keys(section, [30])
same_class = json.loads(scripting.set_pose_generator(section, generator_class))
removed = json.loads(scripting.set_pose_generator(section, None))
status = json.loads(scripting.get_generation_status(section))
restored = json.loads(scripting.set_pose_generator(section, generator_class))
{"carried": same_class["carried"], "num_dropped_same_class": same_class["num_dropped"],
 "dropped_by_none": [[entry["item"], entry["num"], entry["reason"]]
                     for entry in removed["dropped"]],
 "held_by_none": removed["held_anim_description"],
 "warning_codes": [warning["code"] for warning in status["warnings"]],
 "restored_class": restored["pose_generator"]["class"],
 "text_after_none": restored["carried"]["anim_description_text"],
 "target_poses_after_none": restored["carried"]["target_poses"],
 "pending_character_mesh": restored["pending_character_mesh"]}
```

## Anim descriptions

The anim description is the text prompt of a section: what the pose generator is asked to animate. Three functions read and write it for every pose generator that takes one. `supports_anim_description` in `pose_generator` of `describe_section` and in `list_pose_generator_classes` tells whether a generator does, and `supports_anim_description_keys` whether the description can switch over time.

| Goal | Call |
| --- | --- |
| One prompt for the whole section | `set_anim_description(section, text)` |
| The prompt switches at frames | `set_anim_description_keys(section, frames, texts)`, a time in seconds is the frame `start_frame + round(seconds * display_rate)` |
| The prompt switches at seconds, on a new character | `create_animation(..., texts=texts, text_seconds=seconds)` |
| What the next generation gets | `get_anim_description(section)`, or `anim_description` in `describe_section` |

- `set_anim_description(section, text)` sets one text for the whole section. It is effective at once, because a text that is not empty wins over keys. Keys stay stored and are reported as ignored. An empty text clears it, so the keys apply again, or the default description of the generator when there are none. Leading and trailing white space is removed.
- `set_anim_description_keys(section, frames, texts)` replaces all keys, one text per display rate frame. Each text applies from its frame until the next key. It is effective at once too: when at least one key is passed it clears a stored text in the same undo step. Put the first key on `start_frame`. Every frame must lie inside the section and be listed once, and no text may be empty. Empty arrays remove every key and leave the text alone.
- Both return the result of `get_anim_description`, are one undo step and mark the section outdated. A text that is already set changes nothing.
- A text applies to its whole segment. To pin a pose at one frame, use a target.

`get_anim_description(section)` returns:

```text
{"section", "supported", "supports_keys", "source": "text|keys|default|none", "text",
 "text_property", "default_text", "keys_channel", "keys": [{"frame", "text"}], "keys_ignored",
 "segments": [{"start_frame", "last_frame", "end_frame_exclusive", "end_frame", "text",
               "num_model_frames", "seconds", "auto_split", "source_segment", "source_key_index"}],
 "start_frame", "last_frame", "end_frame_exclusive", "end_frame", "num_model_frames",
 "model_frame_rate", "warnings": [{"code", "message", "blocks_generation", "channel", "num_keys"}]}
```

- `source` says where the next generation takes the description from: the `text`, the `keys`, the `default_text` of the generator, or `none` without support.
- `segments` is exactly what the generator gets: every key starts a segment, also a key with the same text as the one before, the first segment starts at the section start, a key at or behind the section end is dropped, and the model frames of the segments add up to `num_model_frames`.
- A generator that limits the length of a segment gets a longer one split into equal parts that differ by at most one frame. Those parts have `auto_split` true. `source_segment` is the index of the segment before the split and `source_key_index` the index in `keys` of the key that starts it, null for a text or the default. So a long section needs no extra keys: keys choose where a new action starts, and the same text keyed every N seconds, N within the limit, gives segments of exactly N seconds. In Sequencer the section draws the segment borders as dashed lines, fainter for automatic ones, with every second segment slightly lighter.
- `keys_ignored` true means keys with text exist while the text is set. The status then carries the warning `AnimGenOffline.AnimDescriptionKeysIgnored`, which never blocks. Clear the text with `set_anim_description(section, "")`, or call `set_anim_description_keys`, which clears it.
- `text_property` is the generator property that stores the text, the same value `get_pose_generator_properties` shows, and `keys_channel` the string channel of `describe_section` that holds the keys. Use the description functions, not the property or the channel.
- `warnings` are the warnings of `get_generation_status`, with the ones a generator computes from the segments.

A generator without the shared description (`supported` false): `set_anim_description` and `set_anim_description_keys` raise an error that names the generator class and says not to retry: there is no description to set. Such a generator can still take text through a property of its own (`get_pose_generator_properties`, `set_pose_generator_properties`) or a string channel of its own. A string channel is an entry of `describe_section(section)["channels"]` with `"type": "string"`. `set_text_channel_keys(section, channel_name, frames, texts)` replaces its keys and returns `{"channel", "display_name", "keys": [{"frame", "text"}]}`, `get_text_channel_keys(section, channel_name="None")` reads them, and an empty name picks the only string channel. The skill of the generator says which input it uses. `set_anim_description_keys` on a generator that takes one text without keys raises an error that names `set_anim_description`.

Two prompts that switch in the middle of the section, read back as the generator gets them, then one prompt for the whole section:

<!-- recipe: description_keys -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Text")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
description = json.loads(scripting.get_anim_description(section))
result = {"supported": description["supported"], "supports_keys": description["supports_keys"],
          "default_text": description["default_text"]}
if description["supports_keys"]:
    middle_frame = (description["start_frame"] + description["end_frame_exclusive"]) // 2
    keyed = json.loads(scripting.set_anim_description_keys(
        section, [description["start_frame"], middle_frame],
        ["a person walks forward", "a person waves with the right hand"]))
    result["keyed_source"] = keyed["source"]
    result["segments"] = [[segment["start_frame"], segment["last_frame"], segment["text"]]
                          for segment in keyed["segments"]]
if description["supported"]:
    single = json.loads(scripting.set_anim_description(section, "a person walks forward"))
    result["text_source"] = single["source"]
    result["keys_ignored"] = single["keys_ignored"]
    result["warning_codes"] = [warning["code"] for warning in single["warnings"]]
result
```

## Movement

A pose generator that supports it has a Movement Source, `movement_source` in `describe_section`:

- `Sequencer`, the default of new characters. The character follows its Sequencer transform for the whole section, which is the spline path it is attached to or its transform track, and the generator animates the body on that path. Without a path the character stays in place whatever the description says, and the status carries the warning `AnimGenOffline.NoPathInSequencerMode`.
- `GeneratedAnimation`. The generator decides where the character goes, starting from the character transform at the section start. Target transforms constrain where it is at given frames. In Sequencer mode target transforms are ignored (warning `AnimGenOffline.TargetTransformsIgnored`), and adding them raises an error. In this mode a Sequencer path, a spline or transform keys, is ignored, and the status carries `AnimGenOffline.PathIgnoredInGeneratedMode`.

Which one to use:

- `Sequencer` with a path when the task fixes the travel: a distance with a speed or a duration, a route through points, a circle or an arc, a strafe or a backward walk on a line, or a stop at a place. A distance alone can also be met with target transforms, see the distance entry below. The path decides where the character goes and the generator animates the body on it. `Sequencer` without a path keeps the character in place. A character that follows a spline is always in `Sequencer`: the spline drives the character only in that mode, and `GeneratedAnimation` ignores it.
- `GeneratedAnimation` when the generator should choose the travel: the task only describes the action (a jump, a dance, a drunk or injured walk) or wants natural travel, or the character must be at places or headings at given frames, since target transforms work only in this mode. Distance and speed then come from the generator, so check them in the motion summary.
- A distance to cover, with two ways to meet it. The first is target transforms. When `pose_generator.supports_movement_source` is true, switch to `GeneratedAnimation` with `set_movement_source`, then read `pose_generator.uses_target_transforms` in `describe_section`. It is true only in `GeneratedAnimation` mode, and true there means the generator has a target transform channel. Key the end place with `add_target_location_keys` at `last_frame`: the distance from the start place along the start facing, with the start yaw as its facing, computed as in the recipe `target_transforms`, which assumes a new unrotated character at the world origin. Add keys for places in between when the task names them. The generator keeps its own gait, but the section length sets the average speed, so size the section for the pace with `set_section_duration`, about N / 140 seconds for a walk of N cm. Target transforms do nothing in `Sequencer` mode: the warning is `AnimGenOffline.TargetTransformsIgnored`, and adding them there raises an error. The second is a path from a trajectory generator, `generate_trajectory` with the Straight or Circular class, which switches the section to `Sequencer`. Prefer the path when the task also fixes the speed, the duration of the travel, a sideways or backward walk, a circle or an arc, or a stop and stand at the end, or when `uses_target_transforms` stays false after the switch, in which case the path call switches the section back to `Sequencer` itself. Prefer the targets when the task wants natural travel that ends at a place. Either way check the result: `travel_distance` and `forward_distance` in the motion summary, and for targets `max_transform_position_error` in `get_target_errors`.
- `create_animation` uses `GeneratedAnimation`, and a straight path in `Sequencer` when it gets `straight_speed` or `straight_distance`. Every path call switches the section to `Sequencer`, `set_movement_source` switches back.

The shortest call for each common ask. Each of the path calls makes the path, creates the spline actor when the character has none, switches the section to Sequencer movement and returns the path numbers, so one call sets up the movement and `generate_animations_async` follows:

| Goal | Call |
| --- | --- |
| Walk straight N cm at a speed | `generate_trajectory(section, unreal.AnimGenOfflineStraightTrajectoryGenerator, '{"Mode": "Distance", "Distance": 500, "SpeedProfile": {"Speed": 140}}')` |
| Move at a speed for T seconds | The same class with `'{"Mode": "Duration", "Duration": 4, "SpeedProfile": {"Speed": 250}}'` |
| A straight path while creating the character | `animgenoffline_agent.create_animation(sequence_path, straight_speed=250, duration_seconds=4)`, see [Workflow tools](#workflow-tools) |
| Strafe or walk backward on a line, and stop | The same class with `"Direction": "Right"`, `"Left"` or `"Backward"`, recipe `strafe_straight` with `stop_seconds` |
| Stand, then walk | A straight path with `HoldDurationAtStart` in `SpeedProfile`, recipe `stand_then_walk` |
| Walk a circle or an arc | `generate_trajectory(section, unreal.AnimGenOfflineCircularTrajectoryGenerator, '{"Radius": 300, "ArcAngle": 360, "SpeedProfile": {"Speed": 140}}')` |
| Turn in place by an angle | `generate_trajectory(section, unreal.AnimGenOfflineTurnTrajectoryGenerator, '{"TurnAngle": 90, "Mode": "Duration", "Duration": 2}')` |
| Walk, then turn on the spot | Straight or Circular with `"TurnAngleAtEnd": 180, "TurnDurationAtEnd": 1.5` |
| Walk, stop and turn, walk on | One section per part with `add_section`, each with its own path, see `route_in_parts` |
| Turn on the spot, then walk | Straight or Circular with `"TurnAngleAtStart": 90, "TurnDurationAtStart": 1.0` |
| A route through world points | `set_character_path(section, world_points, speed, ...)` |
| The generator decides the travel | `set_movement_source(section, unreal.AnimGenOfflineMovementSource.GENERATED_ANIMATION)` |
| Be at a place with a heading at a frame | GeneratedAnimation plus `add_target_location_keys(section, frames, locations, facing_yaws)` |
| Cover N cm with the generator's own gait, when `uses_target_transforms` is true after switching to GeneratedAnimation | GeneratedAnimation plus `add_target_location_keys` at `last_frame`, N cm from the start along the start facing, recipe `target_transforms`, with the section sized for the pace. Not in Sequencer mode, where target transforms are ignored |
| Targets relative to each other, turns that the travel follows, a body turn into a backward walk | Recipe `targets_relative_route`, with `spread_from_start` for targets spread from the first frame |
| Stand in place | Sequencer mode without a path |

The trajectory generators work relative to the path actor, the spline actor the character is attached to. `Forward`, the forward of the path actor below, is where a character standing unrotated on the path actor faces: the `facing_axis` of the pose generator turned by the yaw of the path actor, not the X axis of that actor. A path actor that `generate_trajectory` makes itself sits at the world origin without a rotation, so there `Forward` is the `facing_axis` in world space. `set_character_path` works in world coordinates.

A strafe or a backward walk takes a straight path with a direction. With one pose generator a text alone barely moved the character or turned it toward its travel. The Straight path keeps the facing of the character (`Facing` `Character`, its default), so `Direction` `Right`, `Left` or `Backward` moves it sideways or backward while it faces ahead, and the note `AnimGenOffline.PathFacingOffTravel` confirms that, its `travel_direction` in `path_warnings` naming the side. Check the facing over the whole motion with `measure_facing`, not only at the ends: a clean strafe has `share_right` or `share_left` of `travel_relative_yaw` near 1 and `share_moving_facing_within_30_of_start` near 1, a backward walk `share_backward` near 1:

<!-- recipe: strafe_straight -->
```python
import json
import animgenoffline_agent

direction = "Right"
speed = 120.0
seconds = 4.0
# Seconds to stand at the end after a slow down of half a second, both inside seconds.
stop_seconds = 0.0

settings = {"Direction": direction}
if stop_seconds:
    settings["SpeedProfile"] = {"DecelerationDuration": 0.5, "HoldDurationAtEnd": stop_seconds}
report = await animgenoffline_agent.create_animation(
    "/Game/AgentGuideCheck/LS_Guide_Strafe", duration_seconds=seconds, straight_speed=speed,
    trajectory_properties_json=json.dumps(settings), texts=["a person sidesteps"])
facing = animgenoffline_agent.measure_facing(report["section"])
motion = report["motion"] or {}
stopped = {}
if stop_seconds and report["motion"]:
    stopped = json.loads(animgenoffline_agent.scripting().get_generated_motion_summary(
        report["section"], report["last_frame"] - round(stop_seconds * report["display_rate"]),
        report["last_frame"]))
{"status": report["generation"]["sections"][0]["status"], "notes": report["notes"],
 "right_distance": motion.get("right_distance"), "forward_distance": motion.get("forward_distance"),
 "travel_relative_yaw": facing["travel_relative_yaw"],
 "facing_within_30": facing.get("share_moving_facing_within_30_of_start"),
 "peak_speed_while_stopped": stopped.get("peak_speed")}
```

`stop_seconds` above zero adds a slow down and a stand at the end, which take time from the strafe, so it covers less distance. `peak_speed_while_stopped` reads the stand, near zero when it stopped.

Stand still first, then walk, and stop at the end, on one straight path. The holds and ramps of `SpeedProfile` count toward `seconds`, so the walk takes the time that is left at the speed. The first window proves the stand. For a named character add `favorite` to the call and check `skeletal_mesh`. With a generator that keys texts, `texts` with `text_seconds=[0.0, stand_seconds]` can switch the prompt when the walk starts:

<!-- recipe: stand_then_walk -->
```python
import json
import animgenoffline_agent

stand_seconds = 1.5
speed = 140.0
seconds = 6.0

profile = {"HoldDurationAtStart": stand_seconds, "AccelerationDuration": 0.5,
           "DecelerationDuration": 0.5, "HoldDurationAtEnd": 0.5}
report = await animgenoffline_agent.create_animation(
    "/Game/AgentGuideCheck/LS_Guide_StandWalk", duration_seconds=seconds, straight_speed=speed,
    trajectory_properties_json=json.dumps({"SpeedProfile": profile}),
    texts=["a person walks forward"])
result = {"status": report["generation"]["sections"][0]["status"], "notes": report["notes"],
          "skeletal_mesh": report["skeletal_mesh"], "path_length": report["path"]["path_length"]}
if report["motion"]:
    scripting = animgenoffline_agent.scripting()
    start_frame, last_frame = report["start_frame"], report["last_frame"]
    stand_end = start_frame + round(stand_seconds * report["display_rate"])
    stand = json.loads(scripting.get_generated_motion_summary(
        report["section"], start_frame, stand_end))
    walk = json.loads(scripting.get_generated_motion_summary(
        report["section"], stand_end, last_frame))
    result.update({"travel_while_standing": stand["travel_distance"],
                   "peak_speed_while_standing": stand["peak_speed"],
                   "walk_net_distance": walk["net_distance"],
                   "walk_step_count": walk["step_count"]})
result
```

### Trajectory generators

`generate_trajectory(section, trajectory_generator_class=None, properties_json="")` runs the Generate Trajectory action. With a class it gives the section a trajectory generator of that class, unless it already has one of exactly that class, which keeps its values. With properties it sets them first. Then it builds the path, resizes the section in the modes that do, switches the section to Sequencer movement and returns the path as `get_character_path` does, plus `num_removed_target_keys`, `removed_pose_target_frames`, `removed_transform_target_frames`, `warning` and `clamped`. One undo step.

- Classes: `unreal.AnimGenOfflineStraightTrajectoryGenerator` (Straight Trajectory), `unreal.AnimGenOfflineCircularTrajectoryGenerator` (Circular Trajectory), `unreal.AnimGenOfflineTurnTrajectoryGenerator` (Turn In Place). `trajectory_generator_classes` of `list_pose_generator_classes()` lists class paths for `unreal.load_class`. Use these three from a script. Batch import sets up its own generator, see [Batch import](#batch-import).
- Settings that cannot make a path are refused before anything changes, with the reason in the error: the section, its generator and values, the spline and the undo history stay as they were. Nothing has to be rolled back.
- A section that gets shorter loses the target keys behind its new end, which the result reports. Use a mode that keeps the section length when targets must stay.
- `set_trajectory_generator(section, trajectory_generator_class)` only assigns a generator, `get_trajectory_generator_properties(section, include_info=True)` returns its properties with their info in the shape of `get_pose_generator_properties`, and `set_trajectory_generator_properties(section, properties_json)` sets them, with the same refusals, and returns `changed`, `applied`, `previous`, `clamped` and `properties`. The path only changes when `generate_trajectory` runs. One member of `SpeedProfile` set alone keeps the others.
- Property names are C++ names and enum values are names. `set_editor_property` does not reach these values. A property that its mode hides is refused unless the same call sets the mode, and the error names the mode to send. Send `Mode` with `Distance`, `Duration` or `ArcAngle` on the first call: `{"Mode": "Duration", "Duration": 4}`.
- Numbers out of range are clamped and listed in `clamped` of the result (`Distance` to at least 0.1, `Radius` to at least 1, a negative speed to 0, a turn duration to at least 0.1, a turn angle to 360 either way).

Timing. Speed, distance and duration are linked. `Mode` names the two you give:

| `Mode` | You give | Follows | Section |
| --- | --- | --- | --- |
| `SectionLength` (Straight default) | `SpeedProfile.Speed` | the distance, or the arc angle | keeps its length |
| `Distance` (Circular default) | `SpeedProfile.Speed` and `Distance` or `ArcAngle` | the duration | resized |
| `Duration` | `SpeedProfile.Speed` and `Duration` | the distance | resized to `Duration` |
| `DistanceAndDuration` | `Distance` or `ArcAngle`, and `Duration` | the speed between the ramps | resized to `Duration` |
| `DistanceAndSectionLength` | `Distance` or `ArcAngle` | the speed between the ramps | keeps its length |

`Duration` is seconds, 3 by default, holds and turns included. `bSnapToFrames`, true by default, makes a resized section a whole number of frames long: the character arrives when the speed says so and stands for the rest of a frame.

Speed. `SpeedProfile` is one object, every member optional. With the defaults the character moves at `Speed` over the whole section:

| Member | Unit | Default | Meaning |
| --- | --- | --- | --- |
| `Speed` | cm/s | 138.889 | The speed between the ramps: 138.889 is a walk, 250 to 350 a jog, 500 and up a run. Not used by the two modes that find the speed |
| `RampUnit` | `Time` or `Distance` | `Time` | Whether the ramps are given in seconds or in centimeters |
| `AccelerationDuration`, `AccelerationDistance` | s, cm | 0 | The speed up from `StartSpeed` to `Speed`. Zero starts at `Speed`. Only the one `RampUnit` selects is used |
| `StartSpeed` | cm/s | 0 | The speed at the first moment of the speed up |
| `DecelerationDuration`, `DecelerationDistance` | s, cm | 0 | The slow down from `Speed` to `EndSpeed`. Zero arrives at `Speed`, so the character is still moving at the end |
| `EndSpeed` | cm/s | 0 | The speed at the last moment of the slow down. Zero stops |
| `HoldDurationAtStart`, `HoldDurationAtEnd` | s | 0 | Standing time before the character moves and after it arrived |

Inside a ramp the speed changes evenly. Ramps that do not fit are both shortened by the same factor. The holds count toward the duration.

Direction and facing, for Straight and Circular:

- `Direction`: `Forward` (default), `Backward`, `Left`, `Right`, `ForwardLeft`, `ForwardRight`, `BackwardLeft`, `BackwardRight`. For a circle it is the direction at the start. `DirectionAngleOffset` adds degrees clockwise. `DirectionSpace` is `Character` (default, relative to the forward of the path actor, the `facing_axis` turned by the yaw of the path actor) or `World` (`Forward` is world X, `Right` is world Y). `StartOffset` (`{"x", "y", "z"}` in cm) moves the start of the path away from the path actor.
- `Facing` with `FacingAngle` in degrees clockwise: `AlongPath` (Circular default) faces where the character moves, and the angle turns it away from that, so 180 walks backward. `Character` (Straight default) keeps one direction, the angle counted from the forward of the path actor (the `facing_axis` turned by its yaw), so a `Direction` to the side strafes. `World` keeps one direction, the angle being the world yaw itself. `TowardCenter` and `AwayFromCenter` are for Circular only.
- Straight only: `Distance` in cm, 500 by default.
- Circular only: `Radius` in cm (200), `ArcAngle` in degrees (360 is one lap, 720 two, at most 30720), `TurnDirection` `Clockwise` (default, turns right) or `CounterClockwise`, `Placement` `StartAtPathActor` (default, the path starts at the path actor) or `CenterAtPathActor` (the circle is centered on it), `MaxPathError` in cm (0.1, how far the path may leave the true circle).

Turn In Place has its own short list: `TurnAngle` (degrees clockwise, 90, at most 360 either way), `FacingAngle` (how far the character is turned away from the forward of the path actor before it turns), `StartOffset`, `Mode` (`SectionLength`, the default, or `Duration`), `Duration` (3), `bSnapToFrames`, `HoldDurationAtStart` and `HoldDurationAtEnd`. The turn takes the time the holds leave, at one rate. The path has no length.

### Turning

Angles are degrees clockwise seen from above: positive turns right, negative left.

- On the spot at the ends of a path: `TurnAngleAtStart` with `TurnDurationAtStart`, and `TurnAngleAtEnd` with `TurnDurationAtEnd` (durations in seconds, 1 by default). At the start the character stands, turns through the angle and ends the turn facing the way the path starts, so it begins turned back by the angle. At the end it turns from the facing it arrives with. The order is hold, turn, go, arrive, turn, hold. In the modes that resize the section the turn durations make it longer, in the modes that keep it they take from the time to move.
- On the spot without a path: the Turn In Place generator.
- While moving: `bTurnAlongPath` true turns the facing from `FacingAngle` at the start to `EndFacingAngle` at the end, spread evenly over the distance, or over the time the character moves with `"TurnBasis": "Time"`. `EndFacingAngle` may be up to 3600 degrees, but a turn while moving was only measured up to one full turn.
- In the middle of a route: the corners of `set_character_path` turn the character while it moves. A stop with a turn on the spot takes two sections back to back: the first ends with the turn, the second comes from `add_section` at the end frame of the first and gets its own path, see `route_in_parts`.
- With target transforms in `GeneratedAnimation` movement: one key per corner made one pose generator overshoot and spin. Key a turn densely, about every half second with the facing yaw ramped over the turn, or use a path. End the section at or just after the last key, because the motion can keep turning after it, and check the facing at the section end, `facing_change_at_end` of `measure_facing` or `net_heading_change` of the motion summary, not only the errors at the keys. After a turn also compare facing with travel on the last leg, because a turn can move the facing without the travel or the other way round. See `targets_relative_route`.
- `set_character_path` has the same two turns as `turn_angle_at_start`, `turn_seconds_at_start`, `turn_angle_at_end`, `turn_seconds_at_end`.
- Limits: a turn on the spot is at most one full turn, 360 degrees in either direction, and at most 360 degrees per second. Exactly 360 is allowed. `set_character_path` refuses 361 and -361 before anything changes. In property JSON a larger angle is clamped to 360 and listed in `clamped`, so read `clamped` when an angle above 360 was asked for. A turn faster than 360 degrees per second is refused: `{"TurnAngleAtStart": 180, "TurnDurationAtStart": 0.4}` fails, 0.5 seconds is the fastest half turn.
- An ask such as "spin twice" cannot be done as one turn on the spot. Say so, or agree on a single full turn.

What the generated motion does with a path. The path itself is exact at every frame. The numbers below were measured with one pose generator on its own character, so take them as limits to plan around and verify your own result:

- Position: the root stays within about 4 cm of the path at every frame on straight paths and on circles walked at a moderate speed. A fast tight circle (300 cm/s on a 300 cm radius) was 20 cm off.
- Speed: the root speed of single frames swings with the steps, between about 115 and 175 cm/s on a constant 138.9 cm/s path, while the position stays within 4 cm. Judge speed over a window with `get_generated_motion_summary`, never from one frame. Averaged, the cruise speed was within 1 percent of the path speed on straight paths and within 2 percent on a circle of 2 m radius.
- Turns on the spot of up to half a turn are followed within about 8 degrees at up to 360 degrees per second. A quarter turn at up to 180 degrees per second stayed within 3 degrees. The character steps around and stays within a few centimeters of its place.
- A full turn on the spot ended 22 to 35 degrees off. Where the facing after the turn matters, plan at most half a turn per turn.
- Facing on tight curves can run ahead of the path. On laps of 2 to 2.5 m radius with the facing along the path, the generated facing led by up to 88 degrees in one series of measurements, with `set_character_path` and with the Circular generator alike, where a lap could be longer than the segment limit of the generator. The recipe `walk_circle`, a 9 second lap of 2 m radius, read 7 degrees. The position still followed. With a fixed facing (`"Facing": "World"` or `"Character"`) it stayed within 3 degrees. Verify a circle by position and travel, not by facing.
- Path results carry `path_warnings` for the stretches that were measured to be followed less exactly: `AnimGenOffline.PathTurnOnSpotQuality` for a turn on the spot of more than 270 degrees, `AnimGenOffline.PathCurveQuality` for facing that keeps turning one way at 25 degrees per second or more for more than 120 degrees while moving, and `AnimGenOffline.PathFacingOffTravel` for a moving stretch of at least half a second whose facing is more than 45 degrees off its travel, which a strafe or a backward walk gets on purpose. Each has `start_frame`, `end_frame` and `degrees`, for `PathFacingOffTravel` the mean of facing minus travel, positive when the facing is right of the travel, plus `travel_direction`, the way the character moves as seen from itself: `left`, `right`, or `backward` beyond 135 degrees. Its message says the same in words and how to let a forward walk face its travel. The first two also have `radius`. They never block and are a caution, not a prediction.

How closely the generation followed the path is one call: `get_path_errors(section)`, see [Verifying motion numerically](#verifying-motion-numerically). The recipes below end with it.
- A turn while moving (`bTurnAlongPath`) was followed within about 2 degrees.
- During a hold at the end the character stands, with a drift of up to about 7 cm.

Walk a straight line of a given length, slow down, stop and stand. The path errors prove the route, the window of the motion summary the stop:

<!-- recipe: walk_straight -->
```python
import json

distance = 600.0
speed = 140.0
hold_seconds = 1.0

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Movement")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
settings = {"Mode": "Distance", "Distance": distance,
            "SpeedProfile": {"Speed": speed, "AccelerationDuration": 0.5,
                             "DecelerationDuration": 0.7, "HoldDurationAtEnd": hold_seconds}}
path = json.loads(scripting.generate_trajectory(
    section, unreal.AnimGenOfflineStraightTrajectoryGenerator, json.dumps(settings)))
entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
errors, hold = {}, {}
if entry["has_animation"]:
    errors = json.loads(scripting.get_path_errors(section))
    hold_frames = int(hold_seconds * path["display_rate"])
    hold = json.loads(scripting.get_generated_motion_summary(
        section, path["last_frame"] - hold_frames, path["last_frame"]))
{"status": entry["status"], "error": entry["error"], "path_length": path["path_length"],
 "path_seconds": path["duration_seconds"], "clamped": path["clamped"],
 "max_position_error": errors.get("max_position_error"),
 "last_frame_position_error": errors.get("last_frame_position_error"),
 "travel_while_holding": hold.get("travel_distance"),
 "speed_while_holding": hold.get("peak_speed")}
```

A constant speed for a given time. The distance follows from speed and duration, and the character enters and leaves at full speed. Lowest and peak speed over the summary windows stay close to the path speed, and the path errors stay small:

<!-- recipe: walk_constant_speed -->
```python
import json

speed = 250.0
seconds = 4.0

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Movement")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
settings = {"Mode": "Duration", "Duration": seconds, "SpeedProfile": {"Speed": speed}}
path = json.loads(scripting.generate_trajectory(
    section, unreal.AnimGenOfflineStraightTrajectoryGenerator, json.dumps(settings)))
entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
motion = entry["motion_summary"] or {}
errors = json.loads(scripting.get_path_errors(section)) if entry["has_animation"] else {}
{"status": entry["status"], "error": entry["error"], "path_seconds": path["duration_seconds"],
 "path_length": path["path_length"], "path_speed": path["average_speed"],
 "average_speed": motion.get("average_speed"), "lowest_speed": motion.get("lowest_speed"),
 "peak_speed": motion.get("peak_speed"), "max_position_error": errors.get("max_position_error")}
```

One lap of a circle. The character ends where it started, so the travel is close to the circumference. Expect a curve warning in `path_warnings` and small position and facing errors. A lap of 2 m radius takes 9 seconds at a walk, which stays within the segment limit of a generator that has one. A generator can limit how long one text segment may be (the warnings of the section name it), and past that limit the motion degrades. With one pose generator a 13.5 second lap of 3 m radius with one text read 16 percent too much travel and a facing error of 132 degrees near its end, while the position stayed within 4.4 cm:

<!-- recipe: walk_circle -->
```python
import json

radius = 200.0
speed = 140.0

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Movement")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
settings = {"Radius": radius, "ArcAngle": 360, "SpeedProfile": {"Speed": speed}}
path = json.loads(scripting.generate_trajectory(
    section, unreal.AnimGenOfflineCircularTrajectoryGenerator, json.dumps(settings)))
entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
motion = entry["motion_summary"] or {}
errors = json.loads(scripting.get_path_errors(section)) if entry["has_animation"] else {}
{"status": entry["status"], "error": entry["error"], "path_length": path["path_length"],
 "path_seconds": path["duration_seconds"],
 "path_warnings": [warning["code"] for warning in path["path_warnings"]],
 "travel_distance": motion.get("travel_distance"), "net_distance": motion.get("net_distance"),
 "max_position_error": errors.get("max_position_error"),
 "max_facing_error": errors.get("max_facing_error")}
```

Turn in place by an angle in a given time. The path has no length and its facing turns. The facing error at the last frame says how close the generated turn ended:

<!-- recipe: turn_in_place -->
```python
import json

turn_angle = 90.0
seconds = 2.0

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Movement")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
settings = {"TurnAngle": turn_angle, "Mode": "Duration", "Duration": seconds}
path = json.loads(scripting.generate_trajectory(
    section, unreal.AnimGenOfflineTurnTrajectoryGenerator, json.dumps(settings)))
entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
errors = json.loads(scripting.get_path_errors(section)) if entry["has_animation"] else {}
{"status": entry["status"], "error": entry["error"], "path_seconds": path["duration_seconds"],
 "path_length": path["path_length"], "path_heading_change": path["net_heading_change"],
 "last_frame_facing_error": errors.get("last_frame_facing_error"),
 "max_facing_error": errors.get("max_facing_error"),
 "max_position_error": errors.get("max_position_error")}
```

Walk, slow down, stop and turn half a turn on the spot at 120 degrees per second. The facing error at the last frame says how close the turn ended:

<!-- recipe: walk_then_turn -->
```python
import json

distance = 400.0
turn_angle = 180.0
turn_seconds = 1.5

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Movement")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
settings = {"Mode": "Distance", "Distance": distance,
            "SpeedProfile": {"Speed": 140, "DecelerationDuration": 0.5},
            "TurnAngleAtEnd": turn_angle, "TurnDurationAtEnd": turn_seconds}
path = json.loads(scripting.generate_trajectory(
    section, unreal.AnimGenOfflineStraightTrajectoryGenerator, json.dumps(settings)))
entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
errors = json.loads(scripting.get_path_errors(section)) if entry["has_animation"] else {}
{"status": entry["status"], "error": entry["error"], "path_length": path["path_length"],
 "path_seconds": path["duration_seconds"], "path_heading_change": path["net_heading_change"],
 "max_position_error": errors.get("max_position_error"),
 "last_frame_facing_error": errors.get("last_frame_facing_error")}
```

Walk, stop and turn half a turn, walk back: two sections of one character, the second added at the end frame of the first. Each part has its own path and is checked on its own:

<!-- recipe: route_in_parts -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Movement")
first = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
there = json.loads(scripting.set_character_path(
    first, [unreal.Vector(0, 0, 0), unreal.Vector(400, 0, 0)], 140, deceleration_seconds=0.5,
    turn_angle_at_end=180, turn_seconds_at_end=1.5))
start = there["end_frame_exclusive"]
second = scripting.add_section(first, start, start + int(there["display_rate"]))
back = json.loads(scripting.set_character_path(
    second, [unreal.Vector(400, 0, 0), unreal.Vector(100, 0, 0)], 140))
report = json.loads(await scripting.generate_animations_async([first, second]))
result = {"statuses": [entry["status"] for entry in report["sections"]],
          "ranges": [[there["start_frame"], there["end_frame_exclusive"]],
                     [back["start_frame"], back["end_frame_exclusive"]]]}
if all(entry["has_animation"] for entry in report["sections"]):
    result["errors"] = [
        {key: errors[key] for key in ("max_position_error", "max_facing_error",
                                      "last_frame_facing_error")}
        for errors in (json.loads(scripting.get_path_errors(part)) for part in (first, second))]
result
```

### Routes through world points

`set_character_path(section, world_points, speed=138.889, face_along_path=True, facing_yaw_offset=0.0, corner_radius=50.0, acceleration_seconds=0.0, deceleration_seconds=0.0, hold_seconds_at_end=0.0, clear_target_keys=False, turn_angle_at_start=0.0, turn_seconds_at_start=1.0, turn_angle_at_end=0.0, turn_seconds_at_end=1.0)` builds the spline path through the world points in one call, creates the spline actor and the attachment when the character has none, switches the section to Sequencer movement and returns the path as `get_character_path` does.

- `world_points`: at least two different world locations in centimeters. The character starts at the first point at the section start.
- `speed`: the section is resized so the path takes exactly that long. Zero keeps the section duration and uses the speed that covers the path in that time.
- `face_along_path` true turns the character along the path, and `facing_yaw_offset` is added to that facing: 0 walks forward, 180 walks backward, -90 strafes to the right of the character and 90 to its left. With `face_along_path` false the character keeps one facing for the whole path and `facing_yaw_offset` is that world yaw.
- `corner_radius` rounds the corners at the points, zero keeps them sharp.
- `acceleration_seconds` speeds up from standing still at the start, `deceleration_seconds` slows down to standing still at the end, `hold_seconds_at_end` keeps the character at the last point after arriving.
- `turn_angle_at_start` and `turn_angle_at_end` turn the character on the spot at the first and the last point, see [Turning](#turning). Their seconds add to the time the path takes. With `speed` zero they come out of the section and must leave time to move. Pass them by keyword: `set_character_path(section, points, 140, turn_angle_at_start=90, turn_seconds_at_start=1.0)`.
- Target keys: when the new duration would end the section before a target key, the call is refused and the error lists the frames. Remove or move the keys, pass speed 0, or pass `clear_target_keys=True`, which removes every target key and the Control Rig keys over the old and the new section range, as accepting a drawn spline does. The result has `num_removed_target_keys`, `removed_pose_target_frames`, `removed_transform_target_frames` and `num_removed_control_rig_keys`.
- Stored target poses are relative to the character, so they move with a new path. Set the path first, then place bones at world locations.
- Limits, checked before anything changes: finite numbers, coordinates within 10,000,000 cm of the origin, a path of at most 1,000,000 cm and one hour, a corner radius of at most 1,000,000 cm, at most one hour each for acceleration, deceleration and hold, and the turn limits (each turn at most 360 degrees, refused above).
- Undo of a path removes the spline actor the path made and leaves the character free, at the place it had before the path. Redo attaches it again.

`get_character_path(section, sample_every_frames=0)` returns `{"section", "movement_source", "is_path_used", "has_spline", "start_frame", "last_frame", "end_frame_exclusive", "duration_seconds", "num_frames", "num_model_frames", "frame_rate", "frame_rate_is", "model_frame_rate", "display_rate", "path_length", "net_distance", "travel_seconds", "average_speed", "peak_speed", "peak_speed_is", "start": {"location", "rotation", "facing_yaw"}, "end": {...}, "net_heading_change", "path_warnings", "samples": [{"frame", "location", "facing_yaw", "speed"}]}`.

- The path is sampled once per model frame of the pose generator: `num_frames` and `num_model_frames` count those samples, `frame_rate` and `model_frame_rate` are their rate, `frame_rate_is` says so with the text `model`, and `sample_every_frames` counts them. Every frame number, also `frame` of a sample, is a display rate frame, and `display_rate` is that rate. `samples` only come with `sample_every_frames` above zero.
- `facing_yaw` has a turn on the spot in it: while the character turns, the location of the samples stays and `facing_yaw` changes. `net_heading_change` is the signed sum of the turns from sample to sample, positive to the right: two quarter turns right read 180, a full turn 360, a turn right and back left about 0.
- `is_path_used` is false in GeneratedAnimation mode and for a generator without a movement source choice.
- `path_length`, `net_distance`, `end`, `net_heading_change` and `average_speed` cover the whole path up to the section end, and `travel_seconds` is the time they cover. `peak_speed` is the fastest single step (`peak_speed_is` `per_frame`). `path_warnings` are described under [Turning](#turning).
- A path survives closing and opening its level sequence.

A route with turns. The character faces along the path, so each corner turns it:

<!-- recipe: path_turns -->
```python
import json

leg = 300.0
speed = 140.0

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Movement")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
points = [unreal.Vector(0, 0, 0), unreal.Vector(leg, 0, 0), unreal.Vector(leg, leg, 0),
          unreal.Vector(2 * leg, leg, 0)]
path = json.loads(scripting.set_character_path(section, points, speed))
entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
errors = json.loads(scripting.get_path_errors(section)) if entry["has_animation"] else {}
{"status": entry["status"], "error": entry["error"], "path_length": path["path_length"],
 "path_heading_change": path["net_heading_change"],
 "max_position_error": errors.get("max_position_error"),
 "max_facing_error": errors.get("max_facing_error"),
 "max_facing_error_frame": errors.get("max_facing_error_frame")}
```

Strafe to the right along a world line. Use 90 for a strafe to the left and 180 to walk backward:

<!-- recipe: path_strafe -->
```python
import json

distance = 400.0
speed = 100.0
facing_yaw_offset = -90.0

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Movement")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
scripting.set_character_path(
    section, [unreal.Vector(0, 0, 0), unreal.Vector(distance, 0, 0)], speed, True,
    facing_yaw_offset)
entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
motion = entry["motion_summary"] or {}
{"status": entry["status"], "error": entry["error"],
 "right_distance": motion.get("right_distance"),
 "forward_distance": motion.get("forward_distance"),
 "net_heading_change": motion.get("net_heading_change")}
```

In the summary a strafe to the right has `right_distance` near the distance and `forward_distance` near zero, walking backward has a negative `forward_distance`.

Such a reading is what the character does, also when nobody asked for a strafe. The usual cause is a path whose facing differs from its travel, which the generator follows, and the path result then has the warning `AnimGenOffline.PathFacingOffTravel` in `path_warnings`. To see it frame by frame, compare the two in the samples of `get_character_path(section, 5)`: the `facing_yaw` of a moving sample against the direction from its `location` to the next one. A Straight path faces its travel with the default facing and `Direction` `Forward`, a Straight or Circular path with `"Facing": "AlongPath"`, and `set_character_path` with `face_along_path` true and `facing_yaw_offset` 0. Then generate again and read the summary again.

One fixed world facing on a path that turns, and a new path on a section that has targets:

<!-- recipe: path_fixed_facing_and_targets -->
```python
import json

world_facing_yaw = 90.0

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Movement")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
points = [unreal.Vector(0, 0, 0), unreal.Vector(300, 0, 0), unreal.Vector(300, 300, 0)]
fixed = json.loads(scripting.set_character_path(section, points, 0.0, False, world_facing_yaw))
last_frame = fixed["last_frame"]
scripting.add_target_pose_keys(section, [last_frame])
refused = None
try:
    scripting.set_character_path(section, points, 300.0)
except Exception as error:
    refused = str(error)
cleared = json.loads(scripting.set_character_path(section, points, 300.0, clear_target_keys=True))
{"fixed_start_yaw": fixed["start"]["facing_yaw"], "fixed_end_yaw": fixed["end"]["facing_yaw"],
 "refused": refused, "new_last_frame": cleared["last_frame"],
 "num_removed_target_keys": cleared["num_removed_target_keys"],
 "removed_pose_target_frames": cleared["removed_pose_target_frames"]}
```

### Generated movement and target transforms

Let the generator move the character. The motion summary comes with the generation report:

<!-- recipe: movement_generated -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Movement")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
scripting.set_movement_source(section, unreal.AnimGenOfflineMovementSource.GENERATED_ANIMATION)
entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
motion = entry["motion_summary"] or {}
{"status": entry["status"], "error": entry["error"],
 "travel_distance": motion.get("travel_distance"),
 "forward_distance": motion.get("forward_distance"),
 "right_distance": motion.get("right_distance"),
 "net_heading_change": motion.get("net_heading_change")}
```

Target transforms in GeneratedAnimation mode. `add_target_location_keys(section, frames, locations, facing_yaws)` takes world locations (Z is ignored) and world facing yaws and returns the targets as `get_targets` does. This walks forward, then turns right, relative to the direction the character faces at the start:

<!-- recipe: target_transforms -->
```python
import json
import math

step = 200.0

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Movement")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
scripting.set_movement_source(section, unreal.AnimGenOfflineMovementSource.GENERATED_ANIMATION)
description = json.loads(scripting.describe_section(section))
facing_axis = description["pose_generator"]["facing_axis"]
start_yaw = math.degrees(math.atan2(facing_axis["y"], facing_axis["x"]))
forward = [math.cos(math.radians(start_yaw)), math.sin(math.radians(start_yaw))]
right = [-forward[1], forward[0]]
first = unreal.Vector(forward[0] * step, forward[1] * step, 0)
second = unreal.Vector(first.x + right[0] * step, first.y + right[1] * step, 0)
middle_frame = (description["start_frame"] + description["end_frame_exclusive"]) // 2
scripting.add_target_location_keys(
    section, [middle_frame, description["last_frame"]], [first, second],
    [start_yaw, start_yaw + 90.0])
entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
errors = json.loads(scripting.get_target_errors(section)) if entry["has_animation"] else {}
{"status": entry["status"], "error": entry["error"],
 "transform_targets": errors.get("transform_targets"),
 "max_transform_position_error": errors.get("max_transform_position_error")}
```

Targets given relative to the target before them, with turns that the travel follows. Each entry of `offsets` is `[forward, right, turn]`: the character first turns by `turn` degrees at the target before, or at the start for the first entry, and then the offset of `f` cm forward and `r` cm to the right is measured in that turned frame: from a point facing `yaw` it lies at `x + f * cos(yaw) - r * sin(yaw)`, `y + f * sin(yaw) + r * cos(yaw)`, and left is a negative `r`. A target never turns toward the direction it travels in: with every turn 0 all targets face where the character faced at the start, and an offset to the side stays to the side. With right 0 after a turn the character walks where it faces, so `[[300, 0, 0], [150, 0, 90], [300, 0, 90]]` walks ahead, turns right twice and comes back facing its travel. For travel that keeps its direction while the body turns, give the offsets in the turned frame: `[[300, 0, 0], [0, -150, 90], [-300, 0, 90]]` goes on the first way while the body turns, and ends walking backward. Say in the answer which heading the targets have. How frames are chosen: by default the frame of each target follows from its distance and the speed, at least 0.5 seconds and the time of its turn per target, and the section ends 0.1 seconds after the last target. `spread_from_start = True` sets the section to `section_seconds` and spreads the targets evenly with `key_frames(section, count=...)`: the first target is the start place at `start_frame` and the last one is at `last_frame`, so N targets take N - 1 offsets. A straight stretch gets one key per target. A turn is keyed densely, because one key per corner made one pose generator overshoot and spin: keys every `key_spacing_seconds` over a window centered on its target, as long as the turn takes at `turn_degrees_per_second`, with the facing ramped across it. A turn on the first entry has no target before it and happens while the character sets off. A new character starts at the world origin facing along the facing axis:

<!-- recipe: targets_relative_route -->
```python
import json
import math
import animgenoffline_agent

speed = 140.0
# Forward cm, right cm (negative is left) and turn degrees per target. The turn comes first, then
# the offset goes in the turned frame, so with right 0 the character walks where it faces.
offsets = [[300.0, 0.0, 0.0], [200.0, -150.0, 0.0], [250.0, 100.0, 0.0]]
# True puts the first target at the start place on start_frame and spreads all to last_frame.
spread_from_start = False
section_seconds = 6.0
turn_degrees_per_second = 90.0
key_spacing_seconds = 0.5

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Movement")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
scripting.set_movement_source(section, unreal.AnimGenOfflineMovementSource.GENERATED_ANIMATION)
if spread_from_start:
    scripting.set_section_duration(section, section_seconds)
description = json.loads(scripting.describe_section(section))
rate, start_frame = description["display_rate"], description["start_frame"]
axis = description["pose_generator"]["facing_axis"]
# Each point is x, y, heading, the turn before it and its time. The start is a key only when spread.
points = [[0.0, 0.0, math.degrees(math.atan2(axis["y"], axis["x"])), 0.0, 0.0]]
for forward, right, turn in offsets:
    x, y, heading, _, seconds = points[-1]
    heading += turn
    radians = math.radians(heading)
    next_x = x + forward * math.cos(radians) - right * math.sin(radians)
    next_y = y + forward * math.sin(radians) + right * math.cos(radians)
    leg_seconds = max(math.hypot(next_x - x, next_y - y) / speed,
                      abs(turn) / turn_degrees_per_second, 0.5)
    points.append([next_x, next_y, heading, turn, seconds + leg_seconds])
if spread_from_start:
    frames = animgenoffline_agent.key_frames(section, count=len(points))["frames"]
else:
    frames = [start_frame + round(point[4] * rate) for point in points]
    scripting.set_section_range(section, start_frame, frames[-1] + 1 + round(0.1 * rate))
# One window per turn: the turn, its first frame and its length in frames.
windows = []
for index in range(1, len(points)):
    if points[index][3]:
        width = max(abs(points[index][3]) / turn_degrees_per_second, key_spacing_seconds) * rate
        windows.append([points[index][3], max(frames[index - 1] - width / 2, start_frame), width])


def facing_at(frame):
    return points[0][2] + sum(turn * min(max((frame - begin) / width, 0.0), 1.0)
                              for turn, begin, width in windows)


def place_at(frame):
    index = next((index for index in range(1, len(points)) if frame <= frames[index]),
                 len(points) - 1)
    share = min(max((frame - frames[index - 1]) / max(frames[index] - frames[index - 1], 1), 0), 1)
    before, after = points[index - 1], points[index]
    return unreal.Vector(before[0] + share * (after[0] - before[0]),
                         before[1] + share * (after[1] - before[1]), 0)


targets = frames if spread_from_start else frames[1:]
keys = set(targets)
for turn, begin, width in windows:
    step = key_spacing_seconds * rate
    keys.update(round(begin + step * count) for count in range(int(width // step) + 1))
    keys.add(round(begin + width))
keys = sorted(frame for frame in keys
              if (spread_from_start or frame > start_frame) and frame <= frames[-1])
scripting.add_target_location_keys(
    section, keys, [place_at(frame) for frame in keys], [facing_at(frame) for frame in keys])
entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
headings = [round(point[2], 1) for point in (points if spread_from_start else points[1:])]
result = {"status": entry["status"], "error": entry["error"], "target_frames": targets,
          "target_yaws": headings, "num_keys": len(keys)}
if entry["has_animation"]:
    errors = json.loads(scripting.get_target_errors(section))["transform_targets"]
    nearest = [min(errors, key=lambda error: abs(error["frame"] - frame))
               for frame in targets] if errors else []
    result["target_errors"] = [[error["frame"], round(error["position_error"], 1),
                                round(error["heading_error"], 1)] for error in nearest]
    result["facing_change_at_end"] = animgenoffline_agent.measure_facing(
        section)["facing_change_at_end"]
    first_leg = animgenoffline_agent.measure_facing(section, frames[0], frames[1])
    # The last leg is read after the second half of its turn.
    half_turn = max(abs(points[-1][3]) / turn_degrees_per_second, key_spacing_seconds) * rate / 2
    last_start = min(frames[-2] + (round(half_turn) if points[-1][3] else 0), frames[-1] - 1)
    last_leg = animgenoffline_agent.measure_facing(section, last_start, frames[-1])
    result["first_leg_travel_yaw"] = first_leg["mean_travel_yaw"]
    result["last_leg"] = {key: last_leg[key] for key in ("travel_relative_yaw", "mean_travel_yaw")}
result
```

`target_yaws` is the heading of the leg that arrives at each target, while the key on a corner faces halfway through its turn. `target_errors` has frame, position error and heading error of each target. `facing_change_at_end` is the turn from the first to the last frame, which for this route is near 0 because every turn is 0. `last_leg` compares facing with travel on the last leg after its turn, as `measure_facing` reads it: `share_forward` near 1 when the character walks where it faces, `share_backward` near 1 on a backward leg. Its `mean_travel_yaw` against `first_leg_travel_yaw` says whether the travel turned, about 180 degrees apart for a route that comes back. A motion summary window per leg tells its travel and turn.

`add_target_transform_keys(section, frames, transforms)` stores transforms instead, of which only X, Y and yaw are used. With yaw 0 the character faces along the facing axis of the generator, so the facing yaw is the stored yaw plus the yaw of that axis. An empty `transforms` list stores the transform the visible character has at each frame. `set_target_transform(section, frame, transform)` rewrites the key at a frame with the same yaw rule. Prefer `add_target_location_keys`, which takes the facing direction directly. `remove_target_keys(section, frames, False, True)` removes target transform keys only, and `move_target_keys` moves them, see [Target poses and end effector targets](#target-poses-and-end-effector-targets).

## Target poses and end effector targets

Targets constrain the generated motion at single frames. They need a pose generator with `supports_target_poses` or `supports_end_effectors`.

- `add_target_pose_keys(section, frames, recapture=False)` adds full body target pose keys.
- `add_effector_target_keys(section, effectors, frames, from_generated_pose=False, recapture=False)` constrains only the given effectors at those frames: `unreal.AnimGenOfflineEffector.LEFT_HAND`, `RIGHT_HAND`, `LEFT_FOOT`, `RIGHT_FOOT`, `HIPS`. The generator resolves the rest of the body.
- `add_pose_target_channel_keys(section, channel_ids, frames, from_generated_pose=False, recapture=False)` does the same by channel id. The ids are the entries of `pose_target_channels` in `get_targets` with `keyable` true: `FullBody`, `LeftHand`, `RightHand`, `LeftFoot`, `RightFoot` and `Hips`. A channel a generator lists beyond those has `keyable` false and is refused.
- All three return the targets as `get_targets` does, without bone transforms, plus `recaptured_frames`, the section status `warnings` and the Control Rig fields `rig`, `control_rig_keyed`, `control_rig_pinned`, `control_rig_warning` and `max_position_error`, see Characters with a Control Rig below.

What a key stores. A frame that has no stored pose yet stores a whole pose when its key is created: the pose the character shows at that frame, at the place and with the heading the character has there. Without a Control Rig that is the reference pose of the mesh, often a T pose. With an authoring Control Rig it is the rig pose in edit mode and the displayed pose in view mode. A frame that already has a stored pose keeps it exactly when another key is added on it. Three options replace a stored pose: `recapture=True` stores the shown pose again, `from_generated_pose=True` stores the pose of the generated animation, and `add_keys_from_generated_pose(section, frames)` captures generated frames as the capture button does. It keys the Auto Key Channels of the track, which is the full body channel on a new track, and its result adds `keyed_channels` and `full_body_fallback`, which is true when no auto key channel was on and the full body channel was keyed instead. For a full body capture whatever the auto key channels are, call `add_pose_target_channel_keys(section, ["FullBody"], frames, True)`.

After that the stored target is what generation uses. Shape it with:

- `offset_target_pose_bones(section, frame, bone_names, rotation_offsets, translation_offsets, pinned_bone_names, space=unreal.AnimGenOfflineTargetSpace.CHARACTER)`. One rotation and one translation per bone, or an empty list for none. Offsets run from parent to child: a bone follows its parent, then adds its own offset, so children inherit the offsets of their parents.
- `aim_target_pose_bones(section, frame, bone_names, directions, pinned_bone_names, space=unreal.AnimGenOfflineTargetSpace.CHARACTER)`. Rotates each bone so it points from its own position to its main child along the direction, whatever pose it is in now. Aiming the upper and the lower arm along one direction gives a straight arm. In `CHARACTER` space, the default, a direction is +X forward, +Y right and +Z up of the character, whatever its world facing. The result adds `space`, `character_forward` (the world direction of +X), `aimed` with `bone`, `requested_direction`, `character_direction` and `world_direction` per bone, and `direction_warnings`: `AnimGenOffline.DirectionLooksLikeWorldSpace` when a character space direction lies along the world facing of a character that does not face world X, which usually means a world vector was passed. Pass `unreal.Vector(1, 0, 0)` for forward, or `space=unreal.AnimGenOfflineTargetSpace.WORLD` for world directions.
- `set_target_pose_bone_transforms(section, frame, bone_names, world_transforms, pinned_bone_names)`. Places bones exactly at world transforms. Bones that are not named follow their parent.
- `copy_target_pose(section, source_frame, destination_frame, follow_character=True, character_space_offset=unreal.Vector(0, 0, 0))`. Copies the stored pose to another frame and creates the key there.
- `move_target_keys(section, from_frames, to_frames, pose_targets=True, transform_targets=True, overwrite=False)`. Moves keys in time with their stored targets and Control Rig keys, like dragging them. A keyed destination blocks its move unless `overwrite`. The result adds `moved` and `blocked_moves` as lists of `{"from", "to"}` and the Control Rig fields. After an overwrite or a swap the rig holds the stored pose on every destination.
- `remove_target_keys(section, frames, pose_targets=True, transform_targets=True)` removes keys with their stored targets and adds `num_removed_keys`. An empty frame list removes every key of the selected kinds.

The three pose edit functions return `{"section", "frame", "rig", "control_rig_keyed", "control_rig_warning", "max_position_error"}`.

Rules for the pose functions:

- Bone names are `bone_names` of `get_targets`, the bones of the character skeleton. The effector names `LeftHand`, `RightHand`, `LeftFoot`, `RightFoot` and `Hips` are accepted too and mean the bone of that effector. `effector_chains` names the upper and lower limb bone above each hand and foot, so limbs can be addressed without knowing the skeleton.
- Bones in `pinned_bone_names` keep their world transform, together with their children. When a hand or foot is moved or pinned away from where its limb puts it, the two bones above it are solved with two bone IK: lowering the hips with pinned feet bends the knees.
- A hand or foot that its limb cannot reach is refused with an error that says by how many centimeters. A stretched limb cannot get longer: in a T pose a hand can only move toward its shoulder, and the hips can only go down with pinned feet. The same error is raised when the call also changes or pins the upper or lower limb bone of that hand or foot.
- Translating a bone that is neither the hips nor a hand or foot stretches it away from its parent. Rotate such bones instead.
- Spaces: `CHARACTER` is X forward, Y right, Z up relative to the facing of the stored pose. `WORLD` is world axes. `BONE` is translation along the axes of the parent bone and rotation around the axes of the bone, and is not allowed for aiming.
- An effector target is the stored world transform of the bone of that effector. Moving that bone moves the target.
- A stored pose is relative to the character. When the path or the transform track moves the character at that frame, the pose moves with it.

`get_targets(section, include_bone_transforms=False)` is a pure read and returns:

```text
{"section", "movement_source", "uses_target_transforms", "start_frame", "last_frame",
 "end_frame_exclusive", "display_rate", "model_frame_rate", "rig": "none|managed|adopted|legacy",
 "facing_axis", "is_stale",
 "pose_target_channels": [{"id", "display_name", "keyable", "key_frames"}],
 "effector_bones": {"LeftHand": bone, "RightHand", "LeftFoot", "RightFoot", "Hips"},
 "effector_chains": {"LeftHand": [upper arm, lower arm, hand], "RightHand",
                     "LeftFoot": [upper leg, lower leg, foot], "RightFoot"},
 "root_bone", "bone_names": [...],
 "pose_keyframes": [{"frame", "is_full_body", "effectors": ["LeftHand"], "facing_yaw",
     "actor_transform": {"location", "rotation"}, "root": {"location", "rotation"},
     "effector_targets": {"LeftHand": {"bone", "location", "rotation"}, ... all five},
     "bones": {"BoneName": {"location", "rotation"}} (only with include_bone_transforms)}],
 "transform_keyframes": [{"frame", "location", "rotation", "facing_yaw"}]}
```

`is_stale` true means keys were changed in Sequencer since the targets were stored. The next function that writes targets, and the next generation, bring them up to date. The transform of every bone of a stored pose is in `bones` of its entry in `pose_keyframes`, which only `get_targets(section, True)` fills: `targets["pose_keyframes"][0]["bones"]["BoneName"]["rotation"]`.

A full body pose with both arms stretched forward and the hips lowered over planted feet, generated and measured:

<!-- recipe: pose_full_body -->
```python
import json

key_frame = 60
hips_drop = 20.0

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Targets")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
chains = json.loads(scripting.add_target_pose_keys(section, [key_frame]))["effector_chains"]
arm_bones = chains["LeftHand"][:2] + chains["RightHand"][:2]
scripting.aim_target_pose_bones(
    section, key_frame, arm_bones, [unreal.Vector(1, 0, 0)] * 4, [])
scripting.offset_target_pose_bones(
    section, key_frame, ["Hips"], [], [unreal.Vector(0, 0, -hips_drop)],
    ["LeftFoot", "RightFoot"])
entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
errors = json.loads(scripting.get_target_errors(section)) if entry["has_animation"] else {}
{"status": entry["status"], "error": entry["error"], "pose_targets": errors.get("pose_targets"),
 "max_full_body_position_error": errors.get("max_full_body_position_error")}
```

The same with end effector keys only. The hands follow the hips down, because they are children of the hips:

<!-- recipe: pose_effectors -->
```python
import json

key_frame = 60

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Targets")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
effector = unreal.AnimGenOfflineEffector
chains = json.loads(scripting.add_effector_target_keys(
    section, [effector.LEFT_HAND, effector.RIGHT_HAND, effector.HIPS],
    [key_frame]))["effector_chains"]
arm_bones = chains["LeftHand"][:2] + chains["RightHand"][:2]
scripting.aim_target_pose_bones(
    section, key_frame, arm_bones, [unreal.Vector(1, 0, 0)] * 4, [])
scripting.offset_target_pose_bones(
    section, key_frame, ["Hips"], [], [unreal.Vector(0, 0, -20)], [])
entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
errors = json.loads(scripting.get_target_errors(section)) if entry["has_animation"] else {}
{"status": entry["status"], "error": entry["error"], "pose_targets": errors.get("pose_targets"),
 "max_effector_position_error": errors.get("max_effector_position_error")}
```

Refine an existing animation at one frame: generate, start the effector targets from the generated pose, offset them and generate again. The upward offset of the hands cancels the hips offset they inherit:

<!-- recipe: pose_refine_generated -->
```python
import json

hips_drop = 10.0
hands_forward = 15.0

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Targets")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
first = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
description = json.loads(scripting.describe_section(section))
key_frame = (description["start_frame"] + description["end_frame_exclusive"]) // 2
effector = unreal.AnimGenOfflineEffector
scripting.add_effector_target_keys(
    section, [effector.LEFT_HAND, effector.RIGHT_HAND, effector.HIPS], [key_frame], True)
scripting.offset_target_pose_bones(
    section, key_frame, ["Hips", "LeftHand", "RightHand"], [],
    [unreal.Vector(0, 0, -hips_drop), unreal.Vector(hands_forward, 0, hips_drop),
     unreal.Vector(hands_forward, 0, hips_drop)], [])
second = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
errors = json.loads(scripting.get_target_errors(section)) if second["has_animation"] else {}
{"first": first["status"], "second": second["status"], "error": second["error"],
 "pose_targets": errors.get("pose_targets"),
 "max_effector_position_error": errors.get("max_effector_position_error")}
```

A pose partway through a walk, keyed as a full body target pose: the key goes at a fraction of the section length, rounded up so it lies at least that far in, never at the end (`key_frames(section, fractions=[fraction])`). It starts from the generated walking pose and both arms are aimed forward. `full_body = True` keys the pose and the walk keys before it on the `FullBody` channel and lowers the hips over planted feet. Set it to False only when end effector targets are asked for: then the same keys go on the `Hips`, `LeftHand` and `RightHand` channels. `keyed_channels` in the result says which channels hold keys. Measure the hip drop on the final generation with `verify_pose_drop`, against the mean pelvis height of the motion before the key in that same generation: once the key is in, the walk before it sinks toward the pose, so a height read from an earlier generation, at the key frame of the walk or from the rest pose overstates the drop. With only the key, one pose generator lowered the whole walk: an offset of 58 cm gave a walk about 34 cm lower and a drop of 15 cm against its mean. Two keys captured from the walk itself, about 1.5 and 0.8 seconds before the key, hold the walking height, so only the pose drops: with hips keys an offset of 18 cm gave a drop of 13.6 cm in one generation with the walk mean unchanged at 94.5 cm. A pose generator meets only part of a hips offset, so the recipe asks for more than wanted and scales the offset up until the measured drop reaches it, in at most three generations. Do not pin a hand while the hips drop, a pinned hand can end out of reach. The arm check reads the angle of each arm, shoulder to hand, against the facing of the body, the vector from the left to the right upper leg turned a quarter turn:

<!-- recipe: pose_mid_walk -->
```python
import json
import math
import animgenoffline_agent

fraction = 0.5
wanted_drop = 12.0
max_generations = 3
# True keys a full body target pose, False keys the Hips and hand end effectors only.
full_body = True

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Targets")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
scripting.generate_trajectory(section, unreal.AnimGenOfflineStraightTrajectoryGenerator,
                              '{"Mode": "Duration", "Duration": 6, "SpeedProfile": {"Speed": 140}}')
await scripting.generate_animations_async([section])
targets = json.loads(scripting.get_targets(section))
chains = targets["effector_chains"]
start_frame, end_frame = targets["start_frame"], targets["end_frame_exclusive"]
key_frame = animgenoffline_agent.key_frames(section, fractions=[fraction])["frames"][0]
arms = [chains["LeftHand"], chains["RightHand"]]
upper_legs = [chains["LeftFoot"][0], chains["RightFoot"][0]]
# Keys of the walk itself before the key hold its height, so only the key frame drops.
rate = targets["display_rate"]
anchor_frames = [frame for frame in (key_frame - round(1.5 * rate), key_frame - round(0.8 * rate))
                 if frame > start_frame]
anchor_channels = ["FullBody"] if full_body else ["Hips"]
pose_channels = ["FullBody"] if full_body else ["Hips", "LeftHand", "RightHand"]
scripting.add_pose_target_channel_keys(section, anchor_channels, anchor_frames, True)
scripting.add_pose_target_channel_keys(section, pose_channels, [key_frame], True)
scripting.aim_target_pose_bones(
    section, key_frame, arms[0][:2] + arms[1][:2], [unreal.Vector(1, 0, 0)] * 4, [])
# A full body pose bends the knees over planted feet, an effector key moves only the hips.
pinned = ["LeftFoot", "RightFoot"] if full_body else []
applied, requested, tries, drop = 0.0, 1.5 * wanted_drop, [], None
for generation in range(max_generations):
    scripting.offset_target_pose_bones(
        section, key_frame, ["Hips"], [], [unreal.Vector(0, 0, applied - requested)], pinned)
    applied = requested
    entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
    if entry["status"] != "generated":
        break
    drop = animgenoffline_agent.verify_pose_drop(section, key_frame)
    tries.append([applied, drop["drop"]])
    if drop["drop"] >= wanted_drop:
        break
    # Scale the offset by what was missing, by at most 20 cm per generation.
    requested = applied + min(20.0, applied * (wanted_drop / max(drop["drop"], 1.0) - 1.0))
posed = json.loads(scripting.get_generated_bone_transforms(
    section, [key_frame], arms[0] + arms[1] + upper_legs, True))["frames"][0]
left_leg, right_leg = [posed["bones"][name]["location"] for name in upper_legs]
yaw = math.atan2(-(right_leg["x"] - left_leg["x"]), right_leg["y"] - left_leg["y"])
angles = []
for arm in arms:
    start, end = posed["bones"][arm[0]]["location"], posed["bones"][arm[2]]["location"]
    vector = [end[axis] - start[axis] for axis in "xyz"]
    along = (vector[0] * math.cos(yaw) + vector[1] * math.sin(yaw)) / math.dist(vector, [0, 0, 0])
    angles.append(math.degrees(math.acos(max(-1.0, min(1.0, along)))))
channels = json.loads(scripting.get_targets(section))["pose_target_channels"]
{"status": entry["status"], "key_frame": key_frame,
 "key_percent": 100.0 * (key_frame - start_frame) / (end_frame - start_frame),
 "keyed_channels": {channel["id"]: channel["key_frames"] for channel in channels
                    if channel["key_frames"]},
 "offset_and_drop_per_generation": tries, "drop": drop, "arm_angles": angles}
```

`keyed_channels` maps each channel with keys to its key frames: `FullBody` only for a full body pose, `Hips`, `LeftHand` and `RightHand` for end effector targets. `drop` is the result of `verify_pose_drop` for the last generation: `key_height`, `walk_mean_height` and `drop`, the mean minus the key height. A generation that does not end as `generated` stops the loop, read `status`. `offset_and_drop_per_generation` lists the hips offset each generation asked for and the drop it gave. `arm_angles` are the angles of the left and the right arm from the facing in degrees, 0 for an arm straight forward. Report the drop of the final generation and the channel the pose uses.

Place a bone at a world transform and rotate another by an offset. The hand is read from the stored target, pulled a third of the way toward the hips, which stays within reach of the arm on any skeleton, and written back. Then the hips turn 30 degrees to the right and drop a little over planted feet, so the legs can still reach. The hand is a child of the hips and follows them, pin it to keep it where it was placed:

<!-- recipe: pose_place_and_rotate -->
```python
import json

key_frame = 45

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Targets")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
before = json.loads(scripting.add_target_pose_keys(section, [key_frame]))["pose_keyframes"][0]
hand = before["effector_targets"]["RightHand"]
hips = before["effector_targets"]["Hips"]
location = unreal.Vector(
    hand["location"]["x"] + (hips["location"]["x"] - hand["location"]["x"]) / 3.0,
    hand["location"]["y"] + (hips["location"]["y"] - hand["location"]["y"]) / 3.0,
    hand["location"]["z"] + (hips["location"]["z"] - hand["location"]["z"]) / 3.0)
rotation = unreal.Rotator(pitch=hand["rotation"]["pitch"], yaw=hand["rotation"]["yaw"],
                          roll=hand["rotation"]["roll"])
placed = json.loads(scripting.set_target_pose_bone_transforms(
    section, key_frame, ["RightHand"], [unreal.Transform(location=location, rotation=rotation)],
    []))
placed_targets = json.loads(
    scripting.get_targets(section))["pose_keyframes"][0]["effector_targets"]
scripting.offset_target_pose_bones(
    section, key_frame, ["Hips"], [unreal.Rotator(pitch=0, yaw=30, roll=0)],
    [unreal.Vector(0, 0, -10)], ["LeftFoot", "RightFoot"])
after = json.loads(scripting.get_targets(section))["pose_keyframes"][0]
{"hand_requested": [location.x, location.y, location.z],
 "hand_placed": placed_targets["RightHand"]["location"], "result": placed,
 "hand_after_hips": after["effector_targets"]["RightHand"]["location"],
 "facing_yaw_before": before["facing_yaw"], "facing_yaw_after": after["facing_yaw"]}
```

Generate, capture frames of the generated animation as full body keys, one per second, then remove the middle ones:

<!-- recipe: pose_capture_and_remove -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Targets")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
generated = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
description = json.loads(scripting.describe_section(section))
frames = list(range(description["start_frame"], description["end_frame_exclusive"],
                    int(description["display_rate"])))
captured = json.loads(scripting.add_keys_from_generated_pose(section, frames))
removed = json.loads(scripting.remove_target_keys(section, frames[1:-1], True, False))
{"status": generated["status"], "captured": len(captured["pose_keyframes"]),
 "keyed_channels": captured["keyed_channels"], "full_body_fallback": captured["full_body_fallback"],
 "num_removed_keys": removed["num_removed_keys"],
 "remaining_frames": [keyframe["frame"] for keyframe in removed["pose_keyframes"]]}
```

Add and remove target keys without generating. A key on a section without an animation stores the shown pose, often the reference pose, which is fine when keys are only placed, moved or counted. In `pose_keyframes` an entry with `is_full_body` false and `effectors` listed is an end effector key only. `remove_target_keys(section, frames, True, False)` removes the pose keys on those frames and keeps target transform keys, an empty frame list removes every pose key:

<!-- recipe: targets_add_remove -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Targets")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
effector = unreal.AnimGenOfflineEffector
scripting.add_target_pose_keys(section, [30, 60])
scripting.add_effector_target_keys(section, [effector.LEFT_HAND], [90])
removed = json.loads(scripting.remove_target_keys(section, [60], True, False))
{"pose_keys": [[keyframe["frame"], keyframe["is_full_body"], keyframe["effectors"]]
               for keyframe in removed["pose_keyframes"]],
 "num_removed_keys": removed["num_removed_keys"],
 "channels": {channel["id"]: channel["key_frames"] for channel in removed["pose_target_channels"]
              if channel["key_frames"]}}
```

Keys at times in seconds, captured from the generated animation as the capture button does. `key_frames(section, every_seconds=0.5)` returns `start_frame` and one frame per interval at the display rate up to `last_frame`, `key_frames(section, fractions=[0.0, 0.5, 1.0])` the first, the halfway and the last frame of the whole section, and `key_frames(section, count=4)` four frames spread evenly from `start_frame` to `last_frame`. Each result has `frames` and the `rule` it used, so the answer can say how the frames were chosen. A generator can limit the keys per channel, its warnings say so:

<!-- recipe: keys_every_seconds -->
```python
import json
import animgenoffline_agent

every_seconds = 0.5

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Targets")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
scripting.set_movement_source(section, unreal.AnimGenOfflineMovementSource.GENERATED_ANIMATION)
generated = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
chosen = animgenoffline_agent.key_frames(section, every_seconds=every_seconds)
captured = json.loads(scripting.add_keys_from_generated_pose(section, chosen["frames"]))
{"status": generated["status"], "frames": chosen["frames"], "rule": chosen["rule"],
 "keyed_channels": captured["keyed_channels"], "num_pose_keys": len(captured["pose_keyframes"]),
 "warnings": [warning["code"] for warning in captured["warnings"]]}
```

Copy a pose to another frame. With `follow_character` the copy keeps its placement relative to the character, so it moves by the difference between the character transform at the two frames. In Sequencer mode that is the path. In GeneratedAnimation mode it is the current generated motion, and before anything was generated both frames are at the start, so pass the travel in `character_space_offset`. Without `follow_character` the copy has the same world transforms as the source:

<!-- recipe: pose_copy -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Targets")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
scripting.add_target_pose_keys(section, [30])
scripting.offset_target_pose_bones(
    section, 30, ["Hips"], [], [unreal.Vector(0, 0, -15)], ["LeftFoot", "RightFoot"])
targets = json.loads(scripting.copy_target_pose(
    section, 30, 90, True, unreal.Vector(100, 0, 0)))
[{"frame": keyframe["frame"], "is_full_body": keyframe["is_full_body"],
  "hips": keyframe["effector_targets"]["Hips"]["location"]}
 for keyframe in targets["pose_keyframes"]]
```

Move keys in time. The second move is blocked, because its destination is keyed:

<!-- recipe: targets_move -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Targets")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
scripting.add_target_pose_keys(section, [30, 60])
moved = json.loads(scripting.move_target_keys(section, [60], [90]))
blocked = json.loads(scripting.move_target_keys(section, [30], [90]))
{"moved": moved["moved"], "blocked_moves": blocked["blocked_moves"],
 "frames": [keyframe["frame"] for keyframe in blocked["pose_keyframes"]]}
```

Keys by channel id, and a recapture. The stored pose is shaped, kept when another key is added on the frame, and replaced by the shown pose with `recapture`:

<!-- recipe: targets_channels_and_recapture -->
```python
import json

key_frame = 45

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Targets")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
first = json.loads(scripting.add_pose_target_channel_keys(section, ["LeftHand"], [key_frame]))
original = first["pose_keyframes"][0]["effector_targets"]["Hips"]["location"]["z"]
scripting.offset_target_pose_bones(
    section, key_frame, ["Hips"], [], [unreal.Vector(0, 0, -15)], [])
kept = json.loads(scripting.add_target_pose_keys(section, [key_frame]))
recaptured = json.loads(scripting.add_target_pose_keys(section, [key_frame], True))
{"channels": [[channel["id"], channel["keyable"], channel["key_frames"]]
              for channel in recaptured["pose_target_channels"]],
 "hips_original": original,
 "hips_kept": kept["pose_keyframes"][0]["effector_targets"]["Hips"]["location"]["z"],
 "hips_recaptured": recaptured["pose_keyframes"][0]["effector_targets"]["Hips"]["location"]["z"],
 "recaptured_frames": recaptured["recaptured_frames"]}
```

Characters with a Control Rig. `rig` in `get_targets` is `none`, `managed` (the authoring rig the plugin set up), `adopted` (a rig of the user) or `legacy` (a layered rig of an older sequence).

- The stored pose stays the authority. Every scripted pose edit, every copy and every pose a function captures from something other than the rig is also written to the rig keys of its frame, in the same undo step, so the rig shows the scripted pose in edit mode. The result says so with `control_rig_keyed` true. When the rig cannot take the pose, the stored pose edit stays, `control_rig_keyed` is false and `control_rig_warning` says why.
- `max_position_error` is the largest distance in centimeters between a bone of the stored pose and the same bone as the rig produces it after the write, and null when nothing was written. Above 1 cm `control_rig_warning` says so: the rig cannot hold that pose, so keep authoring that frame by script. `control_rig_keyed` is false for a call that stored no pose, such as a key that joins a frame with a stored pose. `control_rig_pinned` true means new keys of the call pinned the rig on their frames with the pose it showed there, as adding a key in Sequencer does.
- On a rig of the user (`adopted`) the plugin keys a rig section of its own and never the keys of the user. A write is refused, with a warning, when keys of the user lie between the frames the plugin has keyed and the frame of the call.
- When a person changes a rig control in edit mode with the playhead on a key frame, or changes a rig key on that frame in Sequencer, the editor captures that frame from the rig again. The rig holds the scripted pose by then, so the capture stores the scripted pose plus what the person changed. A rig control keyed through the Control Rig Python API in edit mode does the same.
- `apply_target_pose_to_control_rig(section, frames)` writes stored poses to the rig keys of those frames, or of all with an empty list, without changing the stored poses. Use it for poses that were stored before the rig was set up, after the rig was changed by hand, and for a `legacy` rig, which the pose functions do not write. It brings stale targets up to date first. It returns `{"section", "rig", "control_rig_keyed", "control_rig_warning", "frames": [{"frame", "max_position_error"}], "max_position_error"}`. `max_position_error` is the largest distance in centimeters between a stored bone and the same bone as the rig reproduces it. Near zero means a capture from the rig reads the stored pose back.
- To author with the rig itself: `set_character_editing(section, True)`, pose and key the rig with the Control Rig Python API, then `add_target_pose_keys(section, frames, True)` stores the rig pose at those frames.

<!-- recipe: rig_pose_edits -->
```python
import json

key_frame = 30

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Targets")
section = scripting.add_character(sequence, create_spline=feature.DISABLED, use_fk_controls=True)
added = json.loads(scripting.add_target_pose_keys(section, [key_frame]))
edited = json.loads(scripting.offset_target_pose_bones(
    section, key_frame, ["Hips"], [], [unreal.Vector(0, 0, -20)], ["LeftFoot", "RightFoot"]))
applied = json.loads(scripting.apply_target_pose_to_control_rig(section, []))
{"rig": added["rig"], "added_pinned_rig": added["control_rig_pinned"],
 "edit_keyed_rig": edited["control_rig_keyed"], "edit_warning": edited["control_rig_warning"],
 "edit_max_position_error": edited["max_position_error"],
 "applied_max_position_error": applied["max_position_error"]}
```

## Generating and waiting

`generate_animations_async(sections, force=False, max_wait_seconds=540.0)` generates the given sections like the Generate button and completes when every job has finished, including the retarget and bake onto the character. `generate_all_animations_async(sequence, force=False, max_wait_seconds=540.0)` does it for every section of a level sequence. Generation runs in the background on the editor tick. It needs no viewport, no focus, no Live Updates and no global setting changed.

- Await the function and decode the report: `report = json.loads(await scripting.generate_animations_async([section]))`. As a tool call the answer arrives when the generation is done.
- All sections of one call must be in one level sequence. Jobs of generators that run in a worker process run one after the other.
- The first generation of an editor session starts the worker and loads the model, which takes from tens of seconds to minutes. Later generations are faster.
- The wait ends after `max_wait_seconds` with `"completed": false` while the jobs keep running. Zero or less waits without limit. Keep it below the timeout of the calling client. Awaiting the same function again joins the running job: a section that is queued or running with its current inputs is waited for, not restarted.
- A job that can no longer give the result is never waited for. After a cancel, or after an edit made while a job runs, a generate call starts a new generation without `force`.
- Bad input ends the call with an exception from the await: an empty list, a null or deleted section, sections of two level sequences.
- Canceling the call itself cancels the jobs it queued, not jobs it only joined.

The report:

```text
{"completed", "seconds", "num_generated", "num_up_to_date", "num_blocked", "num_failed",
 "num_canceled", "num_pending",
 "sections": [{"section", "character", "binding_guid", "track", "status", "stage", "error",
               "has_animation", "anim_sequence",
               "num_frames", "frame_rate", "num_variations", "active_variation",
               "needs_regenerate", "seconds", "motion_summary", "motion_warnings",
               "generator_facts"}]}
```

`status` is `generated` (a new animation was baked), `up_to_date` (skipped, inputs unchanged), `blocked` (it cannot generate and `error` says why), `failed` (`error` holds the worker or bake error), `canceled`, or `queued`, `running` or `retargeting` when the wait ran out, in which case `stage` says what the job is doing. A section that cannot generate does not raise an error, so always read `status` and `error`. `character` is the binding display name of the character, `binding_guid` its binding and `track` the name of its track, so entries of several characters are told apart without the section path. `motion_summary` is the whole result of `get_generated_motion_summary`, without `requested_start_frame`, `requested_end_frame` and `end_frame_was_exclusive`, for the statuses `generated` and `up_to_date` and null otherwise, so no second call is needed to see how the character moves. `motion_warnings` repeats the warnings of that summary, such as `AnimGenOffline.PossibleGlide`, see [Verifying motion numerically](#verifying-motion-numerically). `generator_facts` are facts the pose generator reports about itself once the job finished, such as the state of its model, or null. The guide of the generator explains them.

Generate one section and read its motion. Continues `quick_start`:

<!-- recipe: generate_wait -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
section = scripting.get_generated_animation_sections(sequence)[0]
report = json.loads(await scripting.generate_animations_async([section], True, 480.0))
entry = report["sections"][0]
motion = entry["motion_summary"] or {}
{"completed": report["completed"], "seconds": report["seconds"], "status": entry["status"],
 "error": entry["error"], "num_frames": entry["num_frames"],
 "travel_distance": motion.get("travel_distance"), "peak_speed": motion.get("peak_speed")}
```

Generate every section of a sequence. Continues `quick_start`:

<!-- recipe: generate_all -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
report = json.loads(await scripting.generate_all_animations_async(sequence))
{"completed": report["completed"], "num_generated": report["num_generated"],
 "num_up_to_date": report["num_up_to_date"],
 "statuses": [[entry["status"], entry["error"]] for entry in report["sections"]]}
```

A long job with a short wait limit, then join it. Between the two waits the status shows what the job is doing. Continues `quick_start`:

<!-- recipe: generate_join -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
section = scripting.get_generated_animation_sections(sequence)[0]
first = json.loads(await scripting.generate_animations_async([section], True, 2.0))
between = json.loads(scripting.get_generation_status(section))
joined = json.loads(await scripting.generate_animations_async([section]))
{"first_completed": first["completed"], "first_status": first["sections"][0]["status"],
 "first_stage": first["sections"][0]["stage"], "state_between": between["state"],
 "job_is_current": between["job_is_current"], "joined_completed": joined["completed"],
 "joined_status": joined["sections"][0]["status"]}
```

Watch a generation from the same script: start it as a task, read the status while it runs, then await the report. Continues `quick_start`:

<!-- recipe: generate_poll -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
section = scripting.get_generated_animation_sections(sequence)[0]
job = asyncio.ensure_future(scripting.generate_animations_async([section], True))
readings, num_readings = [], 0
while not job.done():
    status = json.loads(scripting.get_generation_status(section))
    num_readings += 1
    # Keep the result small on a long job.
    if len(readings) < 240:
        readings.append([status["state"], status["stage"], status["progress"]])
    await asyncio.sleep(0.5)
report = json.loads(await job)
{"status": report["sections"][0]["status"], "num_readings": num_readings, "readings": readings}
```

Cancel and clear. `cancel_generation(section=None)` cancels the queued or running generation of a section, or every generation with None. The running job is asked to stop and stays running until its worker answers, which the status shows as `job_is_current` false. `clear_animation(section)` removes the generated animation, its variations and its generated actor motion in one undoable step after canceling a job of the section, and the section becomes outdated. Continues `quick_start`:

<!-- recipe: cancel_and_clear -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
section = scripting.get_generated_animation_sections(sequence)[0]
await scripting.generate_animations_async([section], True, 1.0)
scripting.cancel_generation(section)
status = json.loads(scripting.get_generation_status(section))
while status["state"] != "idle":
    await asyncio.sleep(0.5)
    status = json.loads(scripting.get_generation_status(section))
scripting.clear_animation(section)
cleared = json.loads(scripting.get_generation_status(section))
restored = json.loads(await scripting.generate_animations_async([section]))
{"last_result": status["last_result"], "has_animation_after_clear": cleared["has_animation"],
 "needs_regenerate_after_clear": cleared["needs_regenerate"],
 "restored_status": restored["sections"][0]["status"]}
```

## Status and stages

`get_generation_status(section=None)` reads what the generation of a section is doing right now, from any call while a job runs, for example from a second call while the first one waits, or from the same script, see `generate_poll`:

```text
{"section", "state": "idle|queued|running|retargeting", "stage", "progress": 0..1, "phase",
 "status_text", "job_serial", "is_busy", "active_section", "queued_sections": [...],
 "job_is_current", "has_animation", "anim_sequence", "num_frames", "frame_rate",
 "num_variations", "active_variation", "needs_regenerate", "can_generate",
 "warnings": [{"code", "message", "blocks_generation", "channel", "num_keys"}],
 "last_result": {"status", "error", "seconds_ago"} or null}
```

- `state` is the queue state of the section. `stage` is a generic name for what a pending job does, the same for every generator: `idle`, `queued`, `starting_worker`, `downloading`, `loading_model`, `encoding_text`, `generating`, `retargeting`, `baking`, or `preparing` for a worker step the generator did not name. Decide by `stage`. `phase` and `status_text` are words for people.
- `progress` is 0 to 1 for the running job. `job_serial` changes each time a new job starts. `is_busy` tells whether anything is queued or running at all.
- `job_is_current` is true while the job of the section will give a result, false once it was asked to cancel or an input changed after it started, and null without a job.
- `last_result` is how the last generation of the section ended, with status `generated`, `failed`, `canceled` or `blocked`.
- With None the section fields are left out and `state`, `stage`, `progress`, `phase` and `status_text` describe the running job of the whole queue.

Warnings. A warning with `blocks_generation` true keeps the section from generating, and `can_generate` is then false. The warnings of the pose generator carry its own codes and come first. The framework codes:

| Code | Meaning | Fix |
| --- | --- | --- |
| `AnimGenOffline.NoPoseGenerator` | Blocks. The section has no pose generator | `set_pose_generator` |
| `AnimGenOffline.NoPathInSequencerMode` | Advice. Movement Source is Sequencer and the character has no path of its own, so it stays in place. A character that only a parent actor moves gets it too | `generate_trajectory` or `set_character_path`, or `set_movement_source` with `GENERATED_ANIMATION` |
| `AnimGenOffline.TargetTransformsIgnored` | Advice. The section has target transform keys, which Sequencer movement does not use | Remove them, or `set_movement_source` with `GENERATED_ANIMATION` |
| `AnimGenOffline.PathIgnoredInGeneratedMode` | Advice. Movement Source is GeneratedAnimation, so the generator moves the character and ignores its path, a spline or transform keys | `set_movement_source` with `SEQUENCER` to follow the path, or remove the path |
| `AnimGenOffline.AnimDescriptionKeysIgnored` | Advice. The anim description has keys, which the generator ignores while its text is set. `channel` says which and `num_keys` how many keys lie inside the section | `set_anim_description(section, "")` to use the keys, or `set_anim_description_keys`, which clears the text |
| `AnimGenOffline.GeneratorWarning` | A warning of the pose generator without a code of its own | Read the message |

Continues `quick_start`:

<!-- recipe: status_read -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
section = scripting.get_generated_animation_sections(sequence)[0]
status = json.loads(scripting.get_generation_status(section))
queue = json.loads(scripting.get_generation_status())
{"state": status["state"], "stage": status["stage"], "has_animation": status["has_animation"],
 "needs_regenerate": status["needs_regenerate"], "can_generate": status["can_generate"],
 "warning_codes": [warning["code"] for warning in status["warnings"]],
 "last_result": status["last_result"], "queue_state": queue["state"],
 "queue_busy": queue["is_busy"]}
```

The whole sequence in one read: `get_sequence_generation_status(sequence)` returns `{"sequence", "state", "num_sections", "num_idle", "num_queued", "num_running", "num_with_animation", "num_needs_regenerate", "num_up_to_date", "all_up_to_date", "progress", "is_busy", "active_section", "sections": [{"section", "character", "binding_guid", "track", "state", "stage", "progress", "has_animation", "needs_regenerate", "is_up_to_date", "last_result": {"status", "error"} or null}]}`. `state` is `running` when any section runs, `queued` when any waits, otherwise `idle`. `progress` is the mean over the queued and running sections, and with none pending 1 when all are up to date, else 0. The sections come in the order of `get_generated_animation_sections`. It only reads. Continues `quick_start`:

<!-- recipe: sequence_status -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
status = json.loads(scripting.get_sequence_generation_status(sequence))
{"state": status["state"], "all_up_to_date": status["all_up_to_date"],
 "num_needs_regenerate": status["num_needs_regenerate"],
 "sections": [[entry["character"], entry["state"], entry["is_up_to_date"]]
              for entry in status["sections"]]}
```

## Caching and force

A section remembers whether its inputs changed since its last generation, `needs_regenerate`. Without `force` an unchanged section is skipped and reported as `up_to_date`, so generating everything twice generates nothing the second time. Sections that failed, were blocked or were canceled stay outdated and are tried again. `force=True` regenerates every given section and restarts one that is generating right now.

What marks a section outdated:

- Every edit through the subsystem: range, generator and its properties, the anim description, movement source, path, targets. Not trajectory generator settings (the path changes only when the trajectory is generated), export settings and section options. Exports and `set_active_variation` leave it up to date. `clear_animation` makes it outdated. Undo or redo of an export setting or a section option does mark it outdated, as undo of a details panel edit does.
- Edits in the editor UI, and plain Python edits made inside `unreal.ScopedEditorTransaction` with `modify()` on the edited object while the sequence is open in Sequencer.
- An undo of a generation brings back the animation and the outdated state from before it, so after undoing the first generation the section is outdated again and a generate call without force generates it. Redo brings the generated animation back up to date. See [Undo](#undo).
- Not plain Python edits outside a transaction: `set_editor_property` on the generator or the section, `section.set_range`, a channel key, a spline point, an actor transform. The data changes and the section still reads up to date. Use the subsystem functions, or generate with `force=True`.

Continues `quick_start`:

<!-- recipe: cache_and_force -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
section = scripting.get_generated_animation_sections(sequence)[0]
first = json.loads(await scripting.generate_animations_async([section]))
second = json.loads(await scripting.generate_animations_async([section]))
forced = json.loads(await scripting.generate_animations_async([section], True))
{"first": first["sections"][0]["status"], "second": second["sections"][0]["status"],
 "second_seconds": second["seconds"], "forced": forced["sections"][0]["status"]}
```

## Verifying motion numerically

Never judge a result by the text that was asked for. Read the motion. All reads come from the stored animation, are cheap and never move the playhead.

`get_generated_motion_summary(section, start_frame=0, end_frame=0)` summarizes the root motion. The generation report carries the same result per section as `motion_summary`. With two different frames it summarizes only the window from `start_frame` to `end_frame`, both included, for example the last second to prove a stop. A window that reaches the end of the section may end at `last_frame` or at the `end_frame_exclusive` of the section, which stands for the last generated frame: then `end_frame_was_exclusive` is true. A window inside the section, such as one segment, ends at its `last_frame`, because its `end_frame_exclusive` is the first frame of the next part and is read as that frame. `requested_start_frame` and `requested_end_frame` are the frames as they were passed, null for the whole animation. A frame outside the animation raises an error that names the frames it covers.

Checks that catch a result that only looks right:

- After a prompt switch, read the travel of each part in a window of its own, from its first to its last frame. One part can move far less than the text says while the whole looks fine.
- A forward walk that reads mostly `right_distance`, or a negative `forward_distance`, moves sideways or backward. It is real, see the path facing under [Routes through world points](#routes-through-world-points).
- A fast path can be followed by a body that glides with almost no steps: the path errors and the speed look perfect. Read `step_count` and `motion_warnings` of the motion summary. A warning `AnimGenOffline.PossibleGlide` means act: look at the stretch it names and generate again, with inputs that follow the path less strictly or ask for less speed where the generator guide says how, or with another seed. A low `step_count` for the travel tells the same.
- A strafe, a backward walk or a turn is checked over the whole motion with `measure_facing`, not by the start and end yaw alone: a facing that wobbles in the middle passes a check of the ends.
- A turn is also checked at the section end, because the motion can keep turning after the last key: `facing_change_at_end` of `measure_facing`, or `net_heading_change` of the motion summary.
- A hip drop or a crouch is measured on the final generation with `verify_pose_drop`, against the pelvis of the motion before the key, not against the rest pose or an earlier generation. See `pose_mid_walk`.
- When a task asks for every value, report every value with its name, not a selection.

When a check misses, decide why before generating again:

1. An input is wrong or missing: the path, a target, a key frame, the section length, a property or the text does not say what was asked. Fix the input and generate again. Most misses are this.
2. The inputs are right, the motion is close or clearly heading the right way, and the miss looks like it comes from the generated motion itself, such as a facing that wobbles, a turn that ends a little short or a pose met only in part. Another take then has a good chance: change the seed of the pose generator once and generate again. `seed_property` in `pose_generator` of `describe_section` names that property and `seed` holds its value, so `set_pose_generator_properties(section, json.dumps({seed_property: seed + 1}))` sets another one. When the generator has none, `seed_property` is empty and `seed` is null. Measure the new take with the same check. Retry a second time only when the first retry came closer. A worse take is undone by setting its seed back and generating again. Do not generate batches of variations for this, every generation costs time.
3. Otherwise report the miss with the measured numbers.

### Facing and pose drop reads

`measure_facing(section, start_frame=0, end_frame=0, moving_speed=20.0)` of `animgenoffline_agent` reads every generated frame, or a window with two different frames, and returns `{"section", "num_frames", "num_moving_frames", "start_facing_yaw", "end_facing_yaw", "facing_change_at_end", "largest_facing_change", "travel_relative_yaw": {"mean", "share_forward", "share_right", "share_left", "share_backward"} or null, "mean_travel_yaw", "share_moving_facing_within_30_of_start"}`. The travel of a frame is the root movement over the next 0.2 seconds, used where it is at least `moving_speed` cm/s. `travel_relative_yaw` is the direction of travel seen from the facing: 0 forward, 90 to the right, -90 to the left, 180 backward, and the shares count moving frames within 30 degrees of forward, from 60 to 120 degrees to either side and beyond 150 degrees. `mean_travel_yaw` is the world yaw of that travel, null without moving frames: read it over two legs to see whether the travel turned. The facing changes add up the turn from the first frame, positive to the right.

`verify_pose_drop(section, key_frame, walk_start_frame=None, walk_end_frame=None)` reads the pelvis height above the root at the key frame and at every frame of the motion before it, from the section start to the frame before the key unless frames are given, and returns `{"section", "bone", "key_frame", "key_height", "walk_start_frame", "walk_end_frame", "walk_mean_height", "walk_min_height", "walk_max_height", "drop", "needs_regenerate"}` in centimeters, `drop` being the mean minus the key height. A walking pelvis bobs a few centimeters, so a wanted drop is a drop below that mean. The default window includes the approach to the key, which sinks toward the pose, so the mean and the drop it gives are on the low side. Pass a window to measure against another stretch.

### Motion summary, bones and pose difference

The result of `get_generated_motion_summary`:

```text
{"section", "is_whole_animation", "num_frames", "frame_rate", "duration_seconds", "start_frame",
 "last_frame", "end_frame_exclusive", "start_location", "end_location", "net_displacement",
 "net_distance", "travel_distance", "average_speed", "peak_speed", "lowest_speed",
 "start_facing_yaw", "end_facing_yaw", "net_heading_change", "travel_yaw", "forward_distance",
 "right_distance", "pelvis_bone", "pelvis_start_height", "pelvis_end_height",
 "pelvis_min_height", "pelvis_max_height", "step_count", "foot_bones", "motion_warnings",
 "requested_start_frame", "requested_end_frame", "end_frame_was_exclusive"}
```

- Distances are horizontal centimeters, speeds centimeters per second, angles degrees.
- `net_distance` is the straight line from start to end, `travel_distance` the length of the path walked. `peak_speed` and `lowest_speed` are the fastest and the slowest speed over a quarter of a second: a stop shows as a lowest speed near zero, a constant speed as lowest and peak close together.
- `net_heading_change` is the signed sum of the turns from frame to frame, positive to the right seen from above: two quarter turns right read 180, a full spin 360, a turn right and back left about 0. Over a window it is the turning inside that window. `travel_yaw` is the world yaw of the net displacement.
- `step_count` counts the steps of both feet, `foot_bones` names the left and the right foot bone it read (the foot effector bones of the generator, else common foot bone names), and when the skeleton has none `step_count` is null and `foot_bones` is empty. People take about 1.5 to 3 steps per second when they walk or run.
- `motion_warnings` lists what the motion likely does wrong, `[]` when nothing. `AnimGenOffline.PossibleGlide` covers a stretch of at least 1 second in which the root moves at 50 cm/s or more while neither foot plants: `{"code", "message", "blocks_generation": false, "start_frame", "end_frame", "seconds", "average_speed", "left_foot_speed_ratio", "right_foot_speed_ratio", "step_count"}`, the ratios being the mean foot speed over the mean root speed in that stretch, about 1 when the feet are carried along. Treat it as the signal to act, see the checks and the miss rules at the start of this section.
- `forward_distance` and `right_distance` split the net displacement along the direction the character faces at the start: mostly forward is walking ahead, negative forward is walking backward, mostly right or negative right is a strafe.
- The pelvis heights are above the character root: a crouch or a jump shows in `pelvis_min_height` and `pelvis_max_height`.

`get_generated_bone_transforms(section, frames, bone_names, world_space=True)` reads bone transforms of the baked animation:

```text
{"section", "space": "world|root", "frame_rate", "num_frames", "start_frame", "last_frame",
 "end_frame_exclusive", "display_rate", "skeleton", "bone_names",
 "frames": [{"frame", "time", "root": {"location", "rotation"}, "facing_yaw", "speed",
             "bones": {name: {"location", "rotation"}}}]}
```

- Empty `frames` reads every generated frame. Empty `bone_names` reads the pelvis only. Bone names are those of the character skeleton, `bone_names` of `get_targets`.
- `frame` is the display rate frame and `time` the seconds since the section start. Frame numbers in this result can have a fraction when the display rate differs from the rate of the animation, while `frames` takes whole frames.
- `root` is the world transform of the root bone on the ground, which carries the root motion. `speed` is the horizontal speed of the root at that frame.
- `facing_yaw` is the world yaw the hips face. Use it for heading, not `root.rotation.yaw`, because a generator can keep the root bone world aligned while the character turns.
- `world_space` false gives bones relative to the character root, which is the pose without the travel.

`get_generated_pose_difference(section, frame_a, frame_b, bone_names, velocity_window_seconds=0.0)` compares the generated pose at two frames: the two ends of a loop, a pose that should return, a pose that should hold still. Empty `bone_names` compares every animated bone below the root. It returns `{"section", "frame_a", "frame_b", "num_bones", "max_rotation_difference", "mean_rotation_difference", "max_rotation_bone", "max_position_difference", "mean_position_difference", "max_position_bone", "max_world_position_difference", "pelvis_bone", "pelvis_height_a", "pelvis_height_b", "pelvis_height_difference", "pelvis_world_height_difference", "root_translation", "root_distance", "root_yaw_difference", "facing_yaw_difference", "requested_frame_a", "requested_frame_b", "frame_a_was_exclusive_end", "frame_b_was_exclusive_end", "velocity_window_seconds", "velocity_window_frames", "requested_velocity_window_seconds", "root_velocity_a", "root_velocity_b", "speed_a", "speed_b", "speed_difference", "speed_difference_percent", "velocity_difference", "bones": {name: {"rotation_difference", "position_difference", "world_position_difference"}}}`. A frame may be `end_frame_exclusive`, read as the last generated frame, which `frame_a_was_exclusive_end` and `frame_b_was_exclusive_end` report. The root velocities are `{"forward", "right", "speed", "world"}`, forward and right along the facing at that frame, leaving the earlier frame and arriving at the later one over `velocity_window_seconds`, the window used: 1 second, about one stride, with the default 0, kept within half the frames between the two frames, or the positive number of seconds passed, clamped to the animation, see [Looping animations](#looping-animations). Position differences are centimeters relative to the character root, so travel does not count, rotation differences are degrees of the local bone rotation, and the world values include the travel. For a loop that travels, the differences without the travel are near zero while `root_distance` is the length of one cycle. Each end has two speeds. The stride speeds `speed_a` and `speed_b`, also named `stride_speed_a` and `stride_speed_b` with `stride_speed_difference` and `stride_speed_difference_percent`, are the root over the velocity window. The edge speeds `edge_speed_a`, `edge_speed_b`, `edge_speed_difference` and `edge_speed_difference_percent` are the pelvis (`edge_speed_bone`) over about 0.1 seconds right at each frame, `edge_window_seconds` and `edge_window_frames`, whole frames, at least one and at most half the span. The steps make the edge speed swing within a stride, so a seam can match over the stride and still jump at its edges: check both.

### Path and target errors

`get_path_errors(section, start_frame=0, end_frame=0)` reports in one call how closely the generated root followed the Sequencer path, at every generated frame inside the section. It reads only, needs a generated animation and a Sequencer path, and raises for a section in GeneratedAnimation movement or without a path.

```text
{"section", "has_animation", "needs_regenerate", "warning", "is_all_frames", "window_start_frame",
 "window_end_frame", "num_frames", "frame_rate", "first_frame", "last_frame",
 "max_position_error", "max_position_error_frame", "mean_position_error",
 "max_facing_error", "max_facing_error_signed", "max_facing_error_frame", "mean_facing_error",
 "last_frame_position_error", "last_frame_facing_error"}
```

- Position errors are horizontal centimeters between the generated root and the path. Facing errors are degrees, the facing of the generated hips minus the facing of the path, positive when the generated character faces further clockwise. `max_facing_error` has no sign, `max_facing_error_signed` and `last_frame_facing_error` have it.
- Two different frames limit the report to the frames from `start_frame` to `end_frame`, both included, for example the frames of a turn. Equal frames read all.
- `needs_regenerate` true means the path of now is compared with the animation of before, and `warning` says so.
- With one pose generator a straight walk read about 4 cm and 1.5 degrees at most. See the limits under [Movement](#movement).

`get_target_errors(section, start_frame=0, end_frame=0)` reports in one call how far the generated animation is from every stored target at the frame of that target. It reads only and needs a generated animation. Two different frames limit it to the targets from `start_frame` to `end_frame`, both included.

```text
{"section", "has_animation", "needs_regenerate", "is_stale", "is_all_targets", "window_start_frame",
 "window_end_frame",
 "pose_targets": [{"frame", "is_full_body",
     "effectors": {"LeftHand": {"bone", "position_error", "rotation_error"}},
     "full_body": {"max_position_error", "mean_position_error", "worst_bone", "num_bones"} or null}],
 "transform_targets": [{"frame", "position_error", "heading_error"}],
 "max_effector_position_error", "max_full_body_position_error", "max_transform_position_error",
 "num_skipped_bones", "num_targets_outside_animation", "warning"}
```

- Position errors are centimeters, rotation and heading errors degrees. `effectors` holds the effectors keyed at that frame, and `full_body` is null for a frame that has effector keys only. The three `max` values are the largest errors over the listed targets, 0 when there is none.
- `full_body` covers every bone the stored pose and the animation share, also helper bones such as twist and muscle bones and bones the generator does not drive. Those read a few millimeters on a perfect match, and one of them can be the `worst_bone` after a scripted pose edit. Judge by the effector errors and `mean_position_error`, and look at `worst_bone` before reading a `max_position_error` of a few millimeters as a miss.
- A target transform is compared with the point under the generated hips and the yaw the hips turned, so a target transform captured from the generated animation reads zero.
- `needs_regenerate` true means the targets of now are compared with the animation of before, and `warning` says so: generate again first. `is_stale` has the meaning it has in `get_targets`. `num_targets_outside_animation` counts targets on frames the animation does not cover, which are left out.
- The recipes `pose_full_body`, `pose_effectors` and `target_transforms` end with it.

The whole motion and the last second. Continues `quick_start`:

<!-- recipe: verify_summary -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
section = scripting.get_generated_animation_sections(sequence)[0]
description = json.loads(scripting.describe_section(section))
motion = json.loads(scripting.get_generated_motion_summary(section))
last_frame = description["last_frame"]
window = json.loads(scripting.get_generated_motion_summary(
    section, last_frame - int(description["display_rate"]), last_frame))
keys = ["travel_distance", "net_distance", "average_speed", "peak_speed", "lowest_speed",
        "forward_distance", "right_distance", "net_heading_change", "pelvis_min_height",
        "pelvis_max_height"]
{"whole": {key: motion[key] for key in keys}, "last_second": {key: window[key] for key in keys}}
```

Speed at single frames and the difference between two poses. Continues `quick_start`:

<!-- recipe: verify_speed_and_pose -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
section = scripting.get_generated_animation_sections(sequence)[0]
description = json.loads(scripting.describe_section(section))
start_frame = description["start_frame"]
last_frame = description["last_frame"]
frames = list(range(start_frame, last_frame + 1, 15))
samples = json.loads(scripting.get_generated_bone_transforms(section, frames, [], True))["frames"]
difference = json.loads(scripting.get_generated_pose_difference(
    section, start_frame, last_frame, []))
{"speeds": [[sample["frame"], round(sample["speed"], 1)] for sample in samples],
 "max_position_difference": difference["max_position_difference"],
 "max_position_bone": difference["max_position_bone"],
 "max_rotation_difference": difference["max_rotation_difference"],
 "root_distance": difference["root_distance"]}
```

`step_count` of the motion summary is the quick read. The recipe below counts the steps by hand, for a window of its own or with the largest foot lead and the step rate. Each step brings the other foot ahead, so every stretch in which the same foot leads is one step, the first one included, with leads under 5 cm ignored. A section that starts mid stride therefore counts one step more. The forward direction is taken from the body itself, the vector from the left to the right upper leg turned a quarter turn, so it holds whatever the facing axis of the generator. `steps_per_second` is the rate from the first to the last change of the leading foot, so standing at the start or the end of the section does not lower it. It is 0 when the leading foot changes fewer than two times, which is too short to time. People take about 1.5 to 3 steps per second when they walk or run. Few or no steps while the character travels, or a largest foot lead of a few centimeters, means it glides. Continues `quick_start`:

<!-- recipe: verify_steps -->
```python
import json
import math

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
section = scripting.get_generated_animation_sections(sequence)[0]
chains = json.loads(scripting.get_targets(section))["effector_chains"]
# Without named effector bones, set the four names from bone_names of get_targets by hand.
bone_names = []
if "LeftFoot" in chains and "RightFoot" in chains:
    left_leg, right_leg = chains["LeftFoot"], chains["RightFoot"]
    bone_names = [left_leg[0], right_leg[0], left_leg[2], right_leg[2]]
result = {"error": "no leg bones, pass upper left, upper right, left foot and right foot"}
if bone_names:
    samples = json.loads(scripting.get_generated_bone_transforms(
        section, [], bone_names, True))["frames"]
    leads = []
    for sample in samples:
        upper_left, upper_right, left, right = [
            sample["bones"][name]["location"] for name in bone_names]
        across = [upper_right["x"] - upper_left["x"], upper_right["y"] - upper_left["y"]]
        width = math.hypot(across[0], across[1]) or 1.0
        forward = [across[1] / width, -across[0] / width]
        leads.append((left["x"] - right["x"]) * forward[0] + (left["y"] - right["y"]) * forward[1])
    steps, side, swap_times = 0, 0, []
    for sample, lead in zip(samples, leads):
        if abs(lead) < 5.0:
            continue
        current = 1 if lead > 0 else -1
        if current != side:
            steps += 1
            if side:
                swap_times.append(sample["time"])
        side = current
    walking_seconds = swap_times[-1] - swap_times[0] if len(swap_times) > 1 else 0.0
    step_rate = (len(swap_times) - 1) / walking_seconds if walking_seconds else 0.0
    motion = json.loads(scripting.get_generated_motion_summary(section))
    result = {"steps": steps, "steps_per_second": step_rate,
              "travel_distance": motion["travel_distance"],
              "largest_foot_lead": max(abs(lead) for lead in leads)}
result
```

`effector_chains` is empty for a generator that names no effector bones. Then take the two upper leg bones and the two foot bones from `bone_names` of `get_targets` and set `bone_names` in the script to them, upper left, upper right, left foot, right foot.

State, motion, target errors and the loop check in one call, see `verify_animation` in [Workflow tools](#workflow-tools). Continues `quick_start`:

<!-- recipe: verify_workflow -->
```python
import animgenoffline_agent

scripting = animgenoffline_agent.scripting()
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
section = scripting.get_generated_animation_sections(sequence)[0]
animgenoffline_agent.verify_animation(section, True)
```

`needs_regenerate` true means the numbers describe an old animation. How exactly a target is met depends on the pose generator: full body keys are typically met to a fraction of a centimeter, effector and transform targets within a few centimeters, and a retargeted character adds the error of the retarget.

## Variations

A pose generator can produce several variations per generation. The number is a generator property, named by `variation_count_property` in `pose_generator` of `describe_section` and in `list_pose_generator_classes`, with its value in `variation_count`. An empty name means the generator makes one animation. The random seed of a generator is named the same way by `seed_property`, also in `list_pose_generator_classes`, with its value in `seed` (in the class listing the value a new generator starts with), an empty name and a null value when it has none, and another seed gives another take of the same inputs, see the miss rules in [Verifying motion numerically](#verifying-motion-numerically). The generation report and the status give `num_variations` and `active_variation`, and so does `describe_section(section)["generation"]`. Two different counts: `num_variations` is how many variations were generated and are stored, 0 before the first generation, and `variation_count` is how many the next generation asks for. A generator can make fewer than asked, so after generating read `num_variations`. `set_active_variation(section, variation_index)` makes the stored variation with that zero based index the active one and bakes it onto the character. Reads and exports use the active variation. Switching does not outdate the section.

<!-- recipe: variations -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Variations")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
scripting.set_movement_source(section, unreal.AnimGenOfflineMovementSource.GENERATED_ANIMATION)
property_name = json.loads(
    scripting.describe_section(section))["pose_generator"]["variation_count_property"]
if property_name:
    scripting.set_pose_generator_properties(section, json.dumps({property_name: 2}))
entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
distances = []
for variation_index in range(entry["num_variations"]):
    scripting.set_active_variation(section, variation_index)
    distances.append(
        json.loads(scripting.get_generated_motion_summary(section))["travel_distance"])
status = json.loads(scripting.get_generation_status(section))
{"variation_property": property_name, "status": entry["status"], "error": entry["error"],
 "num_variations": entry["num_variations"], "travel_distances": distances,
 "active_variation": status["active_variation"], "needs_regenerate": status["needs_regenerate"]}
```

## Export

Exports create Anim Sequence assets retargeted to the character, on the skeleton of the character. No dialog is shown. The asset stays unsaved in memory unless `save=True`. An existing Anim Sequence at the path is overwritten, which the result reports. Everything is checked before the existing asset is touched. Paths are package paths such as `/Game/Animations/Walk`.

- `export_animation(section, output_asset_path="", save=False)` exports the active variation and returns `{"asset", "saved", "replaced_existing", "num_frames", "num_keys", "frame_rate", "duration_seconds"}`. `asset` is the object path, load it with `unreal.load_asset`, and its length is `duration_seconds` of the result or `get_play_length()` of the loaded asset. A given path also becomes the output asset of the section. An empty path uses the output asset of the section.
- `export_animation_range(section, start_frame, end_frame, output_asset_path, save=False)` exports a frame range of the active variation as its own asset. Its first key is the pose of `start_frame` and its last key the pose of `end_frame`, so a range between two equal poses loops. The result adds `start_frame`, `last_frame`, `end_frame_exclusive`, `requested_start_frame`, `requested_end_frame`, `rounded` and `has_closing_key`. The range is made of whole generated frames, so `rounded` is true when the frames snapped because the display rate differs from the rate of the animation. `end_frame` may be the exclusive end of the section, where the animation has no frame: the asset then ends on the last generated frame and `has_closing_key` is false. With Start At Origin the first frame of the range is at the origin. The output asset of the section stays as it was.
- `export_all_variations(section, output_asset_path_prefix="", save=False)` exports every stored variation as `prefix_0`, `prefix_1` and so on and returns `{"num_exported", "assets": [...]}` with `variation_index` in each entry, the zero based index of the exported variation (`variation` holds the same value for older scripts). The active variation and the output asset stay as they were.
- `export_all_animations(sequence, save=False)` exports every section that is included in batch export, has a generated animation and has an output asset. It returns `{"num_exported", "num_skipped", "num_failed", "sections": [{"section", "status": "exported|skipped|failed", "asset", "saved", "replaced_existing", "reason"}]}` with the skip reasons `excluded_from_batch_export`, `not_generated`, `no_closed_range`, `requires_main_mesh_bake` and `no_output_asset`.
- The export settings of a section are read from `describe_section(section)["export"]`: `include_in_batch_export`, `start_at_origin`, `output_asset`, `output_asset_path`, `output_asset_name` and `can_export`. On a character from `add_character` or `create_animation` the output names stay empty until the first export with a path or `set_export_settings` sets one. Batch import sets them.
- `set_export_settings(section, settings_json)` changes only the settings the JSON object names, without outdating the section (undoing the call can): `include_in_batch_export`, `start_at_origin` (true exports with the first frame at the origin, false keeps world space) and `output_asset_path`, where null clears the output asset. It returns the `export` object of `describe_section`. Set the output asset with this function or `export_animation`, not with `set_editor_property`.

Continues `quick_start`:

<!-- recipe: export_full -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
section = scripting.get_generated_animation_sections(sequence)[0]
json.loads(scripting.export_animation(section, "/Game/AgentGuideCheck/Guide_Walk"))
```

A range of one second. Continues `quick_start`:

<!-- recipe: export_range -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
section = scripting.get_generated_animation_sections(sequence)[0]
description = json.loads(scripting.describe_section(section))
range_start = description["start_frame"] + 30
range_end = range_start + int(description["display_rate"])
json.loads(scripting.export_animation_range(
    section, range_start, range_end, "/Game/AgentGuideCheck/Guide_WalkPart"))
```

Continues `quick_start`:

<!-- recipe: export_variations -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
section = scripting.get_generated_animation_sections(sequence)[0]
result = json.loads(scripting.export_all_variations(
    section, "/Game/AgentGuideCheck/Guide_Variation"))
{"num_exported": result["num_exported"],
 "assets": [[entry["variation_index"], entry["asset"]] for entry in result["assets"]]}
```

The batch export of a sequence, with the settings set first. Continues `quick_start`:

<!-- recipe: export_batch -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_QuickStart")
section = scripting.get_generated_animation_sections(sequence)[0]
settings = json.loads(scripting.set_export_settings(section, json.dumps(
    {"output_asset_path": "/Game/AgentGuideCheck/Guide_Batch", "include_in_batch_export": True})))
result = json.loads(scripting.export_all_animations(sequence))
{"output_asset_path": settings["output_asset_path"], "can_export": settings["can_export"],
 "num_exported": result["num_exported"], "num_skipped": result["num_skipped"],
 "sections": result["sections"],
 "needs_regenerate": json.loads(scripting.get_generation_status(section))["needs_regenerate"]}
```

## Looping animations

A loop needs the same pose and the same speed at its first and its last frame. Generate once, capture a pose of the generated animation as a full body target, copy it to a later frame and generate again. Check the two frames with `get_generated_pose_difference`, then export the range between them. Put both frames inside the motion, away from the first and the last frame of the section: a generated motion often starts from a stand and can slow down toward its end, and a loop from that pose starts and ends almost standing, so its seam speeds are far below the walk. The recipe walks a straight path at 140 cm/s for five seconds, starts the loop between 1.0 and 1.5 seconds in, where the pelvis speed before and after the frame match, and makes it three seconds long, so the loop also ends before the last frame.

The first generation is there only to get a natural pose to repeat, because a key on a section without an animation stores the pose the character shows, often the reference pose. Skip it when the section already has a generated animation, for example from an earlier step of the task, and capture from that one: then one generation makes the loop. Keep it when the section is new, since a loop between two reference poses starts and ends in that pose. A text alone does not make the ends equal, so always key them.

- With `follow_character` true the copy travels with the character, so the loop moves on. In Sequencer mode it lands where the path is at the end. In GeneratedAnimation mode it follows the current generated motion, or pass the travel per cycle in `character_space_offset`.
- With `follow_character` false the copy has the same world transforms as the source, for a loop in place.
- A loop over the whole section is the same recipe with `loop_start` at `start_frame` and `loop_end` at the `last_frame` of the section. Its ends are where a generated motion tends to start from a stand or slow down, so its seam speeds can be far below the walk. Loop the whole section only when that is what is asked, otherwise loop inside it.
- Check two seam speeds: the stride speeds over one stride (`stride_speed_a`, `stride_speed_b`) and the edge speeds of the pelvis over about 0.1 seconds (`edge_speed_a`, `edge_speed_b`). A loop with equal poses and stride speeds a few percent apart read 16 percent apart at its edges, because its two ends sat at different phases of the step. The recipe walks a path at one speed, which kept the stride speeds within 1.3 to 5 percent. It starts the loop at a frame where the pelvis moves at the same speed in the 0.1 seconds before and after it, because the loop end then arrives as the motion arrived at the start: in one run the chosen start read 2.5 percent at the edges and 5.0 over the stride, where a start one second in read 5.2 and 1.3. Keys at the frames next to the start, copied next to the end, made the edges worse (8.6 percent), so do not add those. With `GeneratedAnimation` movement the generator chooses the speed, which drifted over the loop, 7.8 percent over the stride in one check, so give a loop a path at one speed.
- End a loop export before the last generated frame. A range that ends at the end of the animation has no frame after it, so its last key repeats the one before, `last_key_repeats_previous` of `get_animation_loop_seam` is true, and the end slows.

<!-- recipe: loop -->
```python
import json
import math

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
feature = unreal.AnimGenOfflineCharacterFeature
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Loop")
section = scripting.add_character(
    sequence, create_spline=feature.DISABLED, setup_control_rig=feature.DISABLED)
# A path at one speed gives the loop the same stride speed at both ends.
scripting.generate_trajectory(section, unreal.AnimGenOfflineStraightTrajectoryGenerator,
                              '{"Mode": "Duration", "Duration": 5, "SpeedProfile": {"Speed": 140}}')
description = json.loads(scripting.describe_section(section))
rate = description["display_rate"]
first = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
# The loop starts where the pelvis moves at the same speed just before and just after the frame,
# chosen within half a second from 1 s into the section, so the seam has no jump at its edges.
reach = max(1, round(0.1 * rate))
frames = list(range(description["start_frame"] + round(rate) - reach,
                    description["start_frame"] + round(1.5 * rate) + reach + 1))
read = json.loads(scripting.get_generated_bone_transforms(section, frames, [], True))
pelvis = [sample["bones"][read["bone_names"][0]]["location"] for sample in read["frames"]]


def edge_gap(index):
    before_step = math.dist([pelvis[index - reach]["x"], pelvis[index - reach]["y"]],
                            [pelvis[index]["x"], pelvis[index]["y"]])
    after_step = math.dist([pelvis[index]["x"], pelvis[index]["y"]],
                           [pelvis[index + reach]["x"], pelvis[index + reach]["y"]])
    return abs(after_step - before_step) / max(after_step, before_step, 1e-6)


best_index = min(range(reach, len(frames) - reach), key=edge_gap)
loop_start = frames[best_index]
loop_end = loop_start + round(3 * rate)
before = json.loads(scripting.get_generated_pose_difference(section, loop_start, loop_end, []))
scripting.add_pose_target_channel_keys(section, ["FullBody"], [loop_start], True)
scripting.copy_target_pose(section, loop_start, loop_end)
second = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
after = json.loads(scripting.get_generated_pose_difference(section, loop_start, loop_end, []))
exported = json.loads(scripting.export_animation_range(
    section, loop_start, loop_end, "/Game/AgentGuideCheck/Guide_Loop"))
seam = json.loads(scripting.get_animation_loop_seam(unreal.load_asset(exported["asset"])))
{"first": first["status"], "second": second["status"], "loop_frames": [loop_start, loop_end],
 "start_edge_gap_percent": round(100.0 * edge_gap(best_index), 1),
 "difference_before": before["max_position_difference"],
 "difference_after": after["max_position_difference"], "cycle_length": after["root_distance"],
 "section_stride_speeds": [after["stride_speed_a"], after["stride_speed_b"],
                           after["stride_speed_difference_percent"]],
 "section_edge_speeds": [after["edge_speed_a"], after["edge_speed_b"],
                         after["edge_speed_difference_percent"]],
 "asset": exported["asset"],
 "duration_seconds": exported["duration_seconds"], "has_closing_key": exported["has_closing_key"],
 "asset_stride_speeds": [seam["stride_speed_start"], seam["stride_speed_end"],
                         seam["stride_speed_difference_percent"]],
 "asset_edge_speeds": [seam["edge_speed_start"], seam["edge_speed_end"],
                       seam["edge_speed_difference_percent"]],
 "last_key_repeats_previous": seam["last_key_repeats_previous"],
 "asset_max_rotation_difference": seam["max_rotation_difference"]}
```

The speed on both sides of the seam is read with `get_generated_pose_difference`, which gives the root velocity leaving the earlier frame and arriving at the later one, each over a window: `speed_a`, `speed_b`, `speed_difference` (`speed_b` minus `speed_a`) and `speed_difference_percent` (of the faster). Its last argument `velocity_window_seconds` is 0 by default, which measures over 1 second, about one stride, kept within half the frames between the two frames so the two windows never overlap. A positive number is used as given, clamped to the animation. The result reports the window used in `velocity_window_seconds` and `velocity_window_frames`, and what was asked in `requested_velocity_window_seconds` (null for the default). `get_animation_loop_seam(anim_sequence, velocity_window_seconds=0.0)` checks an exported asset the same way, first key against last key, the default window within half the keys: `{"animation", "skeleton", "num_keys", "frame_rate", "duration_seconds", "root_bone", "root_is_animated", "velocity_window_seconds", "velocity_window_frames", "requested_velocity_window_seconds", "root_velocity_start", "root_velocity_end", "speed_start", "speed_end", "speed_difference", "speed_difference_percent", "velocity_difference", "root_travel", "root_yaw_change", "num_bones", "max_rotation_difference", "mean_rotation_difference", "max_rotation_bone", "pelvis_bone", "pelvis_height_start", "pelvis_height_end", "pelvis_height_difference"}`, where the root velocities are `{"x", "y", "speed", "world"}` with x and y in root bone space. It also has the stride fields `stride_speed_start`, `stride_speed_end`, `stride_speed_difference` and `stride_speed_difference_percent`, the edge fields `edge_speed_start`, `edge_speed_end`, `edge_speed_difference`, `edge_speed_difference_percent`, `edge_window_seconds`, `edge_window_frames` and `edge_speed_bone`, the pelvis in the space of the asset over about 0.1 seconds after the first and before the last key, and `last_key_repeats_previous`. The root speed of single frames swings with the steps, so judge a seam by these fields, never by your own reads over a few frames.

## Batch import

`batch_import_anim_trajectories(sequence, anim_sequences, skeletal_mesh=None, pose_generator_class=None, auto_arrange=True, padding=150.0, export_folder="", start_at_origin=True, include_in_batch_export=True)` adds one character per animation sequence, like the Import button of the Batch Import window, and returns the new sections in input order. Every character gets a spline with the root motion trajectory of its animation sequence and an imported trajectory generator that points at it. The path follows the root of the source at every frame, in place, speed and facing, also where the root turns while it stands. Nothing is generated or exported yet. The whole batch is one undo step.

- `skeletal_mesh` and `pose_generator_class` apply to every character, None means the generator mesh and the default generator. The class must be a registered pose generator.
- `auto_arrange` spreads the characters out so their trajectories do not overlap, `padding` is the spacing in centimeters.
- `export_folder` is the content folder for the default output asset of each section, named after its animation sequence plus `_Exported`. Empty means `/Game`. Every final path is checked before anything is imported.
- Then generate everything with `generate_all_animations_async` and export with `export_all_animations`.

Continues `export_full`:

<!-- recipe: batch_import -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
sequence = scripting.open_or_create_level_sequence("/Game/AgentGuideCheck/LS_Guide_Batch")
sections = scripting.batch_import_anim_trajectories(
    sequence, [unreal.load_asset("/Game/AgentGuideCheck/Guide_Walk")], None, None, True, 200.0,
    "/Game/AgentGuideCheck")
result = []
for section in sections:
    description = json.loads(scripting.describe_section(section))
    result.append({"section": section.get_path_name(),
                   "trajectory_generator": description["trajectory_generator"]["display_name"],
                   "output_asset_path": description["export"]["output_asset_path"],
                   "path_length": json.loads(scripting.get_character_path(section))["path_length"]})
result
```

## Settings and Live Updates

`get_settings(include_info=True)` returns every setting once, and `get_settings(False)` leaves out the long `info` block and is otherwise the same: `{"live_update_enabled", "editor_settings": {name: value}, "user_state": {name: value}, "global_settings": {id: value}, "info": {name or id: {"group", "display_name", "type", "category", "tooltip", "editable", "read_only", "is_secret", "edit_condition", "enum_values", "clamp_min", "clamp_max", "object_class", "settings_object", "property"}}}`. `editor_settings` are the project wide options keyed by C++ property name, among them the Add Character Defaults. `user_state` is the per user state. `global_settings` are the toggles that AnimGenOffline and the generator plugins register for the Sequencer and viewport menus, keyed by setting id. `info` describes each name and its `group` says which of the three holds it, empty for the top level `live_update_enabled`. So a value is read as `settings["editor_settings"][name]`, never as `settings[name]`. A full report of the settings lists all three groups with every name and value. The settings of a generator plugin are not here: its own subsystem and skill have them.

`set_settings(settings_json)` takes a JSON object of names and values that lists only the settings to change, saves them and returns all settings. Changed project wide editor settings go to the per user config of the project, `EditorPerProjectUserSettings.ini` below `Saved/Config`, never to the default config file of the project. A value set by script therefore applies to this user only, while the Project Settings window still writes the project default. A name is a property name, a setting id or `live_update_enabled`, given flat, without the group. The result of `get_settings` can be edited and passed back. Everything is checked before anything changes: an unknown name, a value of the wrong type or a config file that is read only raises an error. Settings are saved at once and are no undo step: read the old values first, change only what a task asks for and report old and new values. When a task asks to read, list or compare settings, write out every name with its value before and after, not a selection and not only whether they are equal.

Change a setting and read it back, here `live_update_enabled`, which is stored for the user only. A property name of `editor_settings` goes into the JSON the same way, flat, and is read back under its group. The script sets the old value back, also when the change raises:

<!-- recipe: settings_change -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
old_value = json.loads(scripting.get_settings())["live_update_enabled"]
try:
    changed = json.loads(scripting.set_settings(json.dumps({"live_update_enabled": not old_value})))
finally:
    restored = json.loads(scripting.set_settings(json.dumps({"live_update_enabled": old_value})))
{"old": old_value, "changed": changed["live_update_enabled"],
 "restored": restored["live_update_enabled"]}
```

Live Updates. While on, a section that allows auto generate regenerates in the background shortly after one of its inputs changes. `is_live_update_enabled()` reads it, `set_live_update_enabled(enabled)` sets it and saves the choice for the user. Scripted generation does not need it and works with it off. With it on, a script that edits will find jobs already queued, and the generate functions wait for those. `set_section_options` with `auto_generate_on_change` false keeps one section out of it.

<!-- recipe: settings_read -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
settings = json.loads(scripting.get_settings())
{"live_update_enabled": settings["live_update_enabled"],
 "editor_settings": settings["editor_settings"],
 "global_setting_ids": list(settings["global_settings"]),
 "boolean_settings": {name: [info["group"], info["display_name"]]
                      for name, info in settings["info"].items() if info["type"] == "bool"}}
```

<!-- recipe: live_updates -->
```python
scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
before = scripting.is_live_update_enabled()
scripting.set_live_update_enabled(False)
during = scripting.is_live_update_enabled()
scripting.set_live_update_enabled(before)
{"before": before, "during": during, "restored": scripting.is_live_update_enabled()}
```

After a generation the editor can move the playhead, change the playback range, focus Sequencer and zoom, depending on editor settings. A script that relies on the playhead or the playback range should read them again after generating, or turn those settings off through `set_settings`. Console variables are plain Unreal Python: `unreal.SystemLibrary.execute_console_command(None, "<name> <value>")`.

## Workers

Pose generators that generate in the background run in an inference worker, a separate process that loads the model. There is one worker per such generator and it starts on the first generation.

`get_worker_status()` returns `{"workers": [{"script", "generator_class", "generator_display_name", "is_running", "is_exiting", "model_state", "model_detail_flags", "vram_bytes", "status", "status_code", "status_text", "status_detail", "progress"}], "total_vram_bytes", "editor_vram_bytes", "vram_used_bytes", "is_generating"}`.

- `model_state` is what the worker itself reports about its model: `not_reported`, `not_loaded`, `loading` or `loaded`. It is never derived from memory use, so decide by it. `model_detail_flags` are bits the generator defines for a loaded model, explained in the guide of the generator (`agent_guide_file` of `list_pose_generator_classes`).
- `status` is `not_started`, `idle`, `running`, `done`, `error` or `canceled`. `status_text` is the current phase in words.
- `vram_bytes` is the GPU memory the worker has allocated, or null while it is not running. `total_vram_bytes` is that of all workers, `editor_vram_bytes` that of the editor process, and `vram_used_bytes` their sum.
- `is_running` tells whether the worker process is alive. `is_exiting` tells that the worker was shut down and its process has not ended yet: it takes no work and holds no model.
- `is_generating` tells whether any generation is queued or running.

`shutdown_workers()` cancels every generation, stops all workers and frees their models and GPU memory. A waiting generate call then reports its sections as `canceled`. It is safe when nothing runs. The next generation starts its worker again, which takes longer because the model loads again.

<!-- recipe: workers -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
status = json.loads(scripting.get_worker_status())
{"workers": [{"generator": worker["generator_display_name"], "status": worker["status"],
              "is_running": worker["is_running"], "model_state": worker["model_state"],
              "vram_bytes": worker["vram_bytes"]} for worker in status["workers"]],
 "vram_used_bytes": status["vram_used_bytes"], "is_generating": status["is_generating"]}
```

<!-- recipe: workers_shutdown -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
scripting.shutdown_workers()
status = json.loads(scripting.get_worker_status())
{"model_states": [worker["model_state"] for worker in status["workers"]],
 "running_workers": len([worker for worker in status["workers"] if worker["is_running"]]),
 "is_generating": status["is_generating"]}
```

## Undo

- Every mutating subsystem function that edits a sequence is one undoable transaction, closed when the call returns: adding or removing a character including its rig, each property change, each target edit with its rig keys, a path with the keys it cleared, clearing an animation. A call that changes nothing records none, and a call that fails undoes itself.
- Settings, favorites and creating a level sequence are no undo steps, except a favorite thumbnail capture. Undoing an input edit makes the section outdated again, and so can undoing a section option or an export setting.
- A finished generation of the generate functions is one undo step, named Generate Animation, so a following undo takes the new animation away first. That undo brings back what the section had before the generation, its previous animation or none, together with its `needs_regenerate` of that moment. After undoing the first generation the section has no animation (`has_animation` false) and is outdated (`needs_regenerate` true), so a generate call without force generates it again. A redo brings the generated animation back with `needs_regenerate` false.
- Undo of a path leaves the character free where it was before the path. Undo of `remove_character` brings the character back, with its actor.
- A script undoes the last step with `unreal.SystemLibrary.execute_console_command(None, "TRANSACTION UNDO")`.
- A script without a top level `await` wraps everything it does in one transaction named Execute Python script, so one undo reverts the whole script. A script with a top level `await` leaves each call as its own step. As a tool call, each call is its own step.
- Read the undo history with the editor tool `EditorToolset.UndoHistoryToolset.GetRecentTransactions`.

<!-- recipe: undo_history -->
```python
transactions = await call_tool(
    "EditorToolset.UndoHistoryToolset.GetRecentTransactions", count=5)
transactions
```

## Troubleshooting

| Symptom | Cause | Fix |
| --- | --- | --- |
| The character stands still, travel of a few centimeters | Movement Source is Sequencer and the character has no path. The status has `AnimGenOffline.NoPathInSequencerMode` | `set_movement_source` with `GENERATED_ANIMATION`, or `set_character_path` |
| The description has no effect | Keys are ignored while a text is set (`keys_ignored`), the first key is not on the start frame, or the generator does not take the shared description | `set_anim_description_keys` clears the text. Key the first text on `start_frame`. Check `supports_anim_description` |
| `up_to_date` although something changed | The edit was plain Python outside a transaction | Use the subsystem function, or `force=True` |
| `blocked` | The section cannot generate | Read `error` and the warnings with `blocks_generation` in the status: no pose generator, no skeletal mesh, no closed range, a blocking generator warning |
| `failed` | The worker or the bake failed | Read `error` and `get_worker_status()`. `shutdown_workers()` restarts the worker on the next generation |
| `completed` false | The wait limit passed | Await the generate function again to join, or poll `get_generation_status` |
| The call times out in the client | `max_wait_seconds` is above the client timeout | Lower it and join |
| `add_character` raises about several rigs, or sets up a rig nobody asked for | The project default asks for a Control Rig | Pass `setup_control_rig` `DISABLED`, a rig asset or `use_fk_controls` |
| A call is refused because a sequence generates | It needs another level sequence in Sequencer | Finish one sequence first, or cancel |
| Error: target transforms need GeneratedAnimation | `add_target_location_keys` in Sequencer mode | `set_movement_source` first |
| A target pose is a T pose | A new key stores the shown pose, not the generated animation | Shape it, or use `add_keys_from_generated_pose` or `from_generated_pose=True` |
| Error: a hand or foot is out of reach | The limb cannot stretch that far, or its limb bones are edited or pinned in the same call | Move it less, do not pin it, leave the limb bones out |
| Error: target keys behind the new end | `set_character_path` or `set_section_range` would leave keys outside | Remove or move the keys, or `clear_target_keys=True` |
| A scripted pose changed | A person edited the rig on that frame in edit mode, or the path moved the character | Expected. `apply_target_pose_to_control_rig` shows the stored pose on the rig again |
| `remove_character` destroyed an actor of the level | A sequence saved before the ownership rule, where a track added to that actor still owns it | Undo brings it back. Read `owns_actor` first, or use `remove_generated_animation_track` |
| A full body target reads a few millimeters off | Helper bones are part of `full_body` in `get_target_errors` | Look at `worst_bone`, judge by `mean_position_error` and the effector errors |
| `needs_regenerate` is true after an undo | The undo took back a generation of an outdated section, or a section option or an export setting, whose undo counts as an edit | Expected. Generate again when the animation has to be up to date |
| Frame numbers do not fit a new sequence | It took the display rate of the project | Pass a rate to `open_or_create_level_sequence`, or work in seconds with `set_section_duration` |
| The skill of a generator cannot be loaded | It is registered but not installed | `agent_skill_exists` is false, read the properties with `get_pose_generator_properties` |
| A trajectory call is refused | The settings make no path: a property its mode hides, a turn faster than 360 degrees per second, holds and turns that leave no time to move, speed 0 in the mode `Distance` | Read the reason, it names the value to send for a hidden property. Nothing was changed |
| The character ends a full turn facing up to 35 degrees off | A full turn on the spot is followed less exactly than a half turn | At most half a turn per turn where the facing after it matters |
| A turn of more than 360 degrees is refused, or reads 360 in `clamped` | A turn on the spot is capped at one full turn | It cannot be done as one turn on the spot |
| The generated facing runs ahead on a circle | Facing along a tight curve | A larger radius, or a fixed `Facing` (`World` or `Character`). Verify by position |
| The speed of single frames swings | The root speed follows the steps | Read speed over a window of the motion summary |
| Heading reads zero while the character turns | `root.rotation.yaw` was used | Use `facing_yaw` |
| Error: the section has no generated animation | A read or an export before a successful generation | Generate first and check `status` |
| A script is rejected before it runs | Nested import, star import, `time.sleep` or a blocking call | Top level imports and `await asyncio.sleep` |
| An argument error in a tool call | A missing array or struct | Send `[]` and full structs |
| Error: the section has no closed range | Its start or end was unbounded with plain Sequencer scripting | `set_section_range` |
| A property value is refused | Property JSON is strict, or its edit condition hides it | Whole numbers for whole number properties, existing asset paths, objects for structs with references |
| A forward walk reads mostly `right_distance` | The character really moves sideways: the path faces away from its travel, or `facing_axis` does not fit the mesh | Read `path_warnings` for `AnimGenOffline.PathFacingOffTravel`, compare path facing and travel, see [Routes through world points](#routes-through-world-points) |
| Path errors and speed are fine, the body slides, or `AnimGenOffline.PossibleGlide` in `motion_warnings` | The character glides without steps | Generate again with inputs that follow the path less strictly or ask for less speed, as the generator guide says, or with another seed, then read `step_count` and `motion_warnings` again |
| An edit landed on the wrong character | A section was picked by its index in `get_generated_animation_sections` | Pass the character: `get_generated_animation_sections(sequence, character)`, see `section_by_character` |
| A character has two transform tracks | `GeneratedAnimation` movement keys the generated root motion on a track of its own and mutes the authored one | Expected, `transform_tracks` of `describe_character` names their roles |
| A key error on a setting | Settings are nested by group | `settings["editor_settings"][name]` |
| `create_retargeter_assets` is refused | The character is on the skeleton of the generator | Add the character from a mesh with another skeleton |
| The sequence has an extra character | `create_animation` and `add_character` add a new character on every call, also on a rerun or a call made only to read the rate | `get_generated_animation_sections(sequence, name)` for the one to keep, `remove_character(section)` for the other. Read the rate with `describe_level_sequence` |
| A strafe or a backward walk turns or wobbles | A text alone, or only the start and end facing were checked | A straight path with `Direction`, recipe `strafe_straight`, checked with `measure_facing` |
| A turn with target transforms overshoots, spins or keeps turning after the last key | One key per corner, or a section that runs on after the last key | Key the turn densely with a yaw ramp and end the section at the last key, recipe `targets_relative_route` |
| The measured hip drop is far below the offset | The whole walk sank with the key, the generator met part of the offset, or the drop was read against an earlier generation | Keys from the walk before the key, `verify_pose_drop` on the final generation, scale the offset, recipe `pose_mid_walk` |
| A turn moved the facing but not the travel, or the other way round | A turn keyed while the offsets stayed in the old frame | Turn first and give the offset in the turned frame, recipe `targets_relative_route`, and check the last leg with `measure_facing` |
| The character is the generation mesh, not the named one | `create_animation` without `favorite` or `skeletal_mesh`, `character_source` reads `generator_mesh` | Pass the favorite, or the mesh with its asset path, and check `skeletal_mesh` of the report |
| The motion is close but misses one check although the inputs are right | One take of the generator | One retry with another seed, see the miss rules in [Verifying motion numerically](#verifying-motion-numerically) |
| A guide call returns an empty result | The script printed it | End the script with the call |
| A guide name matches nothing | It is no heading, recipe id or function name | The error lists close names, `guide("")` lists the recipe ids |
| A loop has equal poses and stride speeds but jumps at the seam | The two ends sit at different phases of the step, `edge_speed_difference_percent` is high | Start the loop where the pelvis speed before and after the frame match, recipe `loop`, and end the export before the last generated frame |
| Two reads without an edit differ | A field in `volatile_fields`, such as `actor` | Leave the `volatile_fields` out when comparing |
| An aimed arm points sideways, or `AnimGenOffline.DirectionLooksLikeWorldSpace` | A world vector was passed in character space | `unreal.Vector(1, 0, 0)` is forward in character space, or pass the WORLD space |
| A path has no effect, `AnimGenOffline.PathIgnoredInGeneratedMode` | Movement Source is GeneratedAnimation | `set_movement_source` with `SEQUENCER` |
| Error: the section is no longer part of its level sequence | Its character or track was removed | `get_generated_animation_sections(sequence)` lists the sections the sequence holds |

## UI buttons and their functions

What a person clicks and the function a script calls for it. The functions need no click, no selection and no playhead.

| Button or menu entry | Where | Function |
| --- | --- | --- |
| Add Character | AnimGenOffline menu of the Sequencer toolbar | `add_character`, or `add_character_from_favorite` for a favorite of the dialog |
| Create Level Sequence | AnimGenOffline menu | `open_or_create_level_sequence(asset_path)` |
| Batch Import | AnimGenOffline menu | `batch_import_anim_trajectories` |
| Generate, Generate Anims | Sequencer toolbar, AnimGenOffline menu | `generate_all_animations_async(sequence)`, which skips sections that are up to date |
| Generate Animation | Section menu | `generate_animations_async([section])`, with `force=True` to generate a section that is up to date |
| The Generate button while a generation runs | Sequencer toolbar | `cancel_generation()`, or `cancel_generation(section)` for one section |
| Clear Animation | Section menu | `clear_animation(section)` |
| Generate Trajectory | Section menu | `generate_trajectory(section, trajectory_generator_class, properties_json)` |
| Draw Spline | Section menu | `set_character_path(section, world_points, speed)`, a path from points |
| View or edit mode button | Generated Animation track | `set_character_editing(section, editing)`, read with `is_character_editing(section)`. Edit mode needs a Control Rig, `setup_control_rig(section)` adds one |
| Capture button, next to the mode button | Generated Animation track | `add_keys_from_generated_pose(section, frames)`, which keys the Auto Key Channels at each frame instead of at the playhead |
| Set Auto Key Channel | Track menu | `set_auto_key_channels(section, channel_ids)` |
| Export Animation | Section menu | `export_animation(section, output_asset_path)` |
| Export Anims | AnimGenOffline menu | `export_all_animations(sequence)` |
| Live Updates | AnimGenOffline menu | `set_live_update_enabled(enabled)` |
| Editor Preferences | AnimGenOffline menu | `get_settings()` and `set_settings(settings_json)` |
| Pose generator choice in the details panel | Section details | `set_pose_generator(section, pose_generator_class)` |
| Variation choice | Section details | `set_active_variation(section, variation_index)` |
| Capture Thumbnail | Character favorites | `capture_character_favorite_thumbnail(name_or_id)` |
| Delete Selected | AnimGenOffline menu | `remove_character(section)`, or `remove_generated_animation_track(section)` to keep the actor |

## Automatic editor behavior

The UI does these things on its own. The subsystem functions do the same work themselves, plain Python does not.

- Outdated tracking is driven by transactions while the sequence is open in Sequencer. A plain Python edit outside a transaction leaves the section up to date.
- With Live Updates on, the editor regenerates about a third of a second after the last committed edit, never while a transaction is open.
- The UI captures the target of a new key on the next editor tick, from what the viewport shows. The target functions capture at once and in full. A target key added with plain Sequencer scripting shows as `is_stale` until a target function or a generation brings the stored targets up to date, so always use the target functions.
- With an authoring Control Rig, rig edits in edit mode key the rig and the auto key target channels, and capture the frame under the playhead from the rig.
- Dragging a section in Sequencer leaves the spline attachment and its rail keys behind. `set_section_range` moves them.
- Accepting a drawn spline with Yes removes the targets of the old path. `set_character_path` does that only with `clear_target_keys=True`.
- The details panel marks a section outdated for any edit, also for options and export settings. `set_section_options` and `set_export_settings` do not.
- Picking a generator in the details panel can ask whether to swap the character mesh. `set_pose_generator` never asks: `update_character_mesh` is the answer. Both carry over the anim description and the targets the new generator supports.
- A finished generation switches the character to view mode and can move the playhead, change the playback range, focus Sequencer and zoom, depending on settings.
- The Add Character dialog starts from the project defaults and then applies what the user chose last, remembers the settings, records favorite usage and moves the viewport camera. `add_character` follows the project defaults only, so it gives the same result for every user of a project. `add_character_from_favorite` notes the favorite as used, as the dialog does.
- The capture button keys the Auto Key Channels at the playhead. `add_keys_from_generated_pose` does the same for the frames it is given.
- Delete Selected and `remove_character` follow one ownership rule: an actor that was there before the generated animation stays.
- The add track menu leaves a new Generated Animation section without a pose generator. `add_generated_animation_track` gives it the default one.
- Opening a sequence in Sequencer activates the AnimGenOffline edit mode. Every function that needs Sequencer opens the sequence of its section, which replaces the one that was open.
- Edits of the spline or of the actor transform in the viewport have no scripting function. `set_character_path` authors a path from points and `generate_trajectory` from settings. Plain Python edits of those need `force=True`.

## Housekeeping

- A level sequence created by `open_or_create_level_sequence` exists in memory and is unsaved. Save it with `unreal.EditorAssetLibrary.save_loaded_asset(sequence)` when the task asks for a saved asset. The generated animation lives inside the section and is saved with the sequence. `describe_level_sequence` tells whether a sequence was just created, was never saved (`exists_on_disk` false) or has unsaved changes (`is_dirty`).
- Use content folders that exist. Creating an asset under a new content folder makes the editor add a placeholder asset for that folder, which a project under source control marks for add.
- Exports are unsaved unless `save=True`. `create_retargeter_assets` creates unsaved assets.
- Favorites, settings and the Live Updates switch are written to disk at once. Restore what a task changed only for itself.
- `add_character` adds a new character on every call. To continue with an existing one, use `get_generated_animation_sections(sequence)`. `remove_character(section)` takes a character out again, with its actor when the character owns it.
- Workers keep their model in GPU memory between generations. `shutdown_workers()` frees it when a task is done and the memory is needed.
- Close nothing by hand. Functions open and focus the sequence they need.
