---
name: unreal-log-triage
description: Find the real cause in an Unreal Engine 5.9 log, crash or failed run without reading 100,000 lines. Use when a build, cook, editor, commandlet or game run failed, crashed, hung or "worked but did nothing", when asked what went wrong in a log, or when comparing a bad run with a good one.
---

# Triage an Unreal log

## 1. Start with the digest, not the log

```
python <Engine>/Engine/Extras/AgentTools/ue_log_digest.py <log> [--baseline <log of a good run>] [--json]
```

It reads text logs, JSON-lines stdout (agent mode) and the C# tools' JSON events, and prints the distinct errors and warnings
with counts and first line numbers (numbers, paths and ids folded), the categories that flood the log, the `UE_RUN` markers and
the exit line. `--baseline` drops problems the good run had too: what remains is what changed. Exit 1 means errors were found.

## 2. Where the logs are

| Run | Log |
|---|---|
| editor, `-game`, commandlet | `<Project>/Saved/Logs/<Project>.log` (older runs: `<Project>-backup-<time>.log`); `-abslog=<file>` puts it elsewhere |
| packaged game | `<Archive>/Windows/<Project>/Saved/Logs/` |
| UnrealBuildTool | `<Engine>/Engine/Programs/UnrealBuildTool/Log.txt` (and `Log_JsonExport.txt`, ...) |
| AutomationTool (BuildCookRun) | `<Engine>/Engine/Programs/AutomationTool/Saved/Logs/` (the cook's own log is in `Cook-*.txt` there) |
| crash | `<Project>/Saved/Crashes/<id>/` (`CrashContext.runtime-xml`, the log copy, the minidump) ; `python <Engine>/Engine/Extras/AgentTools/ue_crash_triage.py <project folder>` groups every crash and ensure by signature |
| JSON records (`-JsonLog=<file>`) | where you asked; one JSON object per line, every verbosity |
| run result (agent mode) | `<Project>/Saved/Logs/<exe>-<pid>.result.json` |

## 3. Read in this order

1. The result file's `reason` and `fatal_message`, or the last `Fatal error`, `Assertion failed` or `Unhandled Exception` block
   in the log: the stack under it names the failing function.
2. The **first** error, not the last: later errors are usually consequences (a missing module makes every asset that uses it
   fail to load).
3. The flood report: one category with tens of thousands of lines can hide the real error; silence it for the next run with
   `-LogCmds="LogFoo off"` or `-ini:Engine:[Core.Log]:LogFoo=Error`.
4. Warnings that name your change (a class, asset or plugin you touched) even when nothing errored.

## 4. Common shapes

- **Exit 0, nothing happened:** the command never reached the engine (a shell rewrote an argument, a `.bat` ran through
  `cmd //c`), or the map or commandlet name was wrong. Check the logged command line (`LogInit: Command Line:`).
- **124/125/126:** the run watchdog fired; the game thread's stack (all threads for 126) is in the log on the lines that start
  `AIX-4 watchdog` (the watchdog's name).
- **"Failed to load"/"Missing import"** after a cook: content references something that was not cooked or a plugin that is not
  enabled in the packaged build.
- **Shader compile errors:** search `LogShaderCompilers: Error`; the job name and the shader file and line follow.
- **UBT `error C`/`error:` lines:** the first compiler error per file; `LNK2019`/`undefined symbol` means a missing module
  dependency in `.Build.cs` or a missing `*_API` export.
- **"Hung shadermap"**: a shader job stopped; the line names the material.
