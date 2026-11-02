---
name: unreal-build-diagnosis
description: Build Unreal Engine 5.9 C++ (engine, programs, projects and plugins) with the cheapest check that decides, and diagnose compile, link and UnrealBuildTool failures. Use when asked to build, compile or check a C++ or .Build.cs change, when a build fails, is slow, rebuilds everything, or cannot find a module, plugin or SDK.
---

# Build and diagnose

## 1. The cheapest check that decides

Run from PowerShell or `cmd.exe`; `<E>` = engine root, `<T>` = target (`UnrealEditor`, `<Project>Editor`, `<Project>`, a program).
Add `-Project=<full path of .uproject>` for project targets.

| What changed | Command | Typical time |
|---|---|---|
| `.Build.cs`, `.Target.cs`, `.uplugin`, `.uproject` | `<E>\Engine\Build\BatchFiles\RunUBT.bat <T> Win64 Development -Mode=JsonExport -OutputFile=<json>` | under a minute |
| one `.cpp` | `RunUBT.bat <T> Win64 Development -SingleFile=<full path of .cpp>` | seconds to a minute |
| one module | `RunUBT.bat <T> Win64 Development -Module=<Module> -NoLink` | a minute or two |
| everything | `RunUBT.bat <T> Win64 Development` | minutes (first build: much longer) |
| UBT/UAT C# | `JsonExport` rebuilds UBT; `<E>\Engine\Build\BatchFiles\RunUAT.bat -List` compiles the script modules | a minute |

Climb a rung only for what the lower one cannot show. A header that many modules include: compile two `.cpp` files that include
it first, then the modules.

## 2. Rules that avoid lost hours

- One UnrealBuildTool per engine tree at a time (a second one waits on or breaks the first).
- Close the editor before a build that relinks modules it has loaded, or use Live Coding (Ctrl+Alt+F11) for `.cpp`-only changes.
- Never edit generated files (`*.generated.h`, `Intermediate/`); fix the `UCLASS`/`UPROPERTY` source and rebuild.
- Keep each file's line endings (engine sources are CRLF); a whole-file diff means they changed.

## 3. Reading a failure

Run `python <E>/Engine/Extras/AgentTools/ue_log_digest.py <E>/Engine/Programs/UnrealBuildTool/Log.txt` and read the first
error per file.

| Symptom | Usual cause |
|---|---|
| `fatal error: 'X.h' file not found` | the module that owns `X.h` is missing from `PublicDependencyModuleNames`/`PrivateDependencyModuleNames` |
| `unresolved external symbol` / `undefined symbol` | missing module dependency, missing `<MODULE>_API` on the class or function, or an inline function defined only in a `.cpp` |
| `Unable to find plugin` / `Unable to find parent plugin` | a plugin folder missing from the tree, or a platform extension without its base plugin |
| `SDK validation failed` / "Visual Studio ... not found" | the toolchain in `Engine/Config/Windows/Windows_SDK.json` is not installed; check its allowed and banned versions |
| UHT errors (`Unrecognized type`, `Missing '*'`) | the reflected header; UHT reports file and line |
| everything rebuilds each time | a `.Build.cs` that changes a definition per build (time stamps, environment) or a moved engine; compare two `-Mode=JsonExport` outputs |
| `Unhandled exception` in UBT itself | read the C# stack in `Log.txt`; the first exception counts, later ones (file-cache writes) are consequences |
