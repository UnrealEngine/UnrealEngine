# Kimodo Python agent guide

Kimodo is a pose generator plugin for AnimGenOffline. It registers the pose generator `/Script/Kimodo.KimodoPoseGenerator` (display name Kimodo, the default generator of new characters), a motion diffusion model that turns text prompts plus optional constraints into human motion. This guide covers only what is specific to Kimodo: how prompts work with it, its quality and generator properties, its limits and warning codes, the SOMA skeleton it generates on, its settings and devices, the state of its model, the text encoder cache and what to expect in time. Everything else, such as adding characters, movement and paths, targets, generating and waiting, verifying, variations and export, works the same for every pose generator and is in the AnimGenOffline skill (`AnimGenOfflineSkill`) and in `Experimental/Animation/AnimGenOffline/Documentation/AnimGenOfflinePythonGuide.md` relative to `unreal.Paths.engine_plugins_dir()`. Sections of that guide are named here as AnimGenOffline guide, section name, and `animgenoffline_agent.guide("section name")` returns one.

Strengths and limits, for choosing a generator: Kimodo is strong at text to animation. It takes full body target poses at given frames, end effector goals, target transforms as waypoints in `GeneratedAnimation` movement, Sequencer paths and prompts that switch over time (one action per keyed segment), so it follows a route, a turn and a strafe with a `Direction`. A prompt segment longer than 10 seconds is split into equal automatic parts, so a long section needs no extra keys, and more than 20 keys in one prompt segment degrade the quality and get a warning, counted for the full body channel and for each end effector channel on its own, while target transforms have no limit. A fast path of about 300 cm/s and more can glide with the default quality, so pass the fast path setting of [Prompt writing advice](#prompt-writing-advice) up front. Exact poses come from targets, not from the prompt.

Working with Kimodo takes two subsystems, and every call in this guide is written with its variable so that it is clear where it lives:

```text
scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
kimodo = unreal.get_editor_subsystem(unreal.KimodoScriptingSubsystem)
```

`scripting` has everything that touches a section: characters, the prompt (its anim description), generator properties, targets, generation, warnings. `kimodo` has only what belongs to the Kimodo plugin as a whole: its settings and its model.

Scripts are written for the Python execution tool of the editor (`execute_python`) and follow Python request rules of the AnimGenOffline guide: each call has a fresh namespace with `unreal`, `asyncio` and `call_tool` already there, imports go at the top level, the value of the final expression is returned, top level `await` works and `time.sleep` is rejected. Each code block is one complete script for one call. Most scripts import `animgenoffline_agent`, the module of the AnimGenOffline plugin, to create a character in one call. Every script that creates a level sequence puts it below one folder, the variable `folder` at its top. Nothing is saved to disk.

Read only the sections needed for the current operation. `animgenoffline_agent.guide("section name", "Kimodo")` and the tool `read_guide(section, generator)` of AnimGenOffline return one section of this guide:

- [Scope and access](#scope-and-access): which call lives on which subsystem, tool names, the functions in one table.
- [Prompts](#prompts): one prompt, keyed prompt switches, reading the segments the model gets.
- [Prompt writing advice](#prompt-writing-advice): phrasing that works, what a prompt cannot do, what to use instead.
- [Quality and generator properties](#quality-and-generator-properties): presets, custom quality, guidance, seed, variations, by exact property name.
- [Limits and warnings](#limits-and-warnings): frame rate, shortest and longest section, frame budget, the 20 key limit of target channels, every warning code.
- [Skeleton and bone names](#skeleton-and-bone-names): SOMA bones, facing axis, effector bones, accuracy of targets, verifying a pose.
- [Settings and devices](#settings-and-devices): model placement, text encoder placement and precision, idle unload, what each change costs, switching a device and proving it.
- [Model state and unloading](#model-state-and-unloading): is the model loaded and on which device, did the text encoder run, watching a load, unloading, idle unload.
- [Text encoder cache](#text-encoder-cache): what it holds, reading its size, clearing it.
- [Timings and what to expect](#timings-and-what-to-expect): cold generation, new prompt, cached prompt, stages of a generation.
- [Troubleshooting](#troubleshooting): symptoms, causes and fixes.

## Scope and access

| Task | Subsystem | Calls |
| --- | --- | --- |
| Characters, section range, movement source, paths, targets, generate, wait, cancel, status, verify, variations, export, workers | `scripting` | AnimGenOffline skill and guide |
| The prompt of a section and the segments the model gets | `scripting` | `set_anim_description`, `set_anim_description_keys`, `get_anim_description`, see [Prompts](#prompts) |
| Quality, guidance, seed, variations, transitions | `scripting` | `set_pose_generator_properties` with the Kimodo property names of [Quality and generator properties](#quality-and-generator-properties) |
| Warnings of a section, with the Kimodo codes of [Limits and warnings](#limits-and-warnings) | `scripting` | `get_generation_status`, `describe_section` |
| Devices, precision, idle unload | `kimodo` | `get_settings`, `set_settings` |
| Is the model loaded and where, load it without a generation, unload it, clear the cache | `kimodo` | `get_model_status`, `load_model`, `unload_model`, `clear_text_encoder_cache` |
| What the model did for a generation (devices, did the text encoder run) | `scripting` | `generator_facts` of each section in the report of `generate_animations_async` |

How Kimodo works: it runs in a separate Python worker process that loads two models, the diffusion model of about 1 GB and a Llama 3 text encoder that turns each prompt into one vector (about 6 GB at the default 4 bit precision). The worker starts on the first generation and keeps the model loaded, so later generations are fast, until the model has been idle for `IdleUnloadMinutes` (15 by default), see [Model state and unloading](#model-state-and-unloading). The model samples at 30 frames per second on the SOMA skeleton, and AnimGenOffline retargets the result when the character has another skeleton.

The six functions of the Kimodo subsystem. None of them takes a section:

| Function | Changes | Returns (JSON text) |
| --- | --- | --- |
| `kimodo.get_settings()` | Nothing | `settings`, `configured`, `info`, `hugging_face_token_set` |
| `kimodo.set_settings(settings_json)` | The per user Kimodo settings, saved at once. A placement or precision change stops every inference worker and cancels all generations | The settings plus `changed`, `clamped`, `workers_stopped`, `generation_canceled`, `idle_settings_sent_to_worker`, `idle_settings_pending`, `worker_was_running`, `worker_shut_down`, `worker_exit_pending`, `effects` |
| `kimodo.get_model_status()` | Nothing, never starts the worker | `model_state`, `loaded`, `configured`, `settings_match`, `last_request`, `worker_exit_pending` |
| `kimodo.load_model(timeout_seconds=120.0)` | Loads the model on the configured devices without a generation, starting the worker. Blocks the editor up to the timeout | The model status plus `load_finished`, `load_seconds` |
| `kimodo.unload_model()` | Stops every inference worker and cancels all generations | The model status plus `worker_was_running`, `workers_stopped`, `generation_canceled` |
| `kimodo.clear_text_encoder_cache()` | When the cache holds data: stops every inference worker, cancels all generations, deletes the cache folder | The model status plus `freed_bytes`, `deleted`, `cache_directory`, `worker_was_running`, `workers_stopped`, `generation_canceled` |

- Results use snake_case keys, settings are keyed by their C++ property name and enum values are names. Invalid input raises a script error and changes nothing.
- Each function is also a tool named `Kimodo.KimodoScriptingSubsystem.<FunctionName>`. `SetSettings` takes `settingsJson`, `LoadModel` the optional `timeoutSeconds`, the other four take `{}` and refuse any argument. The result is `{"returnValue": "<JSON text>"}`. The functions of `scripting` are tools named `AnimGenOffline.AnimGenOfflineScriptingSubsystem.<FunctionName>`, see AnimGenOffline guide, Direct tool calls.
- The Python enum types `unreal.KimodoModelPlacement`, `unreal.KimodoTextEncoderPlacement` and `unreal.KimodoTextEncoderPrecision` exist, but the functions take and return the JSON names (`Gpu`, `SystemRam`, `Nf4`), not these types.
- Kimodo tells the generic layer what it supports. Its entry in `scripting.list_pose_generator_classes()` has `agent_skill`, `agent_guide`, `variation_count_property` (`NumVariations`), `seed_property` (`RandomSeed`) with `seed` (777), `supports_anim_description` and `supports_anim_description_keys` (both true) and `default_anim_description` ("Neutral Locomotion").

Check that Kimodo is there and what state it is in, without starting anything:

<!-- recipe: kimodo_probe -->
```python
import json

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
kimodo = unreal.get_editor_subsystem(unreal.KimodoScriptingSubsystem)
classes = json.loads(scripting.list_pose_generator_classes())["pose_generator_classes"]
kimodo_classes = [entry for entry in classes
                  if entry["class_path"] == "/Script/Kimodo.KimodoPoseGenerator"]
settings = json.loads(kimodo.get_settings())
status = json.loads(kimodo.get_model_status())
{"subsystem": kimodo.get_path_name(), "generator": kimodo_classes[0] if kimodo_classes else None,
 "settings": settings["settings"], "configured": settings["configured"],
 "hugging_face_token_set": settings["hugging_face_token_set"],
 "worker_running": status["worker_running"], "model_state": status["model_state"]}
```

One section of this guide by heading. An empty section name returns the overview with the section list:

<!-- recipe: guide_section -->
```python
import animgenoffline_agent

animgenoffline_agent.guide("Prompt writing advice", "Kimodo")
```

A tool call without Python, as tool name and arguments:

<!-- recipe: mcp_get_model_status -->
```json
{
  "tool": "Kimodo.KimodoScriptingSubsystem.GetModelStatus",
  "arguments": {}
}
```

## Prompts

The prompt of a Kimodo section is its anim description. It is set and read with three functions of the AnimGenOffline subsystem, so with `scripting`, not with `kimodo`:

| Call | Effect | Tool arguments |
| --- | --- | --- |
| `scripting.set_anim_description(section, text)` | One prompt for the whole section. It wins over keys while it is set. An empty text clears it | `section`, `text` |
| `scripting.set_anim_description_keys(section, frames, texts)` | Replaces all keys, so the prompt switches at the given frames, and clears a text that would hide them. `[]` and `[]` remove every key and leave the text alone | `section`, `frames`, `texts` |
| `scripting.get_anim_description(section)` | Nothing. Reads text, keys and the segments the model gets | `section` |

All three return the same JSON, here for a Kimodo section with two keys:

```text
{"section": "<path>", "supported": true, "supports_keys": true,
 "source": "keys", "text": "", "text_property": "AnimDescriptionOverride",
 "default_text": "Neutral Locomotion", "keys_channel": "AnimDescriptionChannel",
 "keys": [{"frame": 0, "text": "A person walks forward."}, {"frame": 90, "text": "A person jumps."}],
 "keys_ignored": false,
 "segments": [{"start_frame": 0, "last_frame": 89, "end_frame_exclusive": 90, "end_frame": 90,
               "text": "A person walks forward.", "num_model_frames": 90, "seconds": 3.0,
               "auto_split": false, "source_segment": 0, "source_key_index": 0},
              {"start_frame": 90, "last_frame": 149, "end_frame_exclusive": 150, "end_frame": 150,
               "text": "A person jumps.", "num_model_frames": 60, "seconds": 2.0,
               "auto_split": false, "source_segment": 1, "source_key_index": 1}],
 "start_frame": 0, "last_frame": 149, "end_frame_exclusive": 150, "end_frame": 150,
 "num_model_frames": 150, "model_frame_rate": 30,
 "warnings": [{"code", "message", "blocks_generation", "channel", "num_keys"}]}
```

- `source` says where the next generation takes the prompt from: `text` (a text that is not empty wins), otherwise `keys`, otherwise `default`, which for Kimodo is "Neutral Locomotion".
- `segments` is exactly what the model gets, in time order, covering the section. Check it after every change. Frames are display rate frames, `num_model_frames` and `seconds` give the length at the 30 fps of the model. A key without text is skipped, every other key starts a segment, also a key with the same text as the one before, and the first segment always starts at the section start. A segment longer than 10 seconds (300 model frames) is split into equal parts that differ by at most one frame, longer first: those parts have `auto_split` true, `source_segment` the index of the segment before the split and `source_key_index` the key it comes from, null for a text or the default. A 25 second walk with one text becomes three automatic parts of about 8.3 seconds.
- `keys` are the stored keys, also while a text hides them. `keys_ignored` is then true and `warnings` holds `AnimGenOffline.AnimDescriptionKeysIgnored`, which never blocks. Clear the text with `scripting.set_anim_description(section, "")`, or call `set_anim_description_keys`, which clears it.
- `warnings` are the warnings of the section, the same list as in `get_generation_status`, so a target channel over its key limit shows right in the result of the setter, see [Limits and warnings](#limits-and-warnings).
- `frames` are display rate frames inside the section, each frame once, in any order, with one text per frame. No text may be empty. Put the first key on the start frame of the section. A frame outside the section, a repeated frame, an empty text and lists of different length raise an error and change nothing.
- Both setters trim the text, are one undo step and mark the section outdated, so the next generation needs no force. Setting the text the section already has changes nothing.
- A new character gets its prompt in the call that creates it: `create_animation(..., texts=[text])` calls `scripting.set_anim_description`, `texts` with `text_frames` calls `scripting.set_anim_description_keys`, and the `anim_description` of the report is read with `describe_section` after the generation, so it has no `section` and no `warnings`. AnimGenOffline guide, Anim descriptions, has the functions for every generator.
- For Kimodo the text is stored in the generator property `AnimDescriptionOverride` (`text_property`) and the keys on the string channel `AnimDescriptionChannel` (`keys_channel`). The generic `set_text_channel_keys` also reaches the keys channel, but it does not trim, does not refuse an empty text and does not clear a text that hides the keys, so use `set_anim_description_keys`.
- `scripting.describe_section(section)["anim_description"]` holds the same object without `section` and `warnings`.

A new character with one prompt, generated and measured, in one call:

<!-- recipe: prompt_single -->
```python
import animgenoffline_agent

folder = "/Game/AgentGuideCheck"
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Prompts", duration_seconds=3.0,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator",
    texts=["A person walks forward."])
entry = report["generation"]["sections"][0]
motion = report["motion"] or {}
{"section": report["section"], "source": report["anim_description"]["source"],
 "segments": report["anim_description"]["segments"], "status": entry["status"],
 "error": entry["error"], "seconds": entry["seconds"],
 "travel_distance": motion.get("travel_distance"),
 "forward_distance": motion.get("forward_distance"),
 "start_facing_yaw": motion.get("start_facing_yaw"), "generator_facts": entry["generator_facts"]}
```

`create_animation` adds a character with the Kimodo generator on its own mesh, sets Movement Source to `GeneratedAnimation` so the prompt can move the character, sizes the section, sets the prompt, generates and returns the anim description, the generation report with `generator_facts` and the motion summary. With Movement Source `Sequencer` a character without a path stays in place whatever the prompt says, see AnimGenOffline guide, Movement. For a section that exists the same is `scripting.set_anim_description(section, prompt)` followed by `json.loads(await scripting.generate_animations_async([section]))`.

Two prompts that switch after three seconds, with the motion of each segment measured separately:

<!-- recipe: prompt_keys -->
```python
import json
import math
import animgenoffline_agent

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
folder = "/Game/AgentGuideCheck"
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Prompts", duration_seconds=5.0,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator", generate_animation=False)
section = animgenoffline_agent.find_section(report["section"])

# Keys take display rate frames, so convert the switch time with the rate of the sequence.
switch_seconds = 3.0
start_frame = report["start_frame"]
frames_per_second = (report["end_frame_exclusive"] - start_frame) / report["duration_seconds"]
switch_frame = start_frame + int(round(switch_seconds * frames_per_second))
description = json.loads(scripting.set_anim_description_keys(
    section, [start_frame, switch_frame], ["A person walks forward.", "A person jumps."]))

entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
measured = []
if entry["has_animation"]:
    baked = json.loads(scripting.get_generated_bone_transforms(section, [], ["Hips"], True))
    for segment in description["segments"]:
        frames = [frame for frame in baked["frames"]
                  if segment["start_frame"] <= frame["frame"] < segment["end_frame_exclusive"]]
        first_location = frames[0]["root"]["location"]
        last_location = frames[-1]["root"]["location"]
        measured.append({
            "text": segment["text"],
            "frames": [segment["start_frame"], segment["end_frame_exclusive"]],
            "root_travel_cm": round(math.hypot(last_location["x"] - first_location["x"],
                                               last_location["y"] - first_location["y"]), 1),
            "highest_hips_cm": round(
                max(frame["bones"]["Hips"]["location"]["z"] for frame in frames), 1)})
{"source": description["source"], "status": entry["status"], "error": entry["error"],
 "seconds": entry["seconds"], "segments": measured}
```

How text, keys and the default replace each other, without generating:

<!-- recipe: prompt_sources -->
```python
import json
import animgenoffline_agent

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
folder = "/Game/AgentGuideCheck"
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Prompts", duration_seconds=4.0,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator", generate_animation=False)
section = animgenoffline_agent.find_section(report["section"])
start_frame = report["start_frame"]
middle_frame = (start_frame + report["end_frame_exclusive"]) // 2

steps = {}
steps["new_section"] = json.loads(scripting.get_anim_description(section))
steps["keys_set"] = json.loads(scripting.set_anim_description_keys(
    section, [start_frame, middle_frame],
    ["A person walks forward.", "A person sits down on the floor."]))
steps["text_set"] = json.loads(scripting.set_anim_description(section, "A person dances."))
steps["text_cleared"] = json.loads(scripting.set_anim_description(section, ""))
steps["keys_removed"] = json.loads(scripting.set_anim_description_keys(section, [], []))
{name: {"source": step["source"], "keys_ignored": step["keys_ignored"],
        "segment_texts": [segment["text"] for segment in step["segments"]],
        "num_keys": len(step["keys"]),
        "warning_codes": [warning["code"] for warning in step["warnings"]]}
 for name, step in steps.items()}
```

A sequence with another display rate. Keys are display rate frames while the model counts 30 frames per second, so read the model frames of each segment back:

<!-- recipe: prompt_other_frame_rate -->
```python
import json
import animgenoffline_agent

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
folder = "/Game/AgentGuideCheck"
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Prompts24", duration_seconds=5.0, frames_per_second_override=24.0,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator", generate_animation=False)
section = animgenoffline_agent.find_section(report["section"])
start_frame = report["start_frame"]
frames_per_second = (report["end_frame_exclusive"] - start_frame) / report["duration_seconds"]
switch_frame = start_frame + int(round(3.0 * frames_per_second))
description = json.loads(scripting.set_anim_description_keys(
    section, [start_frame, switch_frame], ["A person walks forward.", "A person sits down."]))
{"section_frames": [description["start_frame"], description["end_frame_exclusive"]],
 "num_model_frames": description["num_model_frames"],
 "model_frame_rate": description["model_frame_rate"],
 "segments": [{"display_frames": [segment["start_frame"], segment["end_frame_exclusive"]],
               "num_model_frames": segment["num_model_frames"], "seconds": segment["seconds"]}
              for segment in description["segments"]]}
```

The same as a tool call. Note the toolset: it is the AnimGenOffline one. Replace the `refPath` with the `section` value an earlier call returned, here for a section of 90 frames:

<!-- recipe: mcp_set_anim_description_keys -->
```json
{
  "tool": "AnimGenOffline.AnimGenOfflineScriptingSubsystem.SetAnimDescriptionKeys",
  "arguments": {
    "section": {"refPath": "<section path>"},
    "frames": [0, 45],
    "texts": ["A person walks forward.", "A person jumps."]
  }
}
```

## Prompt writing advice

Kimodo was trained on a large set of motion capture clips of people (about 700 hours according to the README of the model) with natural language descriptions of the clips. It understands descriptions of what a body does. It knows nothing about the level, props, other characters or numbers. Typical prompts are "A person walks forward.", "An old person shuffles forward.", "A person sneaks forward on tiptoe." and "A person jumps.". Only the walking prompt was measured during the development of this plugin (about 4.5 m of travel in 3 seconds). The rest of this section is advice that follows from how the model and the plugin handle text. It was not measured prompt by prompt, so verify the result.

What works:

- Plain English about ONE person, in the present tense, one short sentence: "A person walks forward.", "A person jumps on the spot.", "A person sits down on the floor.".
- Name the action, its direction relative to the character and its style: "An old person shuffles forward.", "A person sneaks forward on tiptoe.", "A person walks backward slowly.".
- One action per segment. A prompt describes its whole segment, so "walks and then jumps" in one segment does not order the two in time. Use `scripting.set_anim_description_keys` with one text per action.
- Give an action the time it needs. A few seconds per action is a good start. A segment longer than ten seconds is split into automatic parts with the same text, see [Limits and warnings](#limits-and-warnings).
- Switch the prompt as rarely as possible. Prefer one text for the whole section, and add a description key only where the action really changes, after the previous action had a long while to play out. As a rule of thumb keep every segment 3 seconds or more and never under 1 second. That is a guideline, not a measured limit. Never key the prompt to fine tune a moment or to hold a short pose: use a target for that, AnimGenOffline guide, Target poses and end effector targets.
- Neighboring segments are joined by two Kimodo properties. Kimodo generates every segment in its own pass. The pass of a segment takes the end of the segment before it, `TransitionFrames` model frames (default 5) plus `TransitionOverlapFraction` of that segment (default 0.1). It is conditioned on the first `TransitionFrames` of those frames and blends them linearly into its own motion, and it generates the rest of them again in place of the previous segment.
- Why short segments go wrong: every segment followed by another hands that end to the next pass, which blends its first frames and replaces the rest, by default 5 model frames plus 10 percent. A short segment keeps little of its own motion and has too little time to settle into its action, so it hands an unsettled pose to the next segment and the transition looks jerky or mushy. A segment shorter than `TransitionFrames` plus its overlap can make the generation fail. Keys close together make all of this worse.
- Capitalization, extra spaces and the final period do not matter. The model trims the text, collapses spaces, lowercases everything but the first letter of each sentence and adds the period. "a PERSON walks forward" and "A person walks forward." are the same prompt and share one cached encoding. `get_anim_description` returns the text as stored, not as normalized.
- A different take on the same inputs comes from another `RandomSeed`. Use it as a fallback after a check of the motion missed: first fix an input that explains the miss, such as the path, a target, a key frame, the section length or the prompt. When the inputs are right, the motion is close or clearly heading the right way and the miss looks like it comes from the generated motion itself, set another `RandomSeed` once (`scripting.set_pose_generator_properties(section, json.dumps({"RandomSeed": seed + 1}))`), generate again and measure the new take with the same check. Retry a second time only when the first retry came closer. Each take costs a generation, so do not generate `NumVariations` batches for this. The AnimGenOffline guide, Verifying motion numerically, has the same rule for every generator.
- To make the motion follow the text more strongly raise `CfgTextWeight` in the custom quality mode. To make it follow paths and targets more strongly raise `CfgConstraintWeight`, but on a fast path that glides lower it instead, see below.

What a prompt cannot do, and what to use instead:

| Goal | Do not write | Use |
| --- | --- | --- |
| Actions in a fixed order | "A person walks forward and then jumps." in one segment | `scripting.set_anim_description_keys` with "A person walks forward." and "A person jumps." |
| Be at a place at a time | "A person walks to the door." | A path or target transforms, AnimGenOffline guide, Movement |
| A distance, speed, angle or duration | "walks three meters", "turns 90 degrees", "for two seconds" | `set_character_path` with a speed, `add_target_location_keys` with facing yaws, the section range and key frames |
| An exact pose of a limb | "raises the right hand to head height" | Effector or full body targets, AnimGenOffline guide, Target poses and end effector targets |
| A loop | "a looping walk" | AnimGenOffline guide, Looping animations |
| Several characters or props | "two people shake hands", "picks up the box" | One section per character. Props are not modeled |

Measured with this plugin: "A person walks while waving both arms" generated without error, but the hands stayed below the head. Prompts are weak for exact limb poses, targets are exact. Always verify the motion numerically instead of trusting the text, see [Skeleton and bone names](#skeleton-and-bone-names) and AnimGenOffline guide, Verifying motion numerically.

Prompt and movement together:

- In `GeneratedAnimation` movement mode the prompt decides the travel, and target transforms constrain where the character is at given frames.
- In `Sequencer` movement mode the path decides where the character is on every frame and the prompt only shapes the body. Write a prompt that fits the path: a path at running speed with "A person walks slowly." makes the two inputs disagree. Without a path the character stays in place.
- A fast path can be followed with a body that glides: the root keeps the path and its speed while the feet take few or no steps, also with a verb that fits the speed. Path errors and speed then look perfect. Read `step_count` and `motion_warnings` of the motion summary after every fast path. The warning `AnimGenOffline.PossibleGlide` is the signal to act. Measured on a straight path at 333 cm/s with a running prompt: the defaults glided for 2 of 4 seeds, `QualityMode` `Override` with `CfgConstraintWeight` lowered to 1.0 from its default 2.0 in the same call ran with 13 to 17 steps for 3 of 3 seeds, including both seeds that glided. Another verb, post processing off or `QualityMode` `Override` alone did not change a glide. So for a path of about 300 cm/s and more pass `generator_properties_json='{"QualityMode": "Override", "CfgConstraintWeight": 1.0}'` to `create_animation` up front, which saves the generation that glides. On a glide with the defaults set the same and generate again, and fall back to another `RandomSeed` when that does not help.
- A segment that follows a jump or another strong action can move much slower than its text asks. Read the travel of every segment in its own window of the motion summary, and steer a part that must travel with a path or target transforms instead of the text alone.
- Kimodo follows the facing of a path. A path that faces across its travel gives a sidestep, which the motion summary shows as a large `right_distance` and a small `forward_distance`, and the path result as the warning `AnimGenOffline.PathFacingOffTravel` in `path_warnings`. That reading is correct: fix the facing of the path, AnimGenOffline guide, Movement.
- A strafe or a backward walk that is asked for comes from such a path, not from the prompt. With a prompt alone Kimodo barely moved, turned toward its travel or drifted sideways, and a prompt with one target transform strafed with a facing that wobbled. A straight path with `Direction` `Left`, `Right` or `Backward` gave a clean strafe: `create_animation` with `straight_speed`, `duration_seconds` and `trajectory_properties_json='{"Direction": "Left"}'`, AnimGenOffline recipe `strafe_straight`. Check the facing over the whole motion with `animgenoffline_agent.measure_facing(section)`, not only at the ends.
- Turns from target transforms in `GeneratedAnimation` movement: one key per corner made Kimodo overshoot and spin, and a section that runs on after the last key kept turning. Key the turn about every half second with the facing yaw ramped, end the section at the last key and check the facing at the section end and against the travel on the last leg, AnimGenOffline recipe `targets_relative_route`, which turns first and then walks the offset in the turned frame.
- A new prompt text costs a run of the text encoder, a prompt that was used before does not, see [Timings and what to expect](#timings-and-what-to-expect).

## Quality and generator properties

Kimodo properties are set with `scripting.set_pose_generator_properties(section, json_text)` and read with `scripting.get_pose_generator_properties(section)`, whose `info` describes each at runtime with `type`, `display_name`, `category`, `tooltip`, `editable` and `read_only`, and where they apply `clamp_min`, `clamp_max`, `edit_condition`, `enum_values`, `is_secret` and `object_class`. A mode and the values it unlocks go in one call, in any key order. Either every value applies or nothing changes. For a new character pass the same JSON as `generator_properties_json` of `create_animation` and save the call.

| Property | Values | Needs | Meaning |
| --- | --- | --- | --- |
| `QualityMode` | `QualityLevel` (default), `Override` | | Preset, or manual values, the custom mode |
| `QualityLevel` | `Low`, `Medium` (default), `High` | `QualityMode` `QualityLevel` | The preset |
| `DiffusionSteps` | 20 to 100, default 50 | `Override` | Denoising steps. Time grows proportionally |
| `bPostProcessing` | bool, default true | `Override` | Pins target pose keys and resolves foot contacts. Off returns the raw model output |
| `RootMargin` | 0 to 0.5, in METERS, default 0.04 | `Override` and `bPostProcessing` | Allowed horizontal sway of the root around its constraint. Zero pins exactly |
| `bEnableCfg` | bool, default true | `Override` | Classifier free guidance, 3 denoiser passes per step instead of 1 |
| `CfgTextWeight` | 0 to 5, default 2.0 | `Override` and `bEnableCfg` | Pull toward the text |
| `CfgConstraintWeight` | 0 to 5, default 2.0 | `Override` and `bEnableCfg` | Pull toward path and targets |
| `FootContactThreshold` | 0 to 0.99, default 0.5 | | Confidence above which a foot counts as planted |
| `RandomSeed` | integer, default 777 | | The same seed and settings reproduce nearly the same batch, the travel of a 3 second walk matched within 0.6 cm |
| `NumVariations` | 1 to 8, default 1 | | Variations per generation. More cost time and GPU memory |
| `TransitionFrames` | 0 to 30, default 5 | | Model frames blended between two prompt segments |
| `TransitionOverlapFraction` | 0 to 0.5, default 0.1 | | Part of the previous segment that the next segment generates again |
| `AnimDescriptionOverride` | text | | The text of the anim description, what `scripting.set_anim_description` writes |
| `MovementSource` | `Sequencer`, `GeneratedAnimation` | | Who moves the character. Prefer `scripting.set_movement_source` |

Presets, the values the driven properties show while `QualityMode` is `QualityLevel`:

| `QualityLevel` | `DiffusionSteps` | `bPostProcessing` | `RootMargin` | `bEnableCfg` | Weights | Use |
| --- | --- | --- | --- | --- | --- | --- |
| `Low` | 20 | false | 0.04 | false | 2.0 (unused) | Fast preview. Target poses are only approximated, see `Kimodo.TargetsWithoutPostProcessing` |
| `Medium` | 50 | true | 0.04 | true | 2.0 | Default |
| `High` | 100 | true | 0.04 | true | 2.0 | Final quality, about twice the steps of Medium |

- The transition properties only matter with two or more prompt segments.
- Enum values go by name in the JSON. The Python types `unreal.AnimGenOfflineQualityMode` and `unreal.AnimGenOfflineQualityLevel` exist, the JSON does not take them.
- `NumVariations` is the property the generic layer reports as `variation_count_property`, with its current value as `variation_count` in `describe_section(section)["pose_generator"]`. Variations times section frames may not exceed the frame budget, see [Limits and warnings](#limits-and-warnings).

Set each preset and read the values it drives:

<!-- recipe: quality_presets -->
```python
import json
import animgenoffline_agent

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
folder = "/Game/AgentGuideCheck"
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Quality", duration_seconds=3.0,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator", generate_animation=False)
section = animgenoffline_agent.find_section(report["section"])
driven_names = ["DiffusionSteps", "bPostProcessing", "RootMargin", "bEnableCfg",
                "CfgTextWeight", "CfgConstraintWeight"]
presets = {}
for level in ["Low", "High", "Medium"]:
    result = json.loads(scripting.set_pose_generator_properties(
        section, json.dumps({"QualityMode": "QualityLevel", "QualityLevel": level})))
    presets[level] = {name: result["properties"][name] for name in driven_names}
presets
```

Custom quality: more steps and a stronger pull toward the text, with the edit state of each property afterwards:

<!-- recipe: quality_custom -->
```python
import json
import animgenoffline_agent

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
folder = "/Game/AgentGuideCheck"
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Quality", duration_seconds=3.0,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator", generate_animation=False)
section = animgenoffline_agent.find_section(report["section"])
result = json.loads(scripting.set_pose_generator_properties(section, json.dumps({
    "QualityMode": "Override", "DiffusionSteps": 80, "bPostProcessing": True,
    "RootMargin": 0.02, "bEnableCfg": True, "CfgTextWeight": 3.0,
    "CfgConstraintWeight": 2.5})))
info = json.loads(scripting.get_pose_generator_properties(section))["info"]
{"changed": result["changed"], "needs_regenerate": result["needs_regenerate"],
 "properties": result["properties"],
 "editable": {name: info[name]["editable"] for name in info}}
```

What quality costs in time. The first generation pays for the worker start, the model load and the prompt, so only the two forced ones are compared:

<!-- recipe: quality_cost -->
```python
import json
import animgenoffline_agent

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
folder = "/Game/AgentGuideCheck"
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Quality", duration_seconds=3.0,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator",
    texts=["A person walks forward."])
section = animgenoffline_agent.find_section(report["section"])

seconds = {}
for level in ["Low", "High"]:
    scripting.set_pose_generator_properties(
        section, json.dumps({"QualityMode": "QualityLevel", "QualityLevel": level}))
    entry = json.loads(await scripting.generate_animations_async([section], True))["sections"][0]
    seconds[level] = {"status": entry["status"], "seconds": entry["seconds"]}
{"warm_up_status": report["generation"]["sections"][0]["status"], "seconds_per_level": seconds}
```

Seed and variations. The same seed gives nearly the same batch (measured: 656.86 and 657.40 cm of travel for the same variation), another seed another one, and each variation of a batch differs:

<!-- recipe: seed_and_variations -->
```python
import json
import animgenoffline_agent

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
folder = "/Game/AgentGuideCheck"
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Quality", duration_seconds=3.0,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator",
    generator_properties_json=json.dumps({"NumVariations": 2}),
    texts=["A person walks forward."], generate_animation=False)
section = animgenoffline_agent.find_section(report["section"])

runs = []
for seed in [1234, 1234, 4321]:
    scripting.set_pose_generator_properties(section, json.dumps({"RandomSeed": seed}))
    entry = json.loads(await scripting.generate_animations_async([section], True))["sections"][0]
    distances = []
    for variation_index in range(entry["num_variations"]):
        scripting.set_active_variation(section, variation_index)
        motion = json.loads(scripting.get_generated_motion_summary(section))
        distances.append(round(motion["travel_distance"], 2))
    runs.append({"seed": seed, "status": entry["status"],
                 "num_variations": entry["num_variations"], "travel_distances": distances})
runs
```

Variations are stored with the section, `scripting.set_active_variation(section, index)` picks the one that is baked onto the character, see AnimGenOffline guide, Variations.

## Limits and warnings

| Limit | Value | Beyond it |
| --- | --- | --- |
| Model frame rate | 30 frames per second, whatever the display rate | Key and target frames snap to the 30 fps grid |
| Shortest section | 2 model frames | `Kimodo.SectionTooShort`, blocks |
| Longest section | 4096 model frames, about 136 seconds. 4096 still generates, 4097 do not | `Kimodo.SectionTooLong`, blocks |
| Frames of one generation | 4096 model frames over all variations, at most 8 variations | `Kimodo.VariationsReduced`, fewer variations are generated |
| Longest prompt segment | 10 seconds, 300 model frames | Split into equal automatic parts (`auto_split` in `segments`), no warning |
| Keys in one target channel | 20 per prompt segment, counted per channel | `Kimodo.TooManyTargetPoses` or `Kimodo.TooManyEffectorTargets`, quality degrades |

Where the warnings are. All of them are read through `scripting`, each as `{"code", "message", "blocks_generation", "channel", "num_keys"}`. Every call that edits a section returns them as `warnings`: the three anim description functions, `set_pose_generator_properties`, `set_section_range`, `set_section_duration` and every target function, so the result of the edit tells whether it caused one. They are also in `scripting.get_generation_status(section)["warnings"]`, `scripting.describe_section(section)["generation"]["warnings"]` and `warnings` of the `create_animation` report. `channel` and `num_keys` are null for a warning about the whole section. A blocking warning makes `can_generate` false and a generation report `blocked` with the message as `error`. Nothing raises. In Sequencer every Kimodo warning shows as the yellow warning icon on the Generated Animation track row. Test the `code`, not the message. Codes that start with `AnimGenOffline.` come from the framework, see AnimGenOffline guide, Status and stages.

| Code | Blocks | When | What to do |
| --- | --- | --- | --- |
| `Kimodo.SectionTooShort` | yes | The section has fewer than 2 model frames | Make the section longer |
| `Kimodo.SectionTooLong` | yes | The section has more than 4096 model frames, which is all one generation can return | Shorten the section, or split the motion over several sections |
| `Kimodo.VariationsReduced` | no | `NumVariations` times the section frames exceed 4096. The message names how many variations will be generated: 8 variations of 1200 frames give 3 | Fewer variations or a shorter section. Read `num_variations` of the generation report |
| `Kimodo.AnimationTooLong` | no | A prompt segment is longer than 10 seconds after the automatic split, which the split normally prevents | Read `segments` |
| `Kimodo.TargetsWithoutPostProcessing` | no | The section has target poses and post processing is off (quality `Low`, or `Override` with `bPostProcessing` false), so the poses are only approximated | `Medium`, `High`, or `bPostProcessing` true |
| `Kimodo.TooManyTargetPoses` | no | The full body target channel holds more than 20 keys in one prompt segment | Remove keys with `scripting.remove_target_keys(section, frames)`, or move some into another segment |
| `Kimodo.TooManyEffectorTargets` | no | One end effector channel holds more than 20 keys in one prompt segment. One warning per channel and segment | The same |

The 20 key limit of target channels. Kimodo generates each prompt segment on its own with the targets inside it, and more than 20 keys of one target channel in one segment degrade the quality of the animation, automatic parts included. Kimodo warns, it does not refuse: the section still generates and `can_generate` stays true.

- The limit is per channel and per prompt segment. Each channel is counted on its own and channels are never added up: 20 keys in each of the six channels give no warning, 21 keys in one channel in one segment give one, two channels above the limit give two. A key on the end frame counts in the last segment. With several segments the message names the segment and its seconds after the section start.
- Channels with the limit: the full body target pose channel `TargetPoseChannel` (Full Body) and every end effector channel: `HipsTargetChannel`, `LeftHandTargetChannel`, `RightHandTargetChannel`, `LeftFootTargetChannel`, `RightFootTargetChannel`. Keys added with `scripting.add_effector_target_keys` count in the effector channels they were added to, not in the full body channel.
- The target transform channel `TargetTransformChannel` has no limit and never warns, however many keys it has.
- Only keys inside the section range count, because only those reach the model: a key before the section start or after its end is not sent. A key on the first frame and a key exactly on the end frame count.
- The warning names its channel and its count: `{"code": "Kimodo.TooManyEffectorTargets", "message": "The Left Hand target channel has 21 keys in this section. More than 20 keys in one target channel degrade the quality of the generated animation. Remove some of its keys.", "blocks_generation": false, "channel": "LeftHandTargetChannel", "num_keys": 21}`. `num_keys` is the number of keys of that channel in the segment, the same number the message states, so `num_keys - 20` keys have to go from it. This is the message of a section with one segment.
- In Sequencer the warning icon also sits on the row of the channel that is above the limit.
- The limit and its codes are Kimodo only. Other pose generators have no such limit.

Other rules:

- The length limit of 10 seconds is per prompt segment, not per section, and a longer segment is split automatically, so a long walk with one text needs no extra keys. Keys choose where a new action starts.
- Keys with the same text stay separate segments. The same text keyed at the start and every 10 seconds gives segments of exactly 10 seconds instead of the equal automatic parts.
- With many variations of a long section the frame budget decides: a section of 600 model frames holds at most 6 variations.

A 12 second walk with one text, which comes as two automatic parts of 6 seconds, and the same text keyed at 0 and 10 seconds, which gives segments of 10 and 2 seconds. The setters return segments and warnings, so no extra read is needed:

<!-- recipe: limit_segment_length -->
```python
import json
import animgenoffline_agent

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
folder = "/Game/AgentGuideCheck"
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Limits", duration_seconds=12.0,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator", generate_animation=False)
section = animgenoffline_agent.find_section(report["section"])
single = json.loads(scripting.set_anim_description(section, "A person walks forward."))

# The same text keyed at the start and 10 seconds later gives segments of exactly 10 and 2 seconds.
start_frame = report["start_frame"]
ten_seconds = start_frame + round(10.0 * report["display_rate"])
keyed = json.loads(scripting.set_anim_description_keys(
    section, [start_frame, ten_seconds], ["A person walks forward.", "A person walks forward."]))
{"single_segments": [[segment["seconds"], segment["auto_split"], segment["source_segment"]]
                     for segment in single["segments"]],
 "single_warnings": [warning["code"] for warning in single["warnings"]],
 "keyed_segments": [[segment["seconds"], segment["auto_split"], segment["source_key_index"]]
                    for segment in keyed["segments"]],
 "keyed_warnings": [warning["code"] for warning in keyed["warnings"]]}
```

A section that is too short does not raise. It is reported as blocked:

<!-- recipe: limit_too_short -->
```python
import animgenoffline_agent

folder = "/Game/AgentGuideCheck"
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Limits", duration_seconds=0.03,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator")
entry = report["generation"]["sections"][0]
{"warnings": [[warning["code"], warning["blocks_generation"]] for warning in report["warnings"]],
 "status": entry["status"], "error": entry["error"]}
```

The frame budget: too many variations for a long section, then a section that is too long to generate at all. The edits return the warnings, so no status call is needed:

<!-- recipe: limit_frame_budget -->
```python
import json
import animgenoffline_agent

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
folder = "/Game/AgentGuideCheck"
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Limits", duration_seconds=40.0,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator",
    generator_properties_json=json.dumps({"NumVariations": 8}), generate_animation=False)
section = animgenoffline_agent.find_section(report["section"])

# 140 seconds are 4200 model frames, more than the 4096 one generation can return.
too_long = json.loads(scripting.set_section_duration(section, 140.0))
{"with_8_variations_of_40_seconds": [
    [warning["code"], warning["blocks_generation"], warning["message"]]
    for warning in report["warnings"]],
 "with_140_seconds": [[warning["code"], warning["blocks_generation"]]
                      for warning in too_long["warnings"]]}
```

The 20 key limit and target poses without post processing, and how both warnings go away. Each edit returns the warnings it leaves:

<!-- recipe: warnings_target_keys -->
```python
import json
import animgenoffline_agent

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
folder = "/Game/AgentGuideCheck"
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Limits", duration_seconds=3.0,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator", generate_animation=False)
section = animgenoffline_agent.find_section(report["section"])

# One full body key, 21 keys in the Left Hand channel, and quality Low without post processing.
start_frame = report["start_frame"]
step = (report["end_frame_exclusive"] - start_frame) // 21
frames = [start_frame + step * key_index for key_index in range(21)]
scripting.add_target_pose_keys(section, [start_frame])
scripting.add_effector_target_keys(section, [unreal.AnimGenOfflineEffector.LEFT_HAND], frames)
warned = json.loads(scripting.set_pose_generator_properties(
    section, json.dumps({"QualityLevel": "Low"})))

# One key less in that channel and post processing back on clear both warnings.
removed = json.loads(scripting.remove_target_keys(section, [frames[-1]]))
fixed = json.loads(scripting.set_pose_generator_properties(
    section, json.dumps({"QualityLevel": "Medium"})))
{"warned": [{"code": warning["code"], "blocks_generation": warning["blocks_generation"],
             "channel": warning["channel"], "num_keys": warning["num_keys"]}
            for warning in warned["warnings"]],
 "codes_after_removing_a_key": [warning["code"] for warning in removed["warnings"]],
 "codes_after_fix": [warning["code"] for warning in fixed["warnings"]]}
```

## Skeleton and bone names

Kimodo generates on the SOMA skeleton of its own mesh `/Kimodo/Characters/Soma/soma_neutral`, which a character gets with `skeletal_mesh` None. This is the character that `add_character` and `create_animation` give without a mesh or a favorite, not a character of the project. For a character a person names, add it from its favorite (`favorite` of `create_animation`, or `scripting.add_character_from_favorite`) and check `skeletal_mesh` of `scripting.describe_character`. Its 31 bones:

```text
root, Hips, Spine1, Spine2, Chest, Neck1, Neck2, Head, Jaw, LeftEye, RightEye,
LeftShoulder, LeftArm, LeftForeArm, LeftHand, LeftHandThumbEnd, LeftHandMiddleEnd,
RightShoulder, RightArm, RightForeArm, RightHand, RightHandThumbEnd, RightHandMiddleEnd,
LeftLeg, LeftShin, LeftFoot, LeftToeBase, RightLeg, RightShin, RightFoot, RightToeBase
```

- These names are what `scripting.get_generated_bone_transforms` and the target pose functions take for a character on the Kimodo mesh. A character on another mesh is retargeted and has the bone names of its own skeleton. Never assume: `scripting.get_targets(section)` returns `bone_names`, `effector_bones` and `effector_chains` of the character at hand.
- Effector bones are the bones named like the effector: `LeftHand`, `RightHand`, `LeftFoot`, `RightFoot`, `Hips`. The limb above a hand is `LeftArm`, `LeftForeArm`, above a foot `LeftLeg`, `LeftShin`, and the same on the right.
- The reference pose is a T pose with the hips at about 101 cm and the hands at about 144 cm. A new target key stores that pose until it is shaped.
- The facing axis is +Y: `facing_axis` is `{"x": 0, "y": 1, "z": 0}`, an unrotated character faces world +Y and its `facing_yaw` is 90. A prompt such as "walks forward" in `GeneratedAnimation` mode therefore travels along world +Y for an unrotated character. Measure with `forward_distance` and `right_distance` of the motion summary, which are relative to the start facing.
- A stored target transform holds a yaw relative to the facing axis: stored yaw plus 90 is the facing yaw. `scripting.add_target_location_keys` takes world facing yaws and converts, so prefer it.
- The root bone stays world aligned and carries the travel. The heading of the character is in the hips: use `facing_yaw` of the readbacks, never the yaw of the root rotation.

Accuracy of constraints, measured:

| Constraint | Result |
| --- | --- |
| Full body target pose key, with post processing | Pinned exactly, 0.00 cm on the checked bones |
| Effector target key (hands, feet, hips) | Within `RootMargin` (4 cm by default) plus about 0.5 cm |
| Target transform, `GeneratedAnimation` mode | Within about 4 cm and 2.5 degrees |
| Path in `Sequencer` mode | Hips within about 4 cm of the path, facing within 2 degrees |
| Target transform in `Sequencer` mode | Ignored, adding one raises an error |

Fewer keys are often better. Every key takes freedom away from the model, and an over constrained section gives stiffer, less natural motion, also well below the 20 key limit. Set the global direction with the prompt and a path in `Sequencer` mode or a few target transforms in `GeneratedAnimation` mode, and let Kimodo fill in the rest. Add a target key only where a transform really matters, and pick the lightest kind that does the job:

- A hand or foot that must be at a specific spot at a specific time, while the rest of the pose matters less: an end effector key on that hand or foot, not a full body key. Kimodo then poses the rest of the body itself, around the root position and heading of the stored pose at that frame.
- Other bones that must hit their targets too, such as the spine, the head or the arms: a full body target pose key, because effector keys only pin the hands, the feet and the hips, plus the root position, height and heading of their frame.
- Nothing that must be exact: no target key. Steer with the prompt and the path or the target transforms of the movement mode.

Full body and effector keys on one frame: the full body key wins over the effector keys. A frame holds one stored pose, and a full body key and effector keys on that frame all read it, so they never ask for different positions, and moving a hand on that frame changes the full body target too. During generation an effector key on that frame only adds the rotation of its bone as a condition, the wrist, ankle or pelvis rotation of the same stored pose. With post processing a full body frame is pinned to the whole stored pose: the hips are matched exactly and the hand and foot IK of that frame is switched off, so the frame shows the full body pose. Effector keys only decide on frames without a full body key. There a hand or foot key pins that limb with IK, and a Hips key holds the hips within `RootMargin` horizontally, without a correction of their height. Every effector key also conditions the root position, height and heading at its frame, so the rest of the body follows it but is not posed. To let a limb do something other than a full body pose, key that limb on a frame without a full body key.

Without post processing (quality `Low`) target poses are only approximated and the section carries `Kimodo.TargetsWithoutPostProcessing`. Use `Medium`, `High` or the custom mode with `bPostProcessing` when targets must be met. A smaller `RootMargin` and a higher `CfgConstraintWeight` tighten how closely targets and paths are followed. `scripting.get_target_errors(section)` measures how far every stored target is from the generated pose in one call, see AnimGenOffline guide, Verifying motion numerically.

Read the names, the effector bones and the reference heights of a new Kimodo character:

<!-- recipe: skeleton_names -->
```python
import json
import animgenoffline_agent

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
folder = "/Game/AgentGuideCheck"
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Skeleton", duration_seconds=3.0,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator", generate_animation=False)
section = animgenoffline_agent.find_section(report["section"])

# A new full body key stores the reference pose, which gives the heights of the effectors.
targets = json.loads(scripting.add_target_pose_keys(section, [report["start_frame"]]))
keyframe = targets["pose_keyframes"][0]
{"facing_axis": targets["facing_axis"], "facing_yaw": keyframe["facing_yaw"],
 "model_frame_rate": targets["model_frame_rate"], "root_bone": targets["root_bone"],
 "num_bones": len(targets["bone_names"]), "bone_names": targets["bone_names"],
 "effector_bones": targets["effector_bones"], "effector_chains": targets["effector_chains"],
 "reference_heights_cm": {name: round(target["location"]["z"], 1)
                          for name, target in keyframe["effector_targets"].items()}}
```

Verify a pose that a prompt asked for by reading bones of the generated animation:

<!-- recipe: verify_pose_from_prompt -->
```python
import json
import animgenoffline_agent

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
folder = "/Game/AgentGuideCheck"
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Skeleton", duration_seconds=4.0,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator",
    texts=["A person raises both hands above the head."])
section = animgenoffline_agent.find_section(report["section"])
entry = report["generation"]["sections"][0]

# Find the frame where the lower of the two hands is highest and compare it with the head.
best_frame = None
best_hand_height = 0.0
best_head_height = 0.0
if entry["has_animation"]:
    baked = json.loads(scripting.get_generated_bone_transforms(
        section, [], ["Head", "LeftHand", "RightHand"], True))
    for frame in baked["frames"]:
        bones = frame["bones"]
        left_height = bones["LeftHand"]["location"]["z"]
        right_height = bones["RightHand"]["location"]["z"]
        hand_height = min(left_height, right_height)
        if best_frame is None or hand_height > best_hand_height:
            best_frame = frame["frame"]
            best_hand_height = hand_height
            best_head_height = bones["Head"]["location"]["z"]
{"status": entry["status"], "error": entry["error"], "frame": best_frame,
 "lower_hand_height_cm": round(best_hand_height, 1),
 "head_height_cm": round(best_head_height, 1),
 "both_hands_above_head": best_frame is not None and best_hand_height > best_head_height}
```

When the answer is false, the prompt alone did not produce the pose. Add effector targets for both hands at the frame that matters and shape them, see AnimGenOffline guide, Target poses and end effector targets.

## Settings and devices

The Kimodo settings are per user editor preferences (Editor Preferences, Plugins, Kimodo), stored in the editor config of the user and saved at once by `kimodo.set_settings`. They apply to every Kimodo section. Change them only when the task asks for it, say what you changed, and restore what you only changed for a test.

`kimodo.get_settings()` nests the values under `settings`, next to `configured`, `info` and `hugging_face_token_set`: read a value as `json.loads(kimodo.get_settings())["settings"]["ModelPlacement"]`. `kimodo.set_settings` takes the names flat, without `settings`.

| Setting | Values | Meaning |
| --- | --- | --- |
| `ModelPlacement` | `Gpu` (default), `Cpu` | Where the diffusion model loads and runs. `Gpu` is CUDA. `Cpu` is the fallback for machines without a CUDA GPU, slower, with the whole pipeline in system memory |
| `TextEncoderPlacement` | `Gpu`, `SystemRam`, `Cpu` (default) | Only editable and only used while `ModelPlacement` is `Gpu`. `Gpu`: resident in VRAM next to the model, encodes a new prompt in about 2 seconds. `SystemRam`: rests in system memory and visits the GPU to encode a new prompt, about 6 seconds. `Cpu`: loads and encodes on the CPU, about 11 seconds per new prompt, and the GPU only holds the diffusion model |
| `TextEncoderPrecision` | `Nf4` (default), `Full` | `Nf4`: 4 bit weights, about 6 GB. `Full`: about 16 GB, about 32 GB when it encodes on the CPU. The same prompt and seed give slightly different motion per precision. `Full` was not run live |
| `bUnloadModelWhenIdle` | bool, default true | The worker drops the model completely after the idle time and keeps running |
| `IdleUnloadMinutes` | at least 1, default 15 | Minutes without a generation before the idle unload. Only editable while `bUnloadModelWhenIdle` is true |

Memory each configuration needs. The GPU numbers of the first two rows are measured, the rest are the plugin's own figures:

| Configuration | GPU memory | System memory |
| --- | --- | --- |
| Model `Gpu`, text encoder `Cpu`, `Nf4` (default) | 1.2 GB | About 6 GB |
| Model `Gpu`, text encoder `Gpu`, `Nf4` | 6.2 GB | Little |
| Model `Gpu`, text encoder `SystemRam`, `Nf4` | About 1.2 GB resident, about 6 GB while a new prompt is encoded | About 6 GB |
| `Full` precision instead of `Nf4` | 16 GB instead of 6 GB where the encoder is on the GPU | 16 GB where it rests in system memory, 32 GB where it encodes on the CPU |
| Model `Cpu` | None | Everything |

What a change costs:

| Change | Effect at once | Next generation |
| --- | --- | --- |
| `ModelPlacement`, `TextEncoderPlacement`, `TextEncoderPrecision` | EVERY inference worker stops, also those of other pose generators, and EVERY queued and running generation is canceled. The loaded model is freed. The settings panel of the editor does the same when the user changes one of them | Starts the worker and loads the model with the new configuration, the cold generation time again |
| `bUnloadModelWhenIdle`, `IdleUnloadMinutes` | Nothing stops. A worker that runs and does not generate gets the new values at once (`idle_settings_sent_to_worker` true), and its idle time counts from then. During a generation they reach the worker with its next request | |
| A value equal to the current one | Nothing, it is skipped | |
| A call that is refused | Nothing at all: nothing is changed, saved or stopped, and running generations finish | |

`kimodo.get_settings()` returns:

```text
{"settings": {"ModelPlacement": "Gpu", "TextEncoderPlacement": "Cpu",
              "TextEncoderPrecision": "Nf4", "bUnloadModelWhenIdle": true,
              "IdleUnloadMinutes": 15},
 "hugging_face_token_set": false,
 "configured": {"model_device": "cuda", "text_encoder_placement": "Cpu",
                "text_encoder_device": "cpu", "text_encoder_storage": "system_ram",
                "text_encoder_precision": "nf4", "text_encoder_footprint_gb": 6,
                "idle_unload_seconds": 900},
 "info": {"ModelPlacement": {"display_name": "Kimodo Model Placement",
                             "type": "EKimodoModelPlacement", "category": "Performance",
                             "tooltip": "...", "read_only": false, "editable": true,
                             "enum_values": ["Gpu", "Cpu"]},
          "IdleUnloadMinutes": {"...": "...", "edit_condition": "bUnloadModelWhenIdle",
                                "clamp_min": 1}}}
```

- `settings` holds the values by the names `set_settings` takes. `info` has the display name and tooltip of each, `editable` tells whether its edit condition passes right now, and `edit_condition`, `enum_values` and `clamp_min` appear where they apply.
- `configured` is what the settings produce and what a generation ships to the worker: `model_device` and `text_encoder_device` are `cuda` or `cpu` (where it computes), `text_encoder_storage` is `vram` or `system_ram` (where it rests), `text_encoder_precision` is `nf4` or `full`. `text_encoder_placement` is the effective placement, `Cpu` whenever the model is on the CPU. `idle_unload_seconds` is 0 when idle unloading is off.

`kimodo.set_settings(settings_json)` takes a JSON object with only the settings to change, such as `{"TextEncoderPlacement": "Gpu"}`. The result of `get_settings` can also be edited and passed back, then only its `settings` object is read. It returns everything `get_settings` returns after the change, plus:

```text
{"changed": ["TextEncoderPlacement"], "clamped": [], "worker_was_running": true,
 "worker_shut_down": true, "worker_exit_pending": false, "workers_stopped": ["Kimodo"],
 "generation_canceled": false, "idle_settings_sent_to_worker": false,
 "idle_settings_pending": false,
 "effects": ["The settings were saved to the per user editor config.", "..."]}
```

- The whole outcome is decided on a copy of the settings first. A call that is refused changes nothing, saves nothing and stops nothing.
- Refused, each with an error that says so: an unknown name (`there is no Kimodo setting named X. Valid names: ...`), a value of the wrong type (`bUnloadModelWhenIdle expects true or false, got a string`), an unknown enum name (`ModelPlacement expects one of the EKimodoModelPlacement values Gpu, Cpu`), an object that names no setting, and a value that stands next to the `settings` object instead of inside it. Numbers are clamped without an error and listed in `clamped`: `IdleUnloadMinutes` 0 gives `[{"property": "IdleUnloadMinutes", "requested": 0, "applied": 1}]`.
- Edit conditions apply as in the settings panel: `TextEncoderPlacement` needs `ModelPlacement` `Gpu`, `IdleUnloadMinutes` needs `bUnloadModelWhenIdle` true. Set a switch and the value it unlocks in one call, in any key order. `{"bUnloadModelWhenIdle": false, "IdleUnloadMinutes": 20}` is accepted too: the minutes are kept for the next time the unload is on. A refusal names the value to send: `{"ModelPlacement": "Cpu", "TextEncoderPlacement": "Gpu"}` raises an error that contains `Send "ModelPlacement": "Gpu" in the same call`, and `IdleUnloadMinutes` alone while the unload is off one that contains `Send "bUnloadModelWhenIdle": true in the same call`.
- `workers_stopped` lists the display names of the workers that ran and were stopped, empty when the change stops none. `generation_canceled` is true exactly when the call stopped the workers while a generation was queued or running. All of them are canceled, start them again. `worker_was_running` is null when it is unknown. `worker_exit_pending` is explained in [Model state and unloading](#model-state-and-unloading). `idle_settings_sent_to_worker` is true when a changed idle setting reached a running worker at once, `idle_settings_pending` when the worker did not answer within 10 seconds and applies it when it reads the request. `effects` are sentences that say what the change caused.
- Existing animations stay as they are and their sections stay up to date after a settings change, because settings are no input of a section. A generate call without force then reports `up_to_date` and loads nothing.
- Settings changes are not undo steps.

The Hugging Face token. Scripts never see it and never set it, and this guide has no way to do either on purpose. It is not in `settings`, and `hugging_face_token_set` only tells whether one is stored in the editor setting. `set_settings` refuses a value for it, in any spelling, with `... cannot be set by script. Ask the user to enter it in Editor Preferences, Plugins, Kimodo. Nothing was changed`, and does not echo the value. Never ask for the token, print it or pass it anywhere. `hugging_face_token_set` false does not mean that a generation fails: the machine can be logged in to Hugging Face outside the editor. Every generation and `kimodo.load_model()` check the access first. When that fails the generation report says so in `error`, and `load_model` raises. Then tell the user to enter the token in Editor Preferences, Plugins, Kimodo. Use only `kimodo.get_settings` and `kimodo.set_settings` for the Kimodo settings.

Read the settings with their display names:

<!-- recipe: settings_read -->
```python
import json

kimodo = unreal.get_editor_subsystem(unreal.KimodoScriptingSubsystem)
settings = json.loads(kimodo.get_settings())
{"settings": {name: {"value": value, "display_name": settings["info"][name]["display_name"],
                     "editable": settings["info"][name]["editable"],
                     "enum_values": settings["info"][name].get("enum_values")}
              for name, value in settings["settings"].items()},
 "configured": settings["configured"],
 "hugging_face_token_set": settings["hugging_face_token_set"]}
```

Change the idle unload, which stops nothing. The new values stay in effect. A guide check sets `restore_previous` to True so the editor is left as found:

<!-- recipe: settings_idle_unload -->
```python
import json

kimodo = unreal.get_editor_subsystem(unreal.KimodoScriptingSubsystem)
restore_previous = False
before = json.loads(kimodo.get_settings())["settings"]

# The switch and the value it unlocks go in one call, in any key order.
changed = json.loads(kimodo.set_settings(
    json.dumps({"bUnloadModelWhenIdle": True, "IdleUnloadMinutes": 5})))
if restore_previous:
    kimodo.set_settings(json.dumps({"bUnloadModelWhenIdle": before["bUnloadModelWhenIdle"],
                                    "IdleUnloadMinutes": before["IdleUnloadMinutes"]}))
{"changed": changed["changed"], "clamped": changed["clamped"],
 "workers_stopped": changed["workers_stopped"],
 "idle_settings_sent_to_worker": changed["idle_settings_sent_to_worker"],
 "effects": changed["effects"],
 "idle_unload_seconds": changed["configured"]["idle_unload_seconds"],
 "settings_before": before, "settings_now": json.loads(kimodo.get_settings())["settings"]}
```

Rejected input raises and changes nothing:

<!-- recipe: settings_rejected -->
```python
import json

kimodo = unreal.get_editor_subsystem(unreal.KimodoScriptingSubsystem)
before = json.loads(kimodo.get_settings())["settings"]
errors = []
for bad_settings in [{"TextEncoderPlacement": "Vram"}, {"TextEncoderDevice": "Gpu"},
                     {"ModelPlacement": "Cpu", "TextEncoderPlacement": "Gpu"}, {}]:
    try:
        kimodo.set_settings(json.dumps(bad_settings))
        errors.append("no error for " + json.dumps(bad_settings))
    except Exception as error:
        errors.append(str(error))
after = json.loads(kimodo.get_settings())["settings"]
{"errors": errors, "settings_unchanged": before == after}
```

### Switch a device and prove that it is used

A settings change takes effect with the next load. The proof is what the worker reports about itself, never a memory number and never the time a call took:

1. Switch with `kimodo.set_settings` and read `changed` and `workers_stopped` of its result. The worker is gone, so nothing is loaded.
2. Load with `kimodo.load_model()`. It loads on the new devices without a section and returns the model status: `load_finished` true, `model_state` `loaded`, `loaded` with the devices the model is really on, and `settings_match` true when they are the ones the settings ask for. `settings_match` false with `differences` means the worker fell back, for example to the CPU because CUDA is not usable. A load that fails raises with the reason of the worker.
3. Where the text encoder encodes is only proven by an encode. The next generation with a prompt text that was not used before, with another word and not another case or period, has `generator_facts.last_request.text_encoder_ran` true and `text_encoder_ran_on` `cuda` or `cpu` in its report entry. A repeated prompt comes from the prompt encoding cache: `text_encoder_ran` is false and `prompts_from_encoding_cache` true. The cache keeps every prompt ever encoded on this machine, also from earlier editor sessions and from the example texts of this guide, so a common prompt is very likely cached. Make every proof prompt unique with a number, such as the time in seconds, as the recipe below does. When the report says the prompt came from the cache, the generation proves nothing about the device: generate once more with another unique text.
4. Existing sections stay up to date after a settings change. Generate a section that exists with force (`force=True` in Python, `bForce` in a tool call) and check for `generated`, not `up_to_date`.

The first script switches and loads. The new placement stays in effect. A guide check sets `restore_previous` to True so the editor is left as found, also when the load raises, which stops the workers a second time. The switch stops every inference worker and cancels what is generating:

<!-- recipe: device_switch_and_verify -->
```python
import json

kimodo = unreal.get_editor_subsystem(unreal.KimodoScriptingSubsystem)
restore_previous = False
wanted_settings = {"TextEncoderPlacement": "Gpu"}

before = json.loads(kimodo.get_settings())["settings"]
previous_settings = {name: before[name] for name in wanted_settings}
changed = json.loads(kimodo.set_settings(json.dumps(wanted_settings)))
restored = []
try:
    status = json.loads(kimodo.load_model())
finally:
    if restore_previous:
        restored = json.loads(kimodo.set_settings(json.dumps(previous_settings)))["changed"]
{"changed": changed["changed"], "workers_stopped": changed["workers_stopped"],
 "effects": changed["effects"], "load_finished": status["load_finished"],
 "load_seconds": status["load_seconds"], "model_state": status["model_state"],
 "loaded": status["loaded"], "configured": status["configured"],
 "settings_match": status["settings_match"], "differences": status["differences"],
 "restored": restored}
```

Other switches with the same script: `{"TextEncoderPlacement": "SystemRam"}`, `{"TextEncoderPrecision": "Full"}`, `{"ModelPlacement": "Cpu"}` (expect `loaded.model_device` `cpu`) and `{"ModelPlacement": "Gpu", "TextEncoderPlacement": "Cpu"}` to return to the defaults in one call.

Prove where the text encoder encodes, after the switch, with one generation of a new character and a prompt that was never used, made unique with the time. Run it again after each switch, every run gets a new number:

<!-- recipe: device_encode_proof -->
```python
import json
import time
import animgenoffline_agent

folder = "/Game/AgentGuideCheck"
prompt = f"A person walks forward, take {int(time.time())}."
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Devices", duration_seconds=2.0,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator",
    generator_properties_json=json.dumps({"QualityLevel": "Low"}), texts=[prompt])
entry = report["generation"]["sections"][0]
{"prompt": prompt, "status": entry["status"], "error": entry["error"],
 "last_request": (entry["generator_facts"] or {}).get("last_request")}
```

Each run adds a character to the sequence, which `report["notes"]` says. To prove several devices on one character, set a new unique text on it with `scripting.set_anim_description(section, text)` and generate that section again.

## Model state and unloading

The worker reports the state of its model itself, at the places where it loads, moves and unloads the model, and `kimodo.get_model_status()` reads those values. Nothing is inferred from memory numbers or from timing, and the call never starts the worker. After a generation the same facts are in `generator_facts` of each section entry of the report, so read the model status only at other moments:

```text
"generator_facts": {"model_state": "loaded", "model_loaded": true,
 "loaded": {"model_device": "cuda", "text_encoder_loaded": true, "text_encoder_parked": false,
            "text_encoder_device": "cpu", "text_encoder_storage": "system_ram",
            "text_encoder_precision": "nf4"},
 "last_request": {"text_encoder_ran": false, "text_encoder_ran_on": null,
                  "prompts_from_encoding_cache": true},
 "settings_match": true, "differences": [], "source": "worker"}
```

`kimodo.get_model_status()` returns:

```text
{"worker_running": true, "worker_exit_pending": false,
 "worker_status": "not_started|idle|running|done|error|canceled", "worker_status_text": "Idle",
 "worker_status_detail": "", "worker_progress": 0, "is_generating": false,
 "model_state": "not_loaded|loading|loaded|not_reported", "model_loaded": true,
 "model_state_reason": "...", "model_detail_flags": 115,
 "loaded": {"model_device": "cuda", "text_encoder_loaded": true,
            "text_encoder_parked": false, "text_encoder_device": "cpu",
            "text_encoder_storage": "system_ram", "text_encoder_precision": "nf4"},
 "settings_match": true, "differences": [],
 "last_request": {"text_encoder_ran": true, "text_encoder_ran_on": "cpu",
                  "prompts_from_encoding_cache": false},
 "configured": {"model_device": "cuda", "text_encoder_placement": "Cpu",
                "text_encoder_device": "cpu", "text_encoder_storage": "system_ram",
                "text_encoder_precision": "nf4", "text_encoder_footprint_gb": 6,
                "idle_unload_seconds": 900},
 "unload_when_idle": true, "idle_unload_minutes": 15, "vram_bytes": 1184890880,
 "text_encoder_cache_bytes": 4995009507,
 "text_encoder_cache": {"directory": "...", "total_bytes": 4995009507,
                        "encoder_weights_bytes": 4994350552, "num_encoder_weight_sets": 1,
                        "prompt_encodings_bytes": 658955, "num_prompt_encoding_files": 4}}
```

| `model_state` | `model_loaded` | Meaning |
| --- | --- | --- |
| `not_loaded` | false | No worker process, or a worker that holds no model: nothing was generated yet, the idle unload fired, or the last load failed |
| `loading` | false | The worker is downloading or loading the model for a generation. `worker_status_text` names the phase |
| `loaded` | true | The model is in memory and `loaded` describes it |
| `not_reported` | null | A live worker that has not written a state yet, the first 0.2 to 0.3 seconds of a starting worker. Read again |

- `worker_running` tells whether the worker process is alive and takes work. `worker_exit_pending` is true for a worker that was shut down and whose process has not ended yet: `worker_running` is then false and the state is `not_loaded`, because it takes no work and holds no model for the editor. On the test machine a worker always ended within a second.
- `worker_status`, `worker_status_text`, `worker_status_detail` and `worker_progress` describe the current job of the worker, like `scripting.get_worker_status()`. `is_generating` tells whether any generation is queued or running in the editor.
- `loaded` is null unless the state is `loaded`. The worker reads these facts off the loaded objects: the devices from the tensors, the precision from the layer types. A device, storage or precision it cannot read is `"unknown"`, never the value the settings ask for, and `text_encoder_parked` is null when the placement of the text encoder cannot be read. `text_encoder_device`, `text_encoder_storage` and `text_encoder_precision` are null when the text encoder is not loaded. `text_encoder_parked` true means it rests in system memory and visits the GPU to encode.
- `configured` is what the settings ask for, the same object as in `get_settings`. `settings_match` is null unless loaded, and false when `loaded` differs from `configured` in `model_device`, `text_encoder_device`, `text_encoder_storage` or `text_encoder_precision`, when a value is `unknown`, and for a loaded model without a text encoder. `differences` lists them as sentences such as `model_device is cpu although the settings ask for cuda`. The worker falls back on its own when CUDA is not usable (everything loads on the CPU) and when quantizing to 4 bit fails (the encoder loads at full precision).
- `last_request` is what the text encoder did for the last generation request, recorded by the worker where it encodes. `text_encoder_ran` is true when the text encoder really ran for at least one prompt, and `text_encoder_ran_on` is then `cuda` or `cpu` (`cuda` also for `SystemRam`, which encodes on the GPU), `unknown` when the worker could not read the device, and null otherwise. `prompts_from_encoding_cache` is true when at least one prompt came from the cache. Both are true for a request with a new and a cached prompt. It is null while the model is not loaded and until a request has asked for prompt encodings. The record is cleared when the next generation request starts, a load or settings request keeps it. The report entry of a generation carries it as `generator_facts.last_request`, so read it there. `kimodo.load_model` encodes nothing, so after a load on a fresh worker it is null.
- `vram_bytes` is the GPU memory the worker's allocator holds, null while the worker is not running. It is information only: it is 0 for a model on the CPU, about 8 MB for an idle worker without a model, and can be above 0 while a load is still running. Never decide whether the model is loaded from it.
- `text_encoder_cache_bytes` and `text_encoder_cache` are explained in [Text encoder cache](#text-encoder-cache).

`model_detail_flags` are the bits the worker published. `loaded` and `last_request` are these bits decoded, so prefer them. `scripting.get_worker_status()` reports the raw number per worker without knowing the bits, also while no model is loaded, when `get_model_status` reports 0. This guide is the `agent_guide` that `scripting.list_pose_generator_classes()` names for Kimodo, and this table is where the bits are explained:

| Bit | Meaning |
| --- | --- |
| 1 | The diffusion model is on the GPU |
| 2 | The text encoder is loaded |
| 4 | The text encoder encodes on the GPU |
| 8 | The text encoder rests in system memory and visits the GPU to encode |
| 16 | The text encoder is 4 bit (`Nf4`) |
| 32 | The last generation request asked for prompt encodings. The next three bits describe it |
| 64 | The text encoder really ran for at least one prompt of the last request |
| 128 | That run happened on the GPU |
| 256 | At least one prompt of the last request came from the prompt encoding cache |
| 512, 1024, 2048, 4096 | A fact could not be read and is `unknown`: where the encoder weights rest, its precision, where the last encode ran, the device of the model |

Values measured with `Nf4`: default placement 19, text encoder `Gpu` 23, text encoder `SystemRam` 31, model `Cpu` 18. With the request bits: a new prompt on the CPU encoder 115, a repeated prompt 307.

When the state changes, measured:

| Event | State afterwards |
| --- | --- |
| Editor start, nothing generated yet | `not_loaded`, `worker_running` false |
| First generation, or the first after an unload | `not_reported` for 0.2 to 0.3 seconds, `not_loaded` for about 7 seconds while the worker starts, `loading`, then `loaded` |
| `kimodo.load_model()` | `loading`, then `loaded`, without a generation. Measured 9.9 to 10.4 seconds on a cold worker with the default placement, 14.1 seconds with the text encoder on the GPU, 0.2 seconds when the model is already loaded |
| Later generations | `loaded` throughout |
| A generation that is canceled while the model loads | The worker finishes the load, so the state becomes `loaded`. The generation reports `canceled` and `last_request` is null. A load that fails returns to `not_loaded` |
| Idle unload after `IdleUnloadMinutes` without a generation | `not_loaded`, and `worker_running` stays true. The idle time counts from the last request: a generation, a load, or a changed idle setting sent to the worker. Measured 60.0 seconds after the last request with 1 minute, once after a generation and once after a load followed by the changed idle setting. The next generation reloads inside the running worker in about 5 seconds |
| `kimodo.unload_model`, `kimodo.clear_text_encoder_cache` with data in the cache, a placement or precision change, `scripting.shutdown_workers` | `not_loaded`, `worker_running` false |

Read the state:

<!-- recipe: model_status -->
```python
import json

kimodo = unreal.get_editor_subsystem(unreal.KimodoScriptingSubsystem)
status = json.loads(kimodo.get_model_status())
{name: status[name] for name in (
    "worker_running", "worker_exit_pending", "worker_status", "worker_status_text",
    "is_generating", "model_state", "model_loaded", "model_state_reason", "loaded",
    "configured", "settings_match", "differences", "last_request", "vram_bytes")}
```

Load the model before a series of generations, so the first one does not pay for the load. `kimodo.load_model(timeout_seconds=120.0)` blocks the editor while it waits, 1 to 3600 seconds. It returns the model status plus `load_finished`, `load_seconds` and `worker_was_running`. When the wait runs out, `load_finished` is false, `load_note` says so, and the load goes on in the worker: generations wait until it ends, and `scripting.cancel_generation` does not stop it, so read `kimodo.get_model_status()` until `model_state` is `loaded`. It is refused while a generation is queued or running, because that generation loads the model itself. A model that is loaded with the same settings is kept and the call returns at once. A failed load, for example without access to the weights, raises with the reason of the worker:

<!-- recipe: model_load -->
```python
import json

kimodo = unreal.get_editor_subsystem(unreal.KimodoScriptingSubsystem)
status = json.loads(kimodo.load_model(timeout_seconds=120.0))
{name: status.get(name) for name in (
    "load_finished", "load_seconds", "worker_was_running", "load_note", "model_state",
    "loaded", "settings_match", "differences")}
```

Watch a load that a generation starts. `kimodo.load_model` blocks, so it cannot be watched from the same script, a generation can. A short wait limit returns while the job keeps running, the loop records each state and phase once until nothing generates any more, and awaiting the generate function again then returns the report with its `generator_facts`. The job has finished by then, so its `status` is `up_to_date`:

<!-- recipe: model_load_watch -->
```python
import json
import animgenoffline_agent

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
kimodo = unreal.get_editor_subsystem(unreal.KimodoScriptingSubsystem)
folder = "/Game/AgentGuideCheck"
unloaded = json.loads(kimodo.unload_model())
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Model", duration_seconds=2.0,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator",
    generator_properties_json=json.dumps({"QualityLevel": "Low"}),
    texts=["A person walks forward."], generate_animation=False)
section = animgenoffline_agent.find_section(report["section"])

first = json.loads(await scripting.generate_animations_async([section], True, 1.0))
observed = []
num_polls = 0
status = json.loads(kimodo.get_model_status())
while status["is_generating"] and num_polls < 1600:
    step = [status["model_state"], status["worker_status_text"]]
    if not observed or observed[-1] != step:
        observed.append(step)
    await asyncio.sleep(0.25)
    num_polls += 1
    status = json.loads(kimodo.get_model_status())
entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
{"state_after_unload": unloaded["model_state"], "workers_stopped": unloaded["workers_stopped"],
 "first_completed": first["completed"], "first_stage": first["sections"][0]["stage"],
 "observed": observed, "status": entry["status"], "error": entry["error"],
 "generator_facts": entry["generator_facts"]}
```

`kimodo.unload_model()` is the Unload Kimodo Model entry of the Kimodo menu. The model lives in the worker process, so it stops EVERY inference worker, also the workers of other pose generators, exactly like `scripting.shutdown_workers()`, and cancels EVERY queued and running generation. A waiting generate call then reports its sections as `canceled`. It is safe when nothing is loaded. The next generation starts the worker again and pays the cold generation time. It returns the model status after the unload plus `worker_was_running` (the Kimodo worker), `workers_stopped` (display names of all workers that ran and were stopped, empty when none ran) and `generation_canceled` (true exactly when a generation was queued or running). `is_generating` in this result is false.

The same happens from the UI: the menu entries Unload Kimodo Model and Clear Kimodo Text Encoder Cache and a placement or precision change in the settings panel cancel the whole queue and stop every worker. A script sees that as `canceled` sections in a waiting generate call when the user does it meanwhile.

<!-- recipe: model_unload -->
```python
import json

kimodo = unreal.get_editor_subsystem(unreal.KimodoScriptingSubsystem)
before = json.loads(kimodo.get_model_status())
unloaded = json.loads(kimodo.unload_model())
{"state_before": before["model_state"], "worker_was_running": unloaded["worker_was_running"],
 "workers_stopped": unloaded["workers_stopped"],
 "generation_canceled": unloaded["generation_canceled"],
 "worker_running": unloaded["worker_running"],
 "worker_exit_pending": unloaded["worker_exit_pending"],
 "model_state": unloaded["model_state"], "model_loaded": unloaded["model_loaded"],
 "loaded": unloaded["loaded"], "reason": unloaded["model_state_reason"]}
```

The idle unload. A changed idle setting reaches a loaded worker that does not generate at once, so the script loads the model, sets one minute and waits until the worker drops the model, without a section. It takes a little over one minute. The one minute timeout stays in effect. A guide check sets `restore_previous` to True so the editor is left as found:

<!-- recipe: idle_unload_watch -->
```python
import json

kimodo = unreal.get_editor_subsystem(unreal.KimodoScriptingSubsystem)
restore_previous = False
before = json.loads(kimodo.get_settings())["settings"]
loaded = json.loads(kimodo.load_model())
changed = json.loads(kimodo.set_settings(
    json.dumps({"bUnloadModelWhenIdle": True, "IdleUnloadMinutes": 1})))
try:
    waited_seconds = 0.0
    status = json.loads(kimodo.get_model_status())
    while status["model_state"] == "loaded" and waited_seconds < 150.0:
        await asyncio.sleep(5.0)
        waited_seconds += 5.0
        status = json.loads(kimodo.get_model_status())
finally:
    if restore_previous:
        kimodo.set_settings(json.dumps({"bUnloadModelWhenIdle": before["bUnloadModelWhenIdle"],
                                        "IdleUnloadMinutes": before["IdleUnloadMinutes"]}))
{"state_after_load": loaded["model_state"],
 "idle_settings_sent_to_worker": changed["idle_settings_sent_to_worker"],
 "waited_seconds": waited_seconds, "state_after_idle": status["model_state"],
 "worker_running": status["worker_running"], "reason": status["model_state_reason"]}
```

## Text encoder cache

The cache is the folder `<project>/Intermediate/AnimGenOffline/KimodoTextEncoderCache`. It holds two things:

- The cached 4 bit text encoder weights for `Nf4` precision, one sub folder of about 5 GB per configuration. One set serves the CPU and the GPU placement. Without it the next cold load with `Nf4` precision quantizes the encoder again and saves it, which takes minutes. `Full` precision loads never use it.
- The prompt encoding files, with the encodings of the prompts that were used. This is why a prompt that was used before on the same encode device and text encoder precision, also in an earlier editor session, does not run the text encoder. Encodings made on the CPU and on CUDA, or at another precision, are cached apart, `Gpu` and `SystemRam` both encode on CUDA and share them.

`kimodo.get_model_status()` reports it as `text_encoder_cache`: `directory`, `total_bytes`, `encoder_weights_bytes` and `num_encoder_weight_sets` for the weights, `prompt_encodings_bytes` and `num_prompt_encoding_files` for the prompt encodings. `text_encoder_cache_bytes` is the same number as `total_bytes`. The polled status may reuse a measurement that is up to 5 seconds old. A total above 0 does not prove that the configured precision is cached. While `num_encoder_weight_sets` is 0, the next cold load with `Nf4` precision rebuilds the weights.

<!-- recipe: cache_read -->
```python
import json

kimodo = unreal.get_editor_subsystem(unreal.KimodoScriptingSubsystem)
status = json.loads(kimodo.get_model_status())
cache = status["text_encoder_cache"]
precision = status["configured"]["text_encoder_precision"]
{"text_encoder_cache": cache, "cache_gigabytes": round(cache["total_bytes"] / 1024 ** 3, 2),
 "configured_precision": precision,
 "next_cold_load_quantizes": precision == "nf4" and cache["num_encoder_weight_sets"] == 0}
```

`kimodo.clear_text_encoder_cache()` does what the Clear Kimodo Text Encoder Cache entry of the Kimodo menu does, plus the guards below, which the menu entry does not have. It stops EVERY inference worker and cancels EVERY queued and running generation first, since a worker may hold the cached files open, and then deletes the whole folder: the encoder weights and the prompt encodings. The downloaded model files are not touched. It returns the model status after the call plus `freed_bytes`, `deleted` (the `text_encoder_cache` object as it was before the call), `cache_directory`, `worker_was_running`, `workers_stopped` and `generation_canceled`.

- The folder does not exist or holds nothing: nothing is stopped, nothing is canceled and `freed_bytes` is 0.
- The folder holds a link or a junction: the call raises before anything is stopped, because the delete would empty what the link points at.
- The Kimodo worker has not ended 10 seconds after the shutdown: the call raises and deletes nothing. Call it again.
- A file cannot be deleted: the call raises and says how many bytes were freed and how many remain.

Clear it only when the task asks for it: the next generation with `Nf4` precision rebuilds the weights for minutes, every prompt is encoded again, and the rebuild was never run live. The script only reports unless `clear_cache` is set to True:

<!-- recipe: cache_clear -->
```python
import json

kimodo = unreal.get_editor_subsystem(unreal.KimodoScriptingSubsystem)

# Set this to True only when the task asks for it. The cache takes minutes to rebuild.
clear_cache = False
status = json.loads(kimodo.get_model_status())
result = {"cleared": False, "text_encoder_cache": status["text_encoder_cache"],
          "worker_running": status["worker_running"], "is_generating": status["is_generating"]}
if clear_cache:
    cleared = json.loads(kimodo.clear_text_encoder_cache())
    result = {"cleared": True, "freed_bytes": cleared["freed_bytes"],
              "deleted": cleared["deleted"], "cache_directory": cleared["cache_directory"],
              "text_encoder_cache": cleared["text_encoder_cache"],
              "workers_stopped": cleared["workers_stopped"],
              "generation_canceled": cleared["generation_canceled"],
              "model_state": cleared["model_state"]}
result
```

## Timings and what to expect

Measured on one GPU (NVIDIA L4, 23 GB) with the default settings, the weights on disk and the editor in the background:

| Case | Time |
| --- | --- |
| Cold generation: the first of an editor session, or the first after an unload, a placement change or a cache clear | About 14 to 24 s. About 8 s of it is the worker start and 4 s the model load. The lower end is a prompt that was used before, the upper end a new prompt |
| Later generation with a prompt text that is new | About 18 to 23 s, of which the text encoder runs about 11 s on the CPU, the default placement |
| Later generation with a prompt that was used before | 4 to 9 s for sections of a few seconds at the default quality. A one second section at quality `Low` takes 1.2 to 1.4 s |
| `kimodo.load_model()` on a cold worker, no generation | 9.9 to 10.4 s, 14.1 s with the text encoder on the GPU. A second call with the model loaded 0.2 s |
| Reload inside a running worker after the idle unload | 5 s |
| Nothing changed | Below 0.1 s, reported as `up_to_date` |

In detail, each a cold worker with a one second section at quality `Low`:

| Configuration | Time |
| --- | --- |
| Default placement, prompt already encoded | 13.0 to 13.3 s |
| Default placement, new prompt | 23.6 to 26.7 s, the text encoder runs 10.6 to 11.8 s on the CPU |
| Text encoder `Gpu`, new prompt | 22.8 s. The load takes 11.5 s, the encode 1.7 s |
| Text encoder `SystemRam`, new prompt | 27.3 s. The load takes 11.7 s, the encode with the trip to the GPU and back 6.3 s |
| Model `Cpu`, prompt already encoded | 14.3 s. The diffusion of 30 frames at 20 steps takes 3.6 s on the CPU and about 1.3 s on the GPU |

- A cold load depends on the network: every load checks the model files against the Hugging Face hub. One cold generation took 30 s instead of 14 s because that check took 12 s, shown as stage `downloading`.
- Longer sections, the `Medium` and `High` presets, guidance and more variations cost more diffusion time. The model on the CPU costs much more, minutes for a long section.
- Not run live: a first load with `Nf4` precision without the cached encoder weights quantizes the encoder, which takes minutes. The first use on a machine downloads about 17.5 GB for the text encoder and about 1 GB for the model.

What follows for a script:

- Keep the wait limit of a generation call below the timeout of the calling client and join a longer job, see AnimGenOffline guide, Generating and waiting. The cold generation is the long one, so warm the model first with `kimodo.load_model()` when a series of generations follows. Keep its `timeout_seconds` below the client timeout too, it blocks the editor while it waits.
- When many different prompts are tried, most of the time is the text encoder on the CPU. Reusing prompt texts is free. Switching `TextEncoderPlacement` is a user setting, so only do that when asked.
- Use quality `Low` to try out prompts and movement, and `Medium` or `High` for the result.
- Whether the text encoder ran is in `generator_facts.last_request` of each section entry of the generation report. Do not infer it from the time.

Stages of a generation. `stage` of `scripting.get_generation_status(section)` and of a pending generation report uses the generic stage names, and Kimodo maps every status its worker publishes onto them. `worker_status_text` of `kimodo.get_model_status()` is the precise phase text:

| Stage | Kimodo worker status |
| --- | --- |
| `queued`, `starting_worker` | From the framework, before the worker reports |
| `preparing` | Checking model access (a network call on every request, 0.25 to 0.4 s), Preparing generation |
| `downloading` | Downloading Kimodo weights, Downloading Llama 3 weights. Also shown while a slow check of the model files against the hub runs |
| `loading_model` | Loading Kimodo model, Loading text encoder, Uploading model to GPU, Applying LLM2Vec adapter, Uploading text encoder, Preparing model, Warming up encoder, Saving encoder cache, Quantizing Llama 3 to NF4 |
| `encoding_text` | Encoding animation description |
| `generating` | The diffusion |
| `retargeting` | From the framework, for characters that are retargeted |

A cold worker goes through `queued`, `starting_worker`, `preparing`, `loading_model`, `encoding_text`, `generating` and back to `idle`.

Measure it. The third run repeats the first prompt, so its text comes from the cache, and the last call changes nothing. Each report entry says what the text encoder did:

<!-- recipe: timing_prompts -->
```python
import json
import animgenoffline_agent

scripting = unreal.get_editor_subsystem(unreal.AnimGenOfflineScriptingSubsystem)
folder = "/Game/AgentGuideCheck"
report = await animgenoffline_agent.create_animation(
    folder + "/LS_Kimodo_Timing", duration_seconds=3.0,
    pose_generator_class_path="/Script/Kimodo.KimodoPoseGenerator", generate_animation=False)
section = animgenoffline_agent.find_section(report["section"])
first_prompt = "A person walks forward."
second_prompt = "A person walks backward."
timings = []
for prompt in [first_prompt, second_prompt, first_prompt]:
    scripting.set_anim_description(section, prompt)
    entry = json.loads(await scripting.generate_animations_async([section]))["sections"][0]
    timings.append({"prompt": prompt, "status": entry["status"], "seconds": entry["seconds"],
                    "last_request": entry["generator_facts"]["last_request"]})
unchanged = json.loads(await scripting.generate_animations_async([section]))
{"timings": timings, "unchanged_status": unchanged["sections"][0]["status"],
 "unchanged_seconds": unchanged["seconds"]}
```

## Troubleshooting

| Symptom | Cause | Fix |
| --- | --- | --- |
| `kimodo` has no function for the prompt | The prompt is the anim description of the section, on the AnimGenOffline subsystem | `scripting.set_anim_description`, `scripting.set_anim_description_keys`, `scripting.get_anim_description` |
| The character stands still although the prompt says walk | Movement Source is `Sequencer` and the character has no path (warning `AnimGenOffline.NoPathInSequencerMode`) | `scripting.set_movement_source(section, unreal.AnimGenOfflineMovementSource.GENERATED_ANIMATION)`, or give it a path, AnimGenOffline guide, Movement |
| Prompt keys have no effect | A text hides them: `source` is `text`, `keys_ignored` is true, warning `AnimGenOffline.AnimDescriptionKeysIgnored` | `scripting.set_anim_description(section, "")`, or set the keys with `scripting.set_anim_description_keys`, which clears the text |
| The motion is "Neutral Locomotion" | No text and no key with text: `source` is `default` | `scripting.set_anim_description` or `scripting.set_anim_description_keys` |
| Two actions happen at once or in the wrong order | Both are in one prompt | One key per action |
| Fewer segments than keys | Two keys snap to the same model frame, the later one wins | Keys at least one model frame apart |
| More segments than keys | A segment longer than 10 seconds was split, `auto_split` true | Expected. Key the frames where the action changes when the parts should start elsewhere |
| The pose or place the prompt names is not reached | Prompts do not pin poses or places | Targets and paths of AnimGenOffline, then verify numerically |
| Status `blocked` | A blocking warning: `Kimodo.SectionTooShort` or `Kimodo.SectionTooLong` | Read `error`, change the section length, see [Limits and warnings](#limits-and-warnings) |
| Poor motion with many targets | `Kimodo.TooManyTargetPoses` or `Kimodo.TooManyEffectorTargets`: more than 20 keys of one target channel in one prompt segment | Remove `num_keys - 20` keys of the channel in the segment the warning names, or move some into another segment |
| Target poses are not met | `Kimodo.TargetsWithoutPostProcessing`: quality `Low`, or post processing off | `Medium`, `High`, or the custom mode with `bPostProcessing` |
| Fewer variations than `NumVariations` | `Kimodo.VariationsReduced`: the frame budget of 4096 model frames | Shorter section or fewer variations |
| `kimodo.load_model` raises that a generation is queued or running | That generation loads the model itself | Wait for the generation, its `generator_facts` show the model |
| `load_finished` false | The load outlasts `timeout_seconds` and goes on in the worker. Generations wait for it, `scripting.cancel_generation` does not stop it | Read `kimodo.get_model_status()` until `model_state` is `loaded` |
| `up_to_date` after a settings change | Settings do not mark sections outdated | Generate with force, or change the prompt |
| `generator_facts.last_request.text_encoder_ran` is false after a device switch | The prompt was used before on the same encode device and precision and came from the cache, common prompts are cached | Make the prompt unique with a number, recipe `device_encode_proof` |
| `AnimGenOffline.PossibleGlide` in `motion_warnings`, or few steps on a fast path | Kimodo follows the path with the root while the feet are carried along | `{"QualityMode": "Override", "CfgConstraintWeight": 1.0}` and generate again, see [Prompt writing advice](#prompt-writing-advice), then another `RandomSeed` |
| A strafe or a backward walk turns, wobbles or barely moves | It was asked of the prompt alone | A straight path with `Direction`, AnimGenOffline recipe `strafe_straight`, checked with `measure_facing` |
| A turn from target transforms overshoots or keeps turning | One key per corner, or a section that runs on after the last key | Dense keys with a yaw ramp, the section ending at the last key, AnimGenOffline recipe `targets_relative_route` |
| The motion is close but misses one check, the inputs are right | One take of the model | Another `RandomSeed` once, see [Prompt writing advice](#prompt-writing-advice) |
| `IdleUnloadMinutes` is refused | `bUnloadModelWhenIdle` is false, the edit condition hides it | Send both in one call |
| `settings_match` false | The worker fell back: no usable CUDA, or quantizing failed, or a fact reads `unknown` | Read `differences`. Tell the user, it is a machine problem |
| `model_state` `not_reported` | The worker is in its first moments | Read again a moment later |
| `model_loaded` false although `vram_bytes` is above 0 | A load is still running, or memory is held by the allocator | Trust `model_state` |
| Sections end as `canceled` without a cancel call | A placement or precision change, an unload or a cache clear stopped the workers, from a script or from the UI | Generate again |
| The model is `loaded` although the generation was canceled | A load that was started is finished by the worker | Nothing, the next generation is warm |
| The first generation takes minutes | A download, or the encoder weights are rebuilt | Watch `stage` and `worker_status_text`, wait and join the job |
| A generation fails, or `kimodo.load_model` raises, with an access or download error | No Hugging Face login resolves, or the weights are missing | Tell the user to enter the Hugging Face token in Editor Preferences, Plugins, Kimodo. Never handle the token yourself |
| Error: `TextEncoderPlacement` cannot be changed | `ModelPlacement` is or becomes `Cpu` | Set both in one call, or leave the text encoder alone |
| A section does not use Kimodo | `json.loads(scripting.describe_section(section))["pose_generator"]` is null or its `class` is another class | `scripting.set_pose_generator(section, unreal.load_class(None, "/Script/Kimodo.KimodoPoseGenerator"))`. The anim description and the target keys Kimodo supports carry over, the properties start from their defaults and the animation is removed |
| `kimodo.clear_text_encoder_cache` raises | A link in the folder, a worker that has not ended, or a file in use | Read the error. Call it again a few seconds later for the last two |
