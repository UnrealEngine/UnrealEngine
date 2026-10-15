# PlayerInputDebuggerScripting

The Player Input Debugger exposed to editor Python and editor Blueprints. The
debugger UI and these scripting entry points are both views of the same
`FPlayerInputDebuggerModel` (PlayerInputDebuggerUI), so you can do anything the
debugger tab can do, and read anything it shows, even when the tab is closed.

- `unreal.PlayerInputDebuggerLibrary` has static functions for connection,
  snapshots, the event log, remote and local input replay, and reading or
  writing replay files.
- `unreal.PlayerInputDebuggerSubsystem` is an editor subsystem with
  BlueprintAssignable events: `on_event_records`, `on_session_state_changed`,
  `on_global_info_changed`, `on_replay_status_changed`, and more.

## Things to know

- **The API is asynchronous.** Connecting, sending commands and snapshot
  updates all travel over the message bus. The results show up on later
  editor ticks, not when the call returns. From a script you can either bind a
  subsystem event, or poll from a Slate post-tick callback
  (`unreal.register_slate_post_tick_callback`). Never block the game thread
  waiting for a result.
- **Bool plus out-param functions return `None` on failure.** For example,
  `get_global_snapshot()` gives you the snapshot, or `None` when there is no
  session. Functions that run synchronously in this process and can fail return
  a `PlayerInputDebuggerCommandResult`. Read its `success` and `message`
  fields. On failure, `message` holds the reason.
- **Bools lose their `b` prefix in Python.** `bReplyHandled` becomes
  `reply_handled`.

## Connect and read debug state

```python
import unreal
L = unreal.PlayerInputDebuggerLibrary

L.connect_to_local_instance()    # or L.connect_to_instance(info.instance_id) from L.get_instances()

# ...a few ticks later:
if L.is_connected():
    snapshot = L.get_global_snapshot()
    print(snapshot.focused_widget_type, snapshot.input_mode_text)
    for row in L.get_input_component_stack():
        print(row.priority, row.component_name, row.owner_name, row.is_blocking_component)
    for pc in L.get_player_controllers():
        print(pc.player_controller_id, pc.display_name, pc.world_name)
```

## Read the event log incrementally

Every record has a sequence number. The log is a bounded ring (see
`set_event_log_capacity`), and `dropped` tells you how many records you
missed because they were trimmed or cleared between polls.
Sequence numbers never restart, not even when the log is cleared or the
session reconnects.

```python
cursor = 0

def poll(delta_seconds):
    global cursor
    records, cursor, dropped = L.get_event_log_since(cursor)
    if dropped:
        unreal.log_warning(f"missed {dropped} records")
    for record in records:
        print(L.describe_event_record(record))
        if record.source == unreal.InputDebugEventSource.PLAYER:
            print(record.action_name, record.input_value, record.input_component_name)

handle = unreal.register_slate_post_tick_callback(poll)
```

You can also push instead of poll:

```python
subsystem = unreal.get_editor_subsystem(unreal.PlayerInputDebuggerSubsystem)
subsystem.on_event_records.add_callable(lambda records: print(len(records)))
```

`save_event_records_to_json_file` and `load_event_records_from_json_file` store
an event log capture on disk so a script can compare two runs.

## Drive Enhanced Input on the connected instance

The `IEnhancedInputSubsystemInterface` functions (mapping contexts, input
mode tags, input injection, mapping queries) are exposed under the same
names, plus `query_*` for the read-only ones. They run on the connected
instance, so they work against a cooked client or a devkit as well as PIE,
and nothing is compiled into the Enhanced Input plugin itself. Each call
returns a command id; the instance's answer arrives on a later tick as a
`PlayerInputDebuggerEnhancedInputCommandResponse`.

```python
cmd = L.add_mapping_context("/Game/Input/IMC_Menu.IMC_Menu", 10)   # asset path, or the name of a loaded context
cmd = L.inject_input_for_action("IA_Jump", unreal.Vector(1, 0, 0))  # X alone for Boolean / Axis1D actions
cmd = L.set_input_mode(["InputMode.Menu"])
cmd = L.query_keys_mapped_to_action("IA_Jump")

def poll(delta_seconds):
    response = L.get_enhanced_input_command_response(cmd)
    if response is None:
        return                      # still pending; get_last_error() says so
    print(response.success, response.error, response.keys, response.input_mode_tags)
    unreal.unregister_slate_post_tick_callback(handle)

handle = unreal.register_slate_post_tick_callback(poll)
```

Or push: `subsystem.on_enhanced_input_command_response.add_callable(...)`.
`send_enhanced_input_command` takes a request struct directly for anything
the typed functions do not cover, such as modifier lists as arrays. An
invalid command id means nothing was sent: no session, or an instance built
before these commands existed (`get_last_error()`).

## Record input and iterate a replay file

```python
result = L.start_local_input_recording("MyRepro", 0.0, 5.0)    # this editor process
print(result.success, result.message)

# On the connected instance instead, the result arrives asynchronously:
# L.start_replay_recording("MyRepro", 0.0, 5.0)
# ...a few ticks later: print(L.get_last_replay_result())

# ...later, after the recording stops:
replay = L.load_input_replay_file("MyRepro")    # bare names resolve in get_input_recording_directory()
if replay:
    print(replay.header.platform, replay.header.build_version, replay.skipped_line_count)
    for event in replay.events:
        print(event.time_seconds, event.type, event.channel, event.description)
        if event.type == unreal.PlayerInputReplayEventType.KEY_DOWN:
            print(event.key_code, event.character_code, event.repeat)
```

Events can be edited and written back. `save_input_replay_file` serializes the
typed fields and ignores `description` and `json_line`. To regenerate those two
text fields after an edit, call `refresh_input_replay_event_text`. To replay the
result, pass it to `start_local_input_playback`, or on a remote instance to
`upload_and_play_replay`.

`list_input_recordings()` lists `.jsonl` recordings, newest first.
`parse_input_replay_line` decodes a single line from `get_replay_event_feed()`,
which is the live `[REC]` / `[PLAY]` feed from the connected instance.
