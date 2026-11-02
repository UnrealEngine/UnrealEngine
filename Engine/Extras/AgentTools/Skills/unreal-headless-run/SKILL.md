---
name: unreal-headless-run
description: Run the Unreal Engine 5.9 editor, a commandlet, a Python script, the game (-game) or a packaged build unattended and read the outcome reliably. Use when asked to run, boot, smoke-test or automate Unreal without a person watching, when a run hangs, shows a dialog or exits 0 without doing anything, or when you need its exit code, result file or markers.
---

# Run Unreal headless

## 1. Pick the process

| Goal | Command (Windows; `<E>` = engine root, `<P>` = full path of the `.uproject`) |
|---|---|
| editor Python script | `<E>\Engine\Binaries\Win64\UnrealEditor-Cmd.exe <P> -AgentMode -run=pythonscript -script=<file.py>` |
| commandlet | `UnrealEditor-Cmd.exe <P> -AgentMode -run=<Name> <args>` (`<Name>` is the class name without `Commandlet`; find them with a search for `*Commandlet.cpp`) |
| game from the editor binaries | `UnrealEditor.exe <P> <Map> -game -AgentMode -ResX=1280 -ResY=720` |
| packaged game | `<Archive>\Windows\<Project>.exe -AgentMode` (Development or Test; Shipping ignores most switches) |
| automation tests | `UnrealEditor-Cmd.exe <P> -AgentMode -ExecCmds="Automation RunTests <Filter>; Quit" -TestExit="Automation Test Queue Empty"` |

`-AgentMode` (or `UE_AGENT_MODE=1`; processes it starts inherit only the no-dialog part) implies `-unattended -nosplash -nopause`, `-RenderOffScreen` unless
`-nullrhi`, JSON on stdout, and answers every message box with its default instead of showing it. Add `-nullrhi` when nothing
must be drawn (fastest; no shaders).

## 2. Always bound it

- `-ExitTimeout=<s>`: hard limit, exit 124.
- `-NoProgressTimeout=<s>`: no log line for that long, exit 125.
- `-HangTimeout=<s>`: once the engine loop has run a frame (editor, `-game`), a game thread without a heartbeat for that long
  exits 126 with every thread's stack in the log. Agent mode defaults to 300 s (900 s in the editor); `-HangTimeout=0` turns it off. Commandlets
  without an engine loop are not checked: bound them with `-NoProgressTimeout`.
- Your own wrapper still needs an outer timeout: kill the process tree at limit + 60 s.

## 3. Read the outcome

1. Exit code: 0 ok, 1 error, 3 fatal or crash, 124 timeout, 125 no progress, 126 hang, 130 killed.
2. The result file `<Project>/Saved/Logs/<exe>-<pid>.result.json` (or `-ResultFile=<path>`): `reason`, error and warning counts
   per category and the first distinct errors (`log`), `suppressed_dialogs` (each one is a question nobody answered),
   `fatal_message`.
3. Markers in the log: `UE_RUN READY`, `UE_RUN DONE <code>`, `UE_RUN ERROR <json>`; `-UERunMarkerLog=<path>` copies them to a
   small file you can poll.
4. The log: `python <E>/Engine/Extras/AgentTools/ue_log_digest.py <Project>/Saved/Logs/<Project>.log` (see the
   `unreal-log-triage` skill).

Exit 0 with `reason: ok` and zero errors is a pass; anything else is read before it is retried.

## 4. Traps

- Git Bash: `/Game/...` arguments become `C:/Program Files/Git/Game/...` (set `MSYS_NO_PATHCONV=1`); unquoted `E:\Work` becomes
  `E:Work`; `cmd //c "x.bat"` may run nothing and exit 0. Agent mode refuses such arguments with exit 1
  (`kind: mangled_argument`), but quote paths anyway.
- Never start the run with `Start-Process -Wait` or `&`/`start`: the wait can hang on a helper child (zenserver, ShaderCompileWorker)
  that outlives the editor. Wait on the process itself.
- Two processes on one project share `Saved/` and its Zen data directory: give each concurrent run its own `-ZenDataPath=` and
  `-abslog=<file>` or they corrupt each other's state.
- The first run of a project compiles shaders and fills the DDC: allow minutes, not seconds, or pass `-nullrhi`.
- A dialog in the result means the run took a default answer (for example "No" to "rebuild modules?"); fix the cause instead
  of relying on the default.
